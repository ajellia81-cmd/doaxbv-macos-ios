/* SPDX-License-Identifier: GPL-3.0-or-later
 * Touch controls and the background hold.
 *
 * The touch controls are one virtual SDL gamepad: upstream's input host
 * (recomp-runtime/input_host_win32.c) opens it like any other gamepad, so
 * nothing in the runner knows about touch. A/B/X/Y = SOUTH/EAST/WEST/NORTH,
 * BLACK / WHITE = the left / right shoulder, LT / RT = the trigger axes, the
 * floating stick = the left stick, as upstream maps a real pad.
 *
 * In "auto" mode the controls hide and the virtual pad is detached while a
 * real controller is connected. Detaching happens in the connect notification,
 * before the game's next poll, so the real pad gets port 1 (the game's first
 * port) instead of the second.
 */
#import <UIKit/UIKit.h>
#import <GameController/GameController.h>
#include <SDL3/SDL.h>
#include <dlfcn.h>
#include <math.h>
#include <string.h>

#include "port.h"

enum { T_A, T_B, T_X, T_Y, T_WHITE, T_BLACK, T_START, T_BACK, T_LT, T_RT,
       T_UP, T_DOWN, T_LEFT, T_RIGHT, T_COUNT, T_DPAD = 100, T_STICK = 101, T_NONE = -1 };

static const int kButton[T_COUNT] = {
    SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_NORTH,
    SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,
    SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_BACK, -1, -1,
    SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN,
    SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT};

static NSString *const kLabel[T_COUNT] = {@"A", @"B", @"X", @"Y", @"W", @"BK", @"START", @"BACK", @"LT", @"RT",
                                          @"", @"", @"", @""};

/* ---- the virtual gamepad */

static SDL_JoystickID s_pad_id;
static SDL_Joystick *s_pad;

static void pad_attach(void)
{
    if (s_pad_id) return;
    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    /* Every standard button and axis, so joystick indices equal the
       SDL_GamepadButton / SDL_GamepadAxis values. */
    d.nbuttons = SDL_GAMEPAD_BUTTON_DPAD_RIGHT + 1;
    d.button_mask = (1u << d.nbuttons) - 1u;
    d.naxes = SDL_GAMEPAD_AXIS_COUNT;
    d.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1u;
    d.name = "DOAXBV touch controls";
    s_pad_id = SDL_AttachVirtualJoystick(&d);
    s_pad = s_pad_id ? SDL_OpenJoystick(s_pad_id) : NULL;
    SDL_Log("[ios-port] touch gamepad %s", s_pad ? "attached" : SDL_GetError());
}

static void pad_detach(void)
{
    if (!s_pad_id) return;
    if (s_pad) SDL_CloseJoystick(s_pad);
    SDL_DetachVirtualJoystick(s_pad_id);
    s_pad = NULL;
    s_pad_id = 0;
    SDL_Log("[ios-port] touch gamepad detached");
}

static void pad_send(uint32_t held, float lx, float ly)
{
    if (!s_pad) return;
    for (int i = 0; i < T_COUNT; ++i) {
        if (kButton[i] >= 0) SDL_SetJoystickVirtualButton(s_pad, kButton[i], (held >> i) & 1u);
    }
    SDL_SetJoystickVirtualAxis(s_pad, SDL_GAMEPAD_AXIS_LEFTX, (Sint16)(lx * 32767.0f));
    SDL_SetJoystickVirtualAxis(s_pad, SDL_GAMEPAD_AXIS_LEFTY, (Sint16)(ly * 32767.0f));
    /* A virtual trigger rests at the axis minimum. */
    SDL_SetJoystickVirtualAxis(s_pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, (held >> T_LT) & 1u ? 32767 : -32768);
    SDL_SetJoystickVirtualAxis(s_pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, (held >> T_RT) & 1u ? 32767 : -32768);
}

/* ---- the overlay */

typedef struct { CGPoint c; CGFloat r; CGRect rect; BOOL round; } Shape;
typedef struct { __unsafe_unretained UITouch *touch; int control; } Slot;

@interface DOAXBVTouchView : UIView
@property(nonatomic) CGFloat opacity;
@property(nonatomic) CGFloat size;
- (void)releaseAll;
@end

