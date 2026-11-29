/* iOS port (tools/patch_upstream_ios.py): the game's 2D at the screen's aspect.
 *
 * With RECOMP_D3D_ASPECT the back buffer is wider than 16:9 and the game's
 * 720-wide screen spreads over it. What the 2D task draws (0x0008A970: text,
 * portraits, menus; upstream docs/free-camera.md) is pulled into the middle
 * 16:9 so it keeps its proportions:
 *  - its screen-space quads and lines on the back buffer (a full-width quad,
 *    a backdrop or a fade, keeps the full width);
 *  - its 3D on the back buffer (menu item previews): fixed-function draws
 *    move their model origin (the shape is already right, projected at the
 *    screen's aspect), vertex programs scale through vs/vo;
 *  - its reads of the back buffer (the frosted glass behind a panel, a
 *    blurred backdrop): the presenter hands it the middle 16:9 stretched to
 *    the whole texture, so any copy of the screen it makes, through any
 *    texture set or chain of offscreen targets, matches where its panels are
 *    drawn (a backdrop drawn full width from such a copy shows the middle).
 * Movie frames (the texture the CRI decoder wrote) are pulled in whichever
 * task draws them, full width or not. RECOMP_IOS_HUD=stretch turns all of it
 * off; RECOMP_IOS_HUD_TRACE=1 logs each distinct kind of draw met and what
 * was done with it. The scheduler keeps the running task's index at
 * 0x5F2E5C and its 32-byte records from 0x5F2C38 (+0xC: the function). */

#define IOS_PORT_UI_TASK 0x0008A970u
#define IOS_PORT_SCREEN_W 720.0f /* the back buffer is 720x480 */

static float ios_port_ui_squeeze(void)
{
    static float squeeze = -1.0f;
    if (squeeze < 0.0f) {
        const char *aspect_env = getenv("RECOMP_D3D_ASPECT");
        const char *hud = getenv("RECOMP_IOS_HUD");
        const char *wide = getenv("RECOMP_D3D_WIDESCREEN");
        const float aspect = aspect_env ? strtof(aspect_env, NULL) : 0.0f;
        squeeze = 0.0f;
        if (isfinite(aspect) && aspect > 16.0f / 9.0f + 0.01f && aspect < 4.0f &&
            !(hud && strcmp(hud, "stretch") == 0) && !(wide && strcmp(wide, "0") == 0)) {
            squeeze = (16.0f / 9.0f) / aspect;
            fprintf(stderr, "recomp ios: 2D task drawn in the middle 16:9 (x %.4f)\n", squeeze);
        }
    }
    return squeeze;
}

static uint32_t ios_port_task_function(void)
{
    const uint32_t task = *recomp_memory_u32(0x005F2E5Cu);
    return task < 17u ? *recomp_memory_u32(0x005F2C38u + task * 0x20u + 0x0Cu) : 0u;
}

static bool ios_port_on_backbuffer(uint32_t device)
{
    return *recomp_memory_u32(device + D3D_CURRENT_RENDER_TARGET_OFFSET) ==
           *recomp_memory_u32(device + D3D_BACK_BUFFER_OFFSET);
}

