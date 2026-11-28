/* iOS port (tools/patch_upstream_ios.py): the game's 2D at the screen's aspect.
 *
 * With RECOMP_D3D_ASPECT the back buffer is wider than 16:9 and the game's
 * 720-wide screen spreads over it. What the 2D task draws (0x0008A970: text,
 * portraits, menus; upstream docs/free-camera.md) is pulled into the middle
 * 16:9 so it keeps its proportions:
 *  - its screen-space quads and lines on the back buffer (a full-width quad,
 *    a backdrop or a fade, keeps the full width);
 *  - its 3D on the back buffer (menu item previews): fixed-function draws
 *    through their transform's x column, vertex programs through vs/vo;
 *  - its reads of part of the screen into an offscreen copy (the frosted
 *    glass behind a panel), so the copy holds what is behind the moved panel;
 *  - a back-buffer quad whose texture coordinates follow its screen position
 *    gets them moved with it.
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
    float x0, float x1, float u0, float u1, const RecompD3dPresenterDrawCommand *draw, const char *decision)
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
    IOS_MIX((int)(x0 / 16.0f)); IOS_MIX((int)(x1 / 16.0f));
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
        "recomp ios hud: %s task=%08x rt=%s fvf=%03x n=%u x=%.1f..%.1f u=%.3f..%.3f tex=%s%s%ux%u%s -> %s\n",
        path, task, backbuffer ? "back" : "offscreen", fvf, count, x0, x1, u0, u1,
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

/* Screen-space (XYZRHW) quads and lines. Returns a moved copy of the
   vertices, or NULL to draw them as they are. */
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
    const bool reads_screen = draw->has_texture && (draw->texture_is_backbuffer || draw->texture_is_frontbuffer);

    float low = INFINITY, high = -INFINITY;
    for (uint32_t i = 0u; i < count; ++i) {
        float x;
        memcpy(&x, vertex_bytes + i * stride, sizeof x);
        low = fminf(low, x);
        high = fmaxf(high, x);
    }
    const uint32_t texture_sets = (fvf >> 8) & 0xFu;
    const uint32_t uv = 16u + ((fvf & 0x40u) ? 4u : 0u) + ((fvf & 0x80u) ? 4u : 0u);
    const bool has_uv = texture_sets > 0u && uv + 8u <= stride;
    float ulow = 0.0f, uhigh = 0.0f, u_at_low = 0.0f, u_at_high = 0.0f;
    if (has_uv) {
        ulow = INFINITY;
        uhigh = -INFINITY;
        for (uint32_t i = 0u; i < count; ++i) {
            float x, u;
            memcpy(&x, vertex_bytes + i * stride, sizeof x);
            memcpy(&u, vertex_bytes + i * stride + uv, sizeof u);
            ulow = fminf(ulow, u);
            uhigh = fmaxf(uhigh, u);
            if (x == low) u_at_low = u;
            if (x == high) u_at_high = u;
        }
    }

    const char *decision;
    bool move_x = false, move_u_by_screen = false, move_u_by_x = false;
    bool follow[4] = {false, false, false, false};
    float follow_slope[4] = {0.0f, 0.0f, 0.0f, 0.0f}, follow_intercept[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (!back) {
        /* The 2D task copying part of the screen into a texture of its own
           (the frosted glass behind a panel): read where the panel now is. */
        const float unit = draw->texture.linear ? (float)draw->texture.width : 1.0f;
        if (!ui || !reads_screen || !has_uv) decision = "keep (offscreen)";
        else if (ulow <= unit * 0.01f && uhigh >= unit * 0.99f) decision = "keep (whole-screen read)";
        else { decision = "screen read pulled in"; move_u_by_screen = true; }
    } else if (!ui && !movie) {
        decision = "keep (not the 2D task)";
    } else if (!movie && low <= 1.0f && high >= W - 1.0f) {
        decision = "keep (full width)";
    } else if (low < -W || high > W * 2.0f) {
        decision = "keep (not the 720-wide screen)";
    } else {
        move_x = true;
        decision = movie ? "movie pulled in" : "pulled in";
        if (!movie && has_uv && high - low > 1.0f) {
            /* u = a * x + b, b about 0: that texture coordinate set shows a
               copy of the screen (the frosted glass of a panel samples the
               screen copy in its second or third set). */
            for (uint32_t set = 0u; set < texture_sets && set < 4u; ++set) {
                const uint32_t at = uv + set * 8u;
                if (at + 4u > stride) break;
                float ua = 0.0f, ub = 0.0f;
                for (uint32_t i = 0u; i < count; ++i) {
                    float x, u;
                    memcpy(&x, vertex_bytes + i * stride, sizeof x);
                    memcpy(&u, vertex_bytes + i * stride + at, sizeof u);
                    if (x == low) ua = u;
                    if (x == high) ub = u;
                }
                const float a = (ub - ua) / (high - low);
                const float b = ua - a * low;
                const float unit = a * W;
                bool mapped = isfinite(a) && a > 0.0f && (fabsf(unit - 1.0f) <= 0.05f || unit >= 128.0f) &&
                              fabsf(b) <= unit * 0.02f;
                for (uint32_t i = 0u; mapped && i < count; ++i) {
                    float x, u;
                    memcpy(&x, vertex_bytes + i * stride, sizeof x);
                    memcpy(&u, vertex_bytes + i * stride + at, sizeof u);
                    mapped = fabsf(u - (a * x + b)) <= unit * 0.01f;
                }
                if (mapped) {
                    follow[set] = true;
                    follow_slope[set] = a;
                    follow_intercept[set] = b;
                    move_u_by_x = true;
                }
            }
            if (move_u_by_x) decision = follow[0] ? "pulled in, screen texture follows" : "pulled in, screen copy in a later set follows";
        }
    }
    ios_port_trace("quad", task, back, fvf, count, low, high, ulow, uhigh, draw, decision);
    if (!move_x && !move_u_by_screen) return NULL;

    uint8_t *copy = malloc((size_t)count * stride);
    if (copy == NULL) return NULL;
    memcpy(copy, vertex_bytes, (size_t)count * stride);
    const float unit = draw->texture.linear ? (float)draw->texture.width : 1.0f;
    for (uint32_t i = 0u; i < count; ++i) {
        uint8_t *v = copy + i * stride;
        if (move_x) {
            float x;
            memcpy(&x, v, sizeof x);
            x = W * 0.5f + (x - W * 0.5f) * squeeze;
            memcpy(v, &x, sizeof x);
            for (uint32_t set = 0u; move_u_by_x && set < 4u; ++set) {
                if (!follow[set]) continue;
                const float u = follow_slope[set] * x + follow_intercept[set];
                memcpy(v + uv + set * 8u, &u, sizeof u);
            }
        }
        if (move_u_by_screen) {
            float u;
            memcpy(&u, v + uv, sizeof u);
            u = unit * 0.5f + (u - unit * 0.5f) * squeeze;
            memcpy(v + uv, &u, sizeof u);
        }
    }
    return copy;
}

