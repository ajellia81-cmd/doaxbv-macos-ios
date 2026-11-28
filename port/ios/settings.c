/* SPDX-License-Identifier: GPL-3.0-or-later
 * settings.ini: the iOS counterpart of upstream's launcher.json. The keys map to
 * the same RECOMP_* variables upstream tools/run_game.py exports from the
 * launcher's choices. */
#include "port.h"

#include <SDL3/SDL.h>

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static const char kDefaults[] =
    "# DOAXBV iOS 설정 / settings. 바꾼 뒤 앱을 다시 실행하세요 (restart the app after editing).\n"
    "# 줄 앞의 # 은 주석이에요. 지운 줄은 기본값으로 돌아가요.\n"
    "\n"
    "# 화면비: screen (기기 화면에 꽉, 3D는 옆으로 더 보여요), 16:9, 4:3\n"
    "aspect = screen\n"
    "# 렌더 높이: native (화면 픽셀과 1:1), 또는 480 (원본), 720, 960, 1080 ... 높을수록 무거워요\n"
    "resolution = native\n"
    "# HUD·메뉴: center (가운데 16:9에 원래 비율로), stretch (화면 폭으로 펴기)\n"
    "hud = center\n"
    "# MSAA: 1 (끔), 2, 4, 8\n"
    "msaa = 1\n"
    "# 안개 (fog)\n"
    "fog = 1\n"
    "# 음량 0..100 (0이면 소리 장치를 열지 않아요)\n"
    "volume = 100\n"
    "# 무음 스위치를 무시하고 소리 내기 (ignore the silent switch)\n"
    "ignore_silent_switch = 0\n"
    "# 라디오 셔플, 수영복 전부 열기 (Exhibition), 짧은 데모 컷, 자유 카메라\n"
    "music_shuffle = 0\n"
    "unlock_swimsuits = 0\n"
    "short_demo_cuts = 0\n"
    "free_camera = 0\n"
    "# 타이틀 대기 동작: default, no-cutscene, cpu-exhibition\n"
    "title_idle = default\n"
    "\n"
    "# 터치 버튼: auto (게임패드가 없을 때만), always, off\n"
    "touch_controls = auto\n"
    "# 터치 버튼 투명도 / 크기 (퍼센트)\n"
    "touch_opacity = 40\n"
    "touch_size = 100\n"
    "\n"
    "# 디스크 이미지를 풀고 검사가 끝나면 이미지를 지워 공간을 비워요 (0 = 남겨 둠)\n"
    "delete_iso_after_extract = 1\n"
    "\n"
    "# 고급: 다른 런타임 변수 (advanced: any other runtime variable)\n"
    "# env.RECOMP_GAME_HZ = 60\n";

typedef enum { ASPECT_SCREEN, ASPECT_16_9, ASPECT_4_3 } Aspect;

typedef struct {
    int resolution, msaa, volume; /* resolution 0 = native */
    Aspect aspect;
    bool fog, silent_switch, shuffle, swimsuits, demo_cuts, free_camera;
    char title_idle[32];
} Choices;

static void trim(char *s)
{
    char *start = s;
    while (*start && isspace((unsigned char)*start)) ++start;
    if (start != s) memmove(s, start, strlen(start) + 1);
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
}

static bool truthy(const char *v)
{
    return !strcmp(v, "1") || !strcasecmp(v, "true") || !strcasecmp(v, "yes") || !strcasecmp(v, "on");
}

static int clamp_int(const char *v, int lo, int hi, int fallback)
{
    char *end = NULL;
    errno = 0;
    long n = strtol(v, &end, 10);
    if (end == v || errno) return fallback;
    return (int)(n < lo ? lo : n > hi ? hi : n);
}

/* The first version wrote resolution = 960 and widescreen = 1 as defaults;
   a file that still has them untouched gets this version's (the screen's
   aspect, native pixels). An edited value stays. */