@implementation DOAXBVTouchView {
    Shape _shape[T_COUNT];
    CGRect _dpad;
    CGPoint _stickHome, _stickBase, _stickPos;
    CGFloat _stickRadius;
    Slot _slots[16];
    uint32_t _held;
    BOOL _stickActive;
}

- (instancetype)initWithFrame:(CGRect)frame
{
    if ((self = [super initWithFrame:frame])) {
        self.backgroundColor = UIColor.clearColor;
        self.opaque = NO;
        self.multipleTouchEnabled = YES;
        self.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
        self.contentMode = UIViewContentModeRedraw;
        _opacity = 0.4;
        _size = 1.0;
    }
    return self;
}

- (void)layoutSubviews
{
    [super layoutSubviews];
    const CGRect b = self.bounds;
    const UIEdgeInsets s = self.safeAreaInsets;
    const CGFloat W = b.size.width, H = b.size.height, u = MIN(W, H) * _size, m = MIN(W, H) * 0.05;
    const CGFloat r = 0.075 * u, gap = 0.135 * u;
    const CGFloat cx = W - s.right - m - gap - r, cy = H - s.bottom - m - gap - r;
    const CGPoint face[4] = {{cx, cy + gap}, {cx + gap, cy}, {cx - gap, cy}, {cx, cy - gap}};
    for (int i = T_A; i <= T_Y; ++i) _shape[i] = (Shape){face[i], r, CGRectZero, YES};
    _shape[T_WHITE] = (Shape){{cx - gap, cy - 2.0 * gap}, 0.055 * u, CGRectZero, YES};
    _shape[T_BLACK] = (Shape){{cx + gap, cy - 2.0 * gap}, 0.055 * u, CGRectZero, YES};
    const CGSize trig = {0.22 * u, 0.11 * u};
    _shape[T_LT] = (Shape){CGPointZero, 0, CGRectMake(s.left + m, s.top + m, trig.width, trig.height), NO};
    _shape[T_RT] = (Shape){CGPointZero, 0, CGRectMake(W - s.right - m - trig.width, s.top + m, trig.width, trig.height), NO};
    const CGSize pill = {0.15 * u, 0.065 * u};
    const CGFloat py = H - s.bottom - m * 0.6 - pill.height;
    _shape[T_BACK] = (Shape){CGPointZero, 0, CGRectMake(W / 2 - 0.02 * u - pill.width, py, pill.width, pill.height), NO};
    _shape[T_START] = (Shape){CGPointZero, 0, CGRectMake(W / 2 + 0.02 * u, py, pill.width, pill.height), NO};
    const CGFloat dp = 0.30 * u;
    _dpad = CGRectMake(s.left + m, s.top + m + trig.height + m * 0.8, dp, dp);
    _stickRadius = 0.15 * u;
    _stickHome = CGPointMake(s.left + m + _stickRadius + 0.05 * u, H - s.bottom - m - _stickRadius - 0.05 * u);
    [self setNeedsDisplay];
}

static BOOL inside(const Shape *sh, CGPoint p, CGFloat slack)
{
    if (sh->round) return hypot(p.x - sh->c.x, p.y - sh->c.y) <= sh->r * slack;
    return CGRectContainsPoint(CGRectInset(sh->rect, -sh->rect.size.height * (slack - 1), -sh->rect.size.height * (slack - 1)), p);
}

- (int)controlAt:(CGPoint)p
{
    for (int i = 0; i < T_UP; ++i) {
        if (inside(&_shape[i], p, 1.25)) return i;
    }
    if (CGRectContainsPoint(CGRectInset(_dpad, -_dpad.size.width * 0.1, -_dpad.size.height * 0.1), p)) return T_DPAD;
    if (p.x < self.bounds.size.width * 0.45) return T_STICK;
    return T_NONE;
}

/* Face buttons let the finger slide between them; returns the one under p. */
- (int)faceAt:(CGPoint)p fallback:(int)current
{
    for (int i = T_A; i <= T_Y; ++i) {
        if (inside(&_shape[i], p, 1.15)) return i;
    }
    return current;
}