/* RECOMP_IOS_HUD_TRACE: one line per distinct kind of draw. */
static void ios_port_trace(const char *path, uint32_t task, bool backbuffer, uint32_t fvf, uint32_t count,
    float x0, float x1, float y0, float y1, float u0, float u1, const RecompD3dPresenterDrawCommand *draw,
    const char *decision)
{
    static int on = -1;
    static uint32_t seen[8192];
    static unsigned lines;
    if (on < 0) {
        const char *env = getenv("RECOMP_IOS_HUD_TRACE");
        on = env && *env && strcmp(env, "0") != 0;
    }
    if (!on || lines >= 4000u) return;
    const RecompD3dTextureDesc *t = draw && draw->has_texture ? &draw->texture : NULL;
    uint32_t h = 2166136261u;
#define IOS_MIX(v) (h = (h ^ (uint32_t)(v)) * 16777619u)
    for (const char *p = path; *p; ++p) IOS_MIX(*p);
    for (const char *p = decision; *p; ++p) IOS_MIX(*p);
    IOS_MIX(task); IOS_MIX(backbuffer); IOS_MIX(fvf);
    IOS_MIX((int)(x0 / 16.0f)); IOS_MIX((int)(x1 / 16.0f)); IOS_MIX((int)(y0 / 16.0f)); IOS_MIX((int)(y1 / 16.0f));
    IOS_MIX(t ? t->width : 0u); IOS_MIX(t ? t->height : 0u); IOS_MIX(t ? t->linear : 0u);
    IOS_MIX(draw ? draw->texture_is_backbuffer * 2 + draw->texture_is_frontbuffer : 0);
#undef IOS_MIX
    if (h == 0u) h = 1u;
    for (uint32_t i = h & 8191u, n = 0u; n < 8192u; i = (i + 1u) & 8191u, ++n) {
        if (seen[i] == h) return;
        if (seen[i] == 0u) { seen[i] = h; break; }
    }
    ++lines;
    fprintf(stderr,
        "recomp ios hud: %s task=%08x rt=%s:%ux%u fvf=%03x n=%u x=%.1f..%.1f y=%.1f..%.1f u=%.3f..%.3f tex=%s%s%ux%u%s -> %s\n",
        path, task, backbuffer ? "back" : "offscreen", draw ? draw->target.color.width : 0u,
        draw ? draw->target.color.height : 0u, fvf, count, x0, x1, y0, y1, u0, u1,
        draw && draw->texture_is_backbuffer ? "backbuffer:" : draw && draw->texture_is_frontbuffer ? "frontbuffer:" : "",
        t ? "" : "none", t ? t->width : 0u, t ? t->height : 0u, t && t->linear ? " linear" : "", decision);
}

/* The frames the movie decoder wrote (cri_service_adapter.c). */
static struct { const uint8_t *start, *end; } ios_port_movie[4];
static unsigned ios_port_movie_next;

void recomp_ios_port_note_movie(const void *output, size_t bytes)
{
    const uint8_t *start = output;
    for (unsigned i = 0u; i < 4u; ++i)
        if (ios_port_movie[i].start == start) { ios_port_movie[i].end = start + bytes; return; }
    ios_port_movie[ios_port_movie_next].start = start;
    ios_port_movie[ios_port_movie_next].end = start + bytes;
    ios_port_movie_next = (ios_port_movie_next + 1u) % 4u;
}

static bool ios_port_is_movie(const void *texture)
{
    const uint8_t *p = texture;
    for (unsigned i = 0u; p != NULL && i < 4u; ++i)
        if (ios_port_movie[i].start != NULL && p >= ios_port_movie[i].start && p < ios_port_movie[i].end) return true;
    return false;
}

/* Offscreen targets holding a whole copy of the screen as the 2D task read
   it (the middle 16:9), directly or through a full-target pass (a blur). */
static uint32_t ios_port_screen_copies[8];
static unsigned ios_port_screen_copy_next;

static bool ios_port_is_screen_copy(uint32_t data)
{
    for (unsigned i = 0u; data != 0u && i < 8u; ++i)
        if (ios_port_screen_copies[i] == data) return true;
    return false;
}

static void ios_port_note_screen_copy(uint32_t data)
{
    if (data == 0u || ios_port_is_screen_copy(data)) return;
    ios_port_screen_copies[ios_port_screen_copy_next] = data;
    ios_port_screen_copy_next = (ios_port_screen_copy_next + 1u) % 8u;
}

/* Screen-space (XYZRHW) quads and lines. Returns a moved copy of the
   vertices, or NULL to draw them as they are. Texture coordinates are never
   touched: what the 2D task reads of the back buffer is the middle 16:9
   stretched to the whole texture (ios_port_centre_screen_read, done by the
   presenter), so every copy of the screen it makes lines up with its moved
   panels in whatever texture set or chain of offscreen targets it uses. */