/* Fixed-function 3D: the presenter draws over the whole target, so the x of
   clip space scaled about 0 is the picture pulled to the screen's middle. */
static void ios_port_center_transform(uint32_t device, RecompD3dPresenterDrawCommand *draw)
{
    const float squeeze = ios_port_ui_squeeze();
    if (squeeze <= 0.0f) return;
    const uint32_t task = ios_port_task_function();
    const bool back = ios_port_on_backbuffer(device);
    const bool pull = task == IOS_PORT_UI_TASK && back;
    ios_port_trace("3d", task, back, draw->fvf, draw->vertex_count, 0.0f, 0.0f, 0.0f, 0.0f, draw,
        pull ? "pulled in" : task == IOS_PORT_UI_TASK ? "keep (offscreen)" : "keep (not the 2D task)");
    if (!pull) return;
    for (uint32_t r = 0u; r < 4u; ++r) {
        draw->transform[r * 4u] *= squeeze;
        for (uint32_t k = 0u; k < draw->blend_weight_count && k < 3u; ++k) draw->blend_transforms[k][r * 4u] *= squeeze;
    }
}

/* Vertex programs: their screen mapping is vs * position + vo. */
static void ios_port_center_program(uint32_t device, float *vs, float *vo, float scale, float offset)
{
    const float squeeze = ios_port_ui_squeeze();
    if (squeeze <= 0.0f) return;
    const uint32_t task = ios_port_task_function();
    const bool back = ios_port_on_backbuffer(device);
    const bool pull = task == IOS_PORT_UI_TASK && back;
    ios_port_trace("program", task, back, 0u, 0u, vo[0] - fabsf(vs[0]), vo[0] + fabsf(vs[0]), 0.0f, 0.0f, NULL,
        pull ? "pulled in" : "keep");
    if (!pull) return;
    const float center = IOS_PORT_SCREEN_W * 0.5f * scale + offset;
    vs[0] *= squeeze;
    vo[0] = center + (vo[0] - center) * squeeze;
}