- (uint32_t)dpadBits:(CGPoint)p
{
    const CGFloat dx = p.x - CGRectGetMidX(_dpad), dy = p.y - CGRectGetMidY(_dpad);
    const CGFloat dead = _dpad.size.width * 0.12;
    uint32_t bits = 0;
    if (hypot(dx, dy) < dead) return 0;
    const CGFloat angle = atan2(dy, dx) * 180.0 / M_PI; /* 0 = right, 90 = down */
    if (angle > -67.5 && angle < 67.5) bits |= 1u << T_RIGHT;
    if (angle > 22.5 && angle < 157.5) bits |= 1u << T_DOWN;
    if (angle > 112.5 || angle < -112.5) bits |= 1u << T_LEFT;
    if (angle < -22.5 && angle > -157.5) bits |= 1u << T_UP;
    return bits;
}

- (void)update
{
    uint32_t held = 0;
    float lx = 0, ly = 0;
    for (int i = 0; i < 16; ++i) {
        const Slot *sl = &_slots[i];
        if (!sl->touch) continue;
        if (sl->control == T_DPAD) held |= [self dpadBits:[sl->touch locationInView:self]];
        else if (sl->control >= 0 && sl->control < T_COUNT) held |= 1u << sl->control;
    }
    if (_stickActive) {
        CGFloat dx = (_stickPos.x - _stickBase.x) / _stickRadius, dy = (_stickPos.y - _stickBase.y) / _stickRadius;
        const CGFloat len = hypot(dx, dy);
        if (len > 1) { dx /= len; dy /= len; }
        lx = (float)dx;
        ly = (float)dy; /* SDL: +y is down, as on screen */
    }
    _held = held;
    pad_send(held, lx, ly);
    [self setNeedsDisplay];
}

- (Slot *)slotFor:(UITouch *)t create:(BOOL)create
{
    Slot *empty = NULL;
    for (int i = 0; i < 16; ++i) {
        if (_slots[i].touch == t) return &_slots[i];
        if (!_slots[i].touch && !empty) empty = &_slots[i];
    }
    if (create && empty) { empty->touch = t; empty->control = T_NONE; return empty; }
    return NULL;
}

- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event
{
    for (UITouch *t in touches) {
        const CGPoint p = [t locationInView:self];
        int control = [self controlAt:p];
        if (control == T_STICK) {
            if (_stickActive) continue;
            _stickActive = YES;
            _stickBase = _stickPos = p;
        }
        if (control == T_NONE) continue;
        Slot *sl = [self slotFor:t create:YES];
        if (sl) sl->control = control;
    }
    [self update];
}

- (void)touchesMoved:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event
{
    for (UITouch *t in touches) {
        Slot *sl = [self slotFor:t create:NO];
        if (!sl) continue;
        const CGPoint p = [t locationInView:self];
        if (sl->control == T_STICK) _stickPos = p;
        else if (sl->control >= T_A && sl->control <= T_Y) sl->control = [self faceAt:p fallback:sl->control];
    }
    [self update];
}

- (void)endTouches:(NSSet<UITouch *> *)touches
{
    for (UITouch *t in touches) {
        Slot *sl = [self slotFor:t create:NO];
        if (!sl) continue;
        if (sl->control == T_STICK) _stickActive = NO;
        sl->touch = nil;
        sl->control = T_NONE;
    }
    [self update];
}

- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event { [self endTouches:touches]; }
- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event { [self endTouches:touches]; }

- (void)releaseAll
{
    memset(_slots, 0, sizeof _slots);
    _stickActive = NO;
    [self update];
}

static void fill(UIBezierPath *path, CGFloat alpha, UIColor *tint)
{
    [[tint colorWithAlphaComponent:alpha * 0.55] setFill];
    [path fill];
    [[UIColor colorWithWhite:1 alpha:MIN(1.0, alpha * 1.6)] setStroke];
    path.lineWidth = 2;
    [path stroke];
}

static void label(NSString *text, CGRect box, CGFloat alpha)
{
    if (!text.length) return;
    UIFont *font = [UIFont boldSystemFontOfSize:MIN(box.size.height * 0.42, box.size.width * 0.32)];
    NSDictionary *attrs = @{NSFontAttributeName: font,
                            NSForegroundColorAttributeName: [UIColor colorWithWhite:1 alpha:MIN(1.0, alpha * 2.0)]};
    const CGSize sz = [text sizeWithAttributes:attrs];
    [text drawAtPoint:CGPointMake(CGRectGetMidX(box) - sz.width / 2, CGRectGetMidY(box) - sz.height / 2) withAttributes:attrs];
}