static void migrate(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return;
    char text[16384];
    const size_t n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = '\0';
    if (n == sizeof text - 1 || !strncmp(text, "aspect", 6) || strstr(text, "\naspect")) return;
    static const char *old_lines[] = {
        "# 3D 렌더 높이 (render height): 480 = 원본, 720, 960, 1080, 1440. 높을수록 무거워요.\n",
        "# 16:9 화면 (0 = 원본 4:3)\n",
        "widescreen = 1\n",
    };
    char out[20000];
    size_t o = 0;
    const char *p = text;
    while (*p) {
        const char *nl = strchr(p, '\n');
        const size_t len = nl ? (size_t)(nl - p) + 1 : strlen(p);
        bool drop = false;
        for (size_t i = 0; i < sizeof old_lines / sizeof old_lines[0]; ++i)
            if (len == strlen(old_lines[i]) && !strncmp(p, old_lines[i], len)) drop = true;
        if (len == strlen("resolution = 960\n") && !strncmp(p, "resolution = 960\n", len)) {
            o += (size_t)snprintf(out + o, sizeof out - o, "%s",
                "# 화면비: screen (기기 화면에 꽉, 3D는 옆으로 더 보여요), 16:9, 4:3\n"
                "aspect = screen\n"
                "# 렌더 높이: native (화면 픽셀과 1:1), 또는 480 (원본), 720, 960, 1080 ... 높을수록 무거워요\n"
                "resolution = native\n");
            drop = true;
        }
        if (!drop && o + len < sizeof out) {
            memcpy(out + o, p, len);
            o += len;
        }
        p += len;
    }
    out[o < sizeof out ? o : sizeof out - 1] = '\0';
    if (strncmp(out, "aspect", 6) && !strstr(out, "\naspect")) {
        o += (size_t)snprintf(out + o, sizeof out - o, "%s", "\naspect = screen\n");
    }
    f = fopen(path, "w");
    if (!f) return;
    fwrite(out, 1, o, f);
    fclose(f);
    SDL_Log("[ios-port] settings.ini: moved to this version's defaults (aspect, native resolution)");
}

static void set_default(const char *name, const char *value)
{
    if (!getenv(name)) setenv(name, value, 0);
}