static uint8_t *ios_port_center_ui(uint32_t device, const uint8_t *vertex_bytes, uint32_t count,
    uint32_t stride, uint32_t fvf, const RecompD3dPresenterDrawCommand *draw)
{
    const float squeeze = ios_port_ui_squeeze();
    if (squeeze <= 0.0f || fvf == 0x42u || count == 0u || stride < 16u) return NULL;
    const float W = IOS_PORT_SCREEN_W;
    const uint32_t task = ios_port_task_function();
    const bool ui = task == IOS_PORT_UI_TASK;
    const bool back = ios_port_on_backbuffer(device);
    const bool movie = ios_port_is_movie(draw->has_texture ? draw->texture_bytes : NULL);

    float low = INFINITY, high = -INFINITY, top = INFINITY, bottom = -INFINITY;
    for (uint32_t i = 0u; i < count; ++i) {
        float x, y;
        memcpy(&x, vertex_bytes + i * stride, sizeof x);
        memcpy(&y, vertex_bytes + i * stride + 4u, sizeof y);
        low = fminf(low, x);
        high = fmaxf(high, x);
        top = fminf(top, y);
        bottom = fmaxf(bottom, y);
    }
    const uint32_t texture_sets = (fvf >> 8) & 0xFu;
    const uint32_t uv = 16u + ((fvf & 0x40u) ? 4u : 0u) + ((fvf & 0x80u) ? 4u : 0u);
    float ulow = 0.0f, uhigh = 0.0f;
    if (texture_sets > 0u && uv + 8u <= stride) {
        ulow = INFINITY;
        uhigh = -INFINITY;
        for (uint32_t i = 0u; i < count; ++i) {
            float u;
            memcpy(&u, vertex_bytes + i * stride + uv, sizeof u);
            ulow = fminf(ulow, u);
            uhigh = fmaxf(uhigh, u);
        }
    }

    const char *decision;
    bool move_x = false, zoom_v = false;
    const uint32_t source = draw->has_texture ? draw->texture.data : 0u;
    if (!back) {
        /* A whole read of the screen, or a full pass over such a copy. */
        const float unit = draw->texture.linear ? (float)draw->texture.width : 1.0f;
        const float target_w = (float)draw->target.color.width;
        const bool whole_read = draw->ios_center_screen_read && ulow <= unit * 0.01f && uhigh >= unit * 0.99f;
        const bool full_pass = ios_port_is_screen_copy(source) && target_w > 0.0f &&
                               low <= 1.0f && high >= target_w - 1.0f;
        if (ui && (whole_read || full_pass)) ios_port_note_screen_copy(draw->target.color.data);
        decision = ui && draw->ios_center_screen_read ? "keep (offscreen, reads the middle 16:9)" :
                   ui && full_pass ? "keep (offscreen, passes a screen copy on)" : "keep (offscreen)";
    } else if (!ui && !movie) decision = "keep (not the 2D task)";
    else if (!movie && low <= 1.0f && high >= W - 1.0f) {
        /* A full-width backdrop from a screen copy holds the middle 16:9:
           show it at its own proportions, cut top and bottom. */
        zoom_v = ui && ios_port_is_screen_copy(source) && texture_sets > 0u && uv + 8u <= stride;
        decision = zoom_v ? "keep (full width), screen copy shown unstretched" : "keep (full width)";
    }
    else if (low < -W || high > W * 2.0f) decision = "keep (not the 720-wide screen)";
    else { move_x = true; decision = movie ? "movie pulled in" : "pulled in"; }
    ios_port_trace("quad", task, back, fvf, count, low, high, top, bottom, ulow, uhigh, draw, decision);
    if (!move_x && !zoom_v) return NULL;

    uint8_t *copy = malloc((size_t)count * stride);
    if (copy == NULL) return NULL;
    memcpy(copy, vertex_bytes, (size_t)count * stride);
    float vlow = INFINITY, vhigh = -INFINITY;
    for (uint32_t i = 0u; zoom_v && i < count; ++i) {
        float v;
        memcpy(&v, copy + i * stride + uv + 4u, sizeof v);
        vlow = fminf(vlow, v);
        vhigh = fmaxf(vhigh, v);
    }
    for (uint32_t i = 0u; i < count; ++i) {
        uint8_t *vertex = copy + i * stride;
        if (move_x) {
            float x;
            memcpy(&x, vertex, sizeof x);
            x = W * 0.5f + (x - W * 0.5f) * squeeze;
            memcpy(vertex, &x, sizeof x);
        }
        if (zoom_v) {
            const float centre = (vlow + vhigh) * 0.5f;
            float v;
            memcpy(&v, vertex + uv + 4u, sizeof v);
            v = centre + (v - centre) * squeeze;
            memcpy(vertex + uv + 4u, &v, sizeof v);
        }
    }
    return copy;
}