- (void)drawRect:(CGRect)dirty
{
    static UIColor *tints[T_COUNT];
    if (!tints[0]) {
        tints[T_A] = [UIColor colorWithRed:0.3 green:0.85 blue:0.35 alpha:1];
        tints[T_B] = [UIColor colorWithRed:0.95 green:0.3 blue:0.3 alpha:1];
        tints[T_X] = [UIColor colorWithRed:0.3 green:0.55 blue:1.0 alpha:1];
        tints[T_Y] = [UIColor colorWithRed:1.0 green:0.85 blue:0.25 alpha:1];
        tints[T_WHITE] = UIColor.whiteColor;
        tints[T_BLACK] = [UIColor colorWithWhite:0.15 alpha:1];
        for (int i = T_START; i < T_COUNT; ++i) tints[i] = [UIColor colorWithWhite:0.6 alpha:1];
    }
    for (int i = 0; i < T_UP; ++i) {
        const Shape *sh = &_shape[i];
        const CGFloat a = (_held >> i) & 1u ? MIN(1.0, _opacity + 0.35) : _opacity;
        const CGRect box = sh->round ? CGRectMake(sh->c.x - sh->r, sh->c.y - sh->r, sh->r * 2, sh->r * 2) : sh->rect;
        UIBezierPath *path = sh->round ? [UIBezierPath bezierPathWithOvalInRect:box]
                                       : [UIBezierPath bezierPathWithRoundedRect:box cornerRadius:box.size.height / 2];
        fill(path, a, tints[i]);
        label(kLabel[i], box, a);
    }
    /* D-pad: a plus sign; held arms brighter. */
    const CGFloat third = _dpad.size.width / 3;
    const struct { int bit; CGRect r; } arms[4] = {
        {T_UP, CGRectMake(_dpad.origin.x + third, _dpad.origin.y, third, third + 1)},
        {T_DOWN, CGRectMake(_dpad.origin.x + third, _dpad.origin.y + 2 * third - 1, third, third + 1)},
        {T_LEFT, CGRectMake(_dpad.origin.x, _dpad.origin.y + third, third + 1, third)},
        {T_RIGHT, CGRectMake(_dpad.origin.x + 2 * third - 1, _dpad.origin.y + third, third + 1, third)}};
    for (int i = 0; i < 4; ++i) {
        const CGFloat a = (_held >> arms[i].bit) & 1u ? MIN(1.0, _opacity + 0.35) : _opacity;
        fill([UIBezierPath bezierPathWithRoundedRect:arms[i].r cornerRadius:third * 0.2], a, tints[T_START]);
    }
    /* The stick: where it is held, or a faint hint where it rests. */
    const CGPoint base = _stickActive ? _stickBase : _stickHome;
    const CGFloat ba = _stickActive ? _opacity : _opacity * 0.5;
    fill([UIBezierPath bezierPathWithOvalInRect:CGRectMake(base.x - _stickRadius, base.y - _stickRadius,
                                                           _stickRadius * 2, _stickRadius * 2)], ba * 0.6, tints[T_START]);
    CGPoint knob = base;
    if (_stickActive) {
        CGFloat dx = _stickPos.x - base.x, dy = _stickPos.y - base.y;
        const CGFloat len = hypot(dx, dy);
        if (len > _stickRadius) { dx *= _stickRadius / len; dy *= _stickRadius / len; }
        knob = CGPointMake(base.x + dx, base.y + dy);
    }
    const CGFloat kr = _stickRadius * 0.45;
    fill([UIBezierPath bezierPathWithOvalInRect:CGRectMake(knob.x - kr, knob.y - kr, kr * 2, kr * 2)],
         _stickActive ? MIN(1.0, _opacity + 0.3) : ba, tints[T_START]);
}
@end

/* ---- install */

static DOAXBVTouchView *s_view;
static PortTouchMode s_mode;

static BOOL physical_controller(void)
{
    return GCController.controllers.count > 0;
}

static void update_mode(void)
{
    const BOOL show = s_mode == PORT_TOUCH_ALWAYS || (s_mode == PORT_TOUCH_AUTO && !physical_controller());
    if (show) {
        pad_attach();
    } else {
        [s_view releaseAll];
        pad_detach();
    }
    s_view.hidden = !show || s_view.superview == nil;
}