void port_settings_load(const char *base, int screen_w, int screen_h, PortSettings *out)
{
    Choices c = {0, 1, 100, ASPECT_SCREEN, true, false, false, false, false, false, "default"};
    *out = (PortSettings){PORT_TOUCH_AUTO, 0.40f, 1.0f, true};

    char path[1024];
    snprintf(path, sizeof path, "%s/settings.ini", base);
    struct stat st;
    if (stat(path, &st) != 0) {
        FILE *f = fopen(path, "wx");
        if (f) {
            fputs(kDefaults, f);
            fclose(f);
        }
    }
    migrate(path);
    FILE *f = fopen(path, "r");
    char line[512];
    while (f && fgets(line, sizeof line, f)) {
        char *hash = strchr(line, '#');
        if (hash) *hash = '\0';
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = line, *value = eq + 1;
        trim(key);
        trim(value);
        if (!*key) continue;
        if (!strncmp(key, "env.", 4) && key[4]) {
            set_default(key + 4, value);
        } else if (!strcmp(key, "resolution")) {
            c.resolution = !strcmp(value, "native") ? 0 : clamp_int(value, 240, 2880, c.resolution);
        } else if (!strcmp(key, "aspect")) {
            c.aspect = !strcmp(value, "16:9") ? ASPECT_16_9 : !strcmp(value, "4:3") ? ASPECT_4_3 : ASPECT_SCREEN;
        } else if (!strcmp(key, "hud")) {
            set_default("RECOMP_IOS_HUD", !strcmp(value, "stretch") ? "stretch" : "center");
        } else if (!strcmp(key, "msaa")) {
            c.msaa = clamp_int(value, 1, 8, c.msaa);
        } else if (!strcmp(key, "volume")) {
            c.volume = clamp_int(value, 0, 100, c.volume);
        } else if (!strcmp(key, "widescreen")) {
            /* The first version's key: 0 was 4:3. */
            if (!truthy(value)) c.aspect = ASPECT_4_3;
        } else if (!strcmp(key, "fog")) {
            c.fog = truthy(value);
        } else if (!strcmp(key, "ignore_silent_switch")) {
            c.silent_switch = truthy(value);
        } else if (!strcmp(key, "music_shuffle")) {
            c.shuffle = truthy(value);
        } else if (!strcmp(key, "unlock_swimsuits")) {
            c.swimsuits = truthy(value);
        } else if (!strcmp(key, "short_demo_cuts")) {
            c.demo_cuts = truthy(value);
        } else if (!strcmp(key, "free_camera")) {
            c.free_camera = truthy(value);
        } else if (!strcmp(key, "title_idle")) {
            if (!strcmp(value, "default") || !strcmp(value, "no-cutscene") || !strcmp(value, "cpu-exhibition"))
                snprintf(c.title_idle, sizeof c.title_idle, "%s", value);
        } else if (!strcmp(key, "touch_controls")) {
            out->touch = !strcmp(value, "always") ? PORT_TOUCH_ALWAYS
                       : !strcmp(value, "off") ? PORT_TOUCH_OFF : PORT_TOUCH_AUTO;
        } else if (!strcmp(key, "touch_opacity")) {
            out->touch_opacity = clamp_int(value, 5, 100, 40) / 100.0f;
        } else if (!strcmp(key, "touch_size")) {
            out->touch_scale = clamp_int(value, 50, 200, 100) / 100.0f;
        } else if (!strcmp(key, "delete_iso_after_extract")) {
            out->delete_iso = truthy(value);
        } else {
            SDL_Log("[ios-port] settings.ini: unknown key '%s'", key);
        }
    }
    if (f) fclose(f);

    /* The picture: its aspect from the screen (an iPhone 18 Pro Max is
       2868 x 1320, 2.17:1), its height from the screen's pixels. */
    const int longer = screen_w > screen_h ? screen_w : screen_h;
    const int shorter = screen_w > screen_h ? screen_h : screen_w;
    const double screen_ratio = shorter > 0 ? (double)longer / shorter : 16.0 / 9.0;
    double picture = c.aspect == ASPECT_4_3 ? 4.0 / 3.0 : 16.0 / 9.0;
    if (c.aspect == ASPECT_SCREEN) {
        if (screen_ratio > 16.0 / 9.0 + 0.01) picture = screen_ratio;
        else if (screen_ratio < 1.6) picture = 4.0 / 3.0; /* an iPad */
    }
    const bool widescreen = picture > 1.4;
    char value[64];
    if (widescreen && picture > 16.0 / 9.0 + 0.01) {
        snprintf(value, sizeof value, "%.5f", picture);
        set_default("RECOMP_D3D_ASPECT", value);
    }
    int height = c.resolution;
    if (height == 0) {
        /* Rows shown 1:1 on the screen: its short side, or less when the
           picture is wider than the screen (pillarbox vs letterbox). */
        height = shorter > 0 ? (picture <= screen_ratio ? shorter : (int)(longer / picture + 0.5)) : 960;
    }
    if (height < 480) height = 480;
    snprintf(value, sizeof value, "%.4f", height / 480.0);
    set_default("RECOMP_D3D_SCALE", value);
    snprintf(value, sizeof value, "%d", c.msaa);
    set_default("RECOMP_D3D_MSAA", value);
    set_default("RECOMP_D3D_WIDESCREEN", widescreen ? "1" : "0");
    set_default("RECOMP_D3D_FOG", c.fog ? "1" : "0");
    snprintf(value, sizeof value, "%.4f", c.volume / 100.0);
    set_default("RECOMP_AUDIO_GAIN", value);
    set_default("RECOMP_MUSIC_SHUFFLE", c.shuffle ? "1" : "0");
    set_default("RECOMP_UNLOCK_SWIMSUITS", c.swimsuits ? "1" : "0");
    set_default("RECOMP_TITLE_IDLE", c.title_idle);
    if (c.demo_cuts) set_default("RECOMP_DEMO_CUT_HOLD", "12");
    if (c.free_camera) set_default("RECOMP_FREE_CAMERA", "1");
    set_default("RECOMP_PERF_COUNTER", "1");

    char folder[1024];
    snprintf(folder, sizeof folder, "%s/UserMusic", base);
    set_default("RECOMP_USER_MUSIC", folder);
    snprintf(folder, sizeof folder, "%s/Screenshots", base);
    set_default("RECOMP_SCREENSHOT_DIR", folder);

    /* SDL's iOS audio session: SoloAmbient follows the silent switch, Playback ignores it. */
    SDL_SetHint(SDL_HINT_AUDIO_CATEGORY, c.silent_switch ? "playback" : "soloambient");

    SDL_Log("[ios-port] settings: screen %dx%d, picture %.4f:1 at %d lines (scale %s), msaa=%d fog=%d volume=%d touch=%d",
            longer, shorter, picture, height, getenv("RECOMP_D3D_SCALE"), c.msaa, c.fog, c.volume, (int)out->touch);
}