/* The 2D task reading the back buffer (attach_backbuffer_texture): the
   presenter gives it the middle 16:9, where its panels are. */
static bool ios_port_centre_screen_read(void)
{
    return ios_port_ui_squeeze() > 0.0f && ios_port_task_function() == IOS_PORT_UI_TASK;
}

/* Fixed-function 3D (the item previews of the shop and the menus): the
   game already projects it at the screen's aspect, so its shape is right;
   only where it stands moves. Its model origin goes from clip x c to s * c:
   clip.x += (s - 1) * c * clip.w, which keeps every vertex's offset from the
   origin as the game drew it. */
static void ios_port_shift_origin(float m[16], float squeeze)
{
    if (!(fabsf(m[15]) > 1e-6f)) return;
    const float c = m[12] / m[15];
    if (!isfinite(c)) return;
    for (uint32_t r = 0u; r < 4u; ++r) m[r * 4u] += (squeeze - 1.0f) * c * m[r * 4u + 3u];
}

static void ios_port_center_transform(uint32_t device, RecompD3dPresenterDrawCommand *draw)
{
    const float squeeze = ios_port_ui_squeeze();
    if (squeeze <= 0.0f) return;
    const uint32_t task = ios_port_task_function();
    const bool back = ios_port_on_backbuffer(device);
    const bool pull = task == IOS_PORT_UI_TASK && back;
    ios_port_trace("3d", task, back, draw->fvf, draw->vertex_count, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, draw,
        pull ? "moved to the middle" : task == IOS_PORT_UI_TASK ? "keep (offscreen)" : "keep (not the 2D task)");
    if (!pull) return;
    ios_port_shift_origin(draw->transform, squeeze);
    for (uint32_t k = 0u; k < draw->blend_weight_count && k < 3u; ++k) ios_port_shift_origin(draw->blend_transforms[k], squeeze);
}

/* Vertex programs: their screen mapping is vs * position + vo. */
static void ios_port_center_program(uint32_t device, float *vs, float *vo, float scale, float offset)
{
    const float squeeze = ios_port_ui_squeeze();
    if (squeeze <= 0.0f) return;
    const uint32_t task = ios_port_task_function();
    const bool back = ios_port_on_backbuffer(device);
    const bool pull = task == IOS_PORT_UI_TASK && back;
    ios_port_trace("program", task, back, 0u, 0u, vo[0] - fabsf(vs[0]), vo[0] + fabsf(vs[0]),
        vo[1] - fabsf(vs[1]), vo[1] + fabsf(vs[1]), 0.0f, 0.0f, NULL,
        pull ? "pulled in" : "keep");
    if (!pull) return;
    const float center = IOS_PORT_SCREEN_W * 0.5f * scale + offset;
    vs[0] *= squeeze;
    vo[0] = center + (vo[0] - center) * squeeze;
}