/* The runner creates its window after this is installed; put the overlay on
   it once it exists and keep it in front (SDL adds its Metal view later). */
static void attach_view(void)
{
    int count = 0;
    SDL_Window **windows = SDL_GetWindows(&count);
    SDL_Window *window = count > 0 ? windows[0] : NULL;
    SDL_free(windows);
    if (!window) return;
    UIWindow *uiwindow = (__bridge UIWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(window),
                                                                     SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER, NULL);
    UIView *host = uiwindow.rootViewController.view ?: uiwindow;
    if (!host) return;
    if (s_view.superview != host) {
        [s_view removeFromSuperview];
        s_view.frame = host.bounds;
        [host addSubview:s_view];
        UIApplication.sharedApplication.idleTimerDisabled = YES;
        SDL_Log("[ios-port] touch overlay on the game window (%.0fx%.0f)", host.bounds.size.width, host.bounds.size.height);
        update_mode();
    } else if (host.subviews.lastObject != s_view) {
        [host bringSubviewToFront:s_view];
    }
}

void port_touch_install(const PortSettings *settings)
{
    s_mode = settings->touch;
    if (s_mode == PORT_TOUCH_OFF) {
        SDL_Log("[ios-port] touch controls off (settings.ini)");
        return;
    }
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
        SDL_Log("[ios-port] gamepad init failed: %s", SDL_GetError());
        return;
    }
    s_view = [[DOAXBVTouchView alloc] initWithFrame:UIScreen.mainScreen.bounds];
    s_view.opacity = settings->touch_opacity;
    s_view.size = settings->touch_scale;
    s_view.hidden = YES;
    /* Before the game polls its first pad, so the virtual one takes port 1
       unless a real controller is already there. */
    if (s_mode == PORT_TOUCH_ALWAYS || !physical_controller()) pad_attach();

    NSNotificationCenter *nc = NSNotificationCenter.defaultCenter;
    for (NSNotificationName name in @[GCControllerDidConnectNotification, GCControllerDidDisconnectNotification]) {
        [nc addObserverForName:name object:nil queue:nil usingBlock:^(NSNotification *note) {
            SDL_Log("[ios-port] %s: %s", [name isEqualToString:GCControllerDidConnectNotification] ? "controller connected" : "controller gone",
                    [(((GCController *)note.object).vendorName ?: @"?") UTF8String]);
            if (NSThread.isMainThread) update_mode();
            else dispatch_async(dispatch_get_main_queue(), ^{ update_mode(); });
        }];
    }
    /* Fires while SDL pumps the main run loop (every presented frame). */
    [NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer *timer) { attach_view(); }];
}

/* ---- background
 *
 * From iOS's own notifications: inside LiveContainer SDL's app delegate never
 * hears that the app left (Sega Rally 2's port found the same), so SDL's
 * SDL_EVENT_DID_ENTER_BACKGROUND never came, and as LiveContainer keeps the
 * process running the game played on, behind the home screen. SDL's events
 * are still watched for an app that is not in LiveContainer.
 *
 * While away the game (the main thread) waits in the run loop, and its sound
 * is paused: the runtime's audio thread would keep playing the game's
 * looping sound buffers. */

static volatile BOOL s_away;
static BOOL s_holding;
static SDL_AudioDeviceID s_paused[32];
static int s_paused_count;

/* SDL numbers a logical playback device (n << 2) | 1 (SDL_audio.c's
   AssignAudioDeviceInstanceId); the runtime's are among the first few. */
static void pause_sound(bool pause)
{
    if (pause) {
        s_paused_count = 0;
        for (Uint32 n = 1; n < 512 && s_paused_count < 32; ++n) {
            const SDL_AudioDeviceID id = (n << 2) | 1u;
            if (SDL_IsAudioDevicePhysical(id) || !SDL_IsAudioDevicePlayback(id)) continue;
            if (SDL_GetAudioDeviceName(id) == NULL) continue; /* not open */
            if (!SDL_AudioDevicePaused(id) && SDL_PauseAudioDevice(id)) s_paused[s_paused_count++] = id;
        }
        SDL_ClearError();
    } else {
        for (int i = 0; i < s_paused_count; ++i) SDL_ResumeAudioDevice(s_paused[i]);
        s_paused_count = 0;
    }
}

/* While away the runtime's sound pump goes on taking the guest's rings by
   the clock into a paused device, piling up most of a second of stale sound
   that played on return. It is muted while away, and every voice starts
   afresh on return (a new voice begins behind its own short silence). */
static void quiet_runtime_sound(bool away, double seconds_away)
{
    void (*set_muted)(int) = (void (*)(int))dlsym(RTLD_DEFAULT, "recomp_dsound_service_adapter_set_muted");
    void (*reset_voice)(uint32_t) = (void (*)(uint32_t))dlsym(RTLD_DEFAULT, "recomp_audio_output_reset_voice");
    void (*reopen)(void) = (void (*)(void))dlsym(RTLD_DEFAULT, "recomp_ios_audio_reopen");
    if (away) {
        if (set_muted) set_muted(1);
        return;
    }
    /* Away for a while: iOS may have taken the sound path away (a long
       background ends the audio session), so the device is opened again. */
    if (seconds_away >= 10.0 && reopen) {
        reopen();
    } else if (reset_voice) {
        for (uint32_t slot = 0; slot < 256u; ++slot) reset_voice(slot);
    }
    if (set_muted) set_muted(0);
}

static void hold_while_away(void)
{
    if (s_holding || !s_away) return;
    s_holding = YES;
    quiet_runtime_sound(true, 0.0);
    pause_sound(true);
    SDL_Log("[ios-port] the app left: the game waits (%d sound device(s) paused)", s_paused_count);
    [s_view releaseAll];
    const CFAbsoluteTime since = CFAbsoluteTimeGetCurrent();
    while (s_away) {
        @autoreleasepool {
            CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.25, false);
        }
    }
    pause_sound(false);
    quiet_runtime_sound(false, CFAbsoluteTimeGetCurrent() - since);
    SDL_Log("[ios-port] back after %.1f s: the game goes on", CFAbsoluteTimeGetCurrent() - since);
    s_holding = NO;
}

static void leave(const char *why)
{
    if (s_away) return;
    s_away = YES;
    SDL_Log("[ios-port] %s", why);
    /* Not inside the UIKit callback that told us: the block runs on the next
       pass of the main run loop, which the game pumps every frame. */
    CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopDefaultMode, ^{ hold_while_away(); });
    CFRunLoopWakeUp(CFRunLoopGetMain());
}

static void come_back(void)
{
    s_away = NO;
}

static bool SDLCALL lifecycle_watch(void *userdata, SDL_Event *event)
{
    (void)userdata;
    if (event->type == SDL_EVENT_DID_ENTER_BACKGROUND) leave("SDL: background");
    else if (event->type == SDL_EVENT_WILL_ENTER_FOREGROUND || event->type == SDL_EVENT_DID_ENTER_FOREGROUND) come_back();
    return true;
}

void port_lifecycle_install(void)
{
    NSNotificationCenter *nc = NSNotificationCenter.defaultCenter;
    /* Inactive too (Control Center, a call, the app switcher): the game
       pauses as the other ports do; it goes on when the app is active again. */
    [nc addObserverForName:UIApplicationWillResignActiveNotification object:nil queue:nil
                usingBlock:^(NSNotification *note) { leave("the app is inactive"); }];
    [nc addObserverForName:UIApplicationDidEnterBackgroundNotification object:nil queue:nil
                usingBlock:^(NSNotification *note) { leave("the app is in the background"); }];
    [nc addObserverForName:UIApplicationDidBecomeActiveNotification object:nil queue:nil
                usingBlock:^(NSNotification *note) { come_back(); }];
    [nc addObserverForName:NSProcessInfoThermalStateDidChangeNotification object:nil queue:nil
                usingBlock:^(NSNotification *note) {
                    SDL_Log("[ios-port] thermal state %ld (0 nominal .. 3 critical)",
                            (long)NSProcessInfo.processInfo.thermalState);
                }];
    [nc addObserverForName:UIApplicationDidReceiveMemoryWarningNotification object:nil queue:nil
                usingBlock:^(NSNotification *note) { SDL_Log("[ios-port] iOS memory warning"); }];
    SDL_AddEventWatch(lifecycle_watch, NULL);
}
