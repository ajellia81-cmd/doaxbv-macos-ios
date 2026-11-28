#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Small iOS changes to upstream's runtime sources (never its generated code).

RECOMP_D3D_ASPECT=<width/height> (port/ios/settings.c sets it from the screen,
2868/1320 = 2.17 on an iPhone 18 Pro Max) makes the widescreen picture that
wide, Hor+: the same height, more to the sides.

* runner.cpp: once default.xbe is in guest memory, the game's widescreen
  aspect constant becomes that ratio. It is the float 16/9 at 0x281468 in
  .rdata, read (when the Xbox's widescreen flag 0xA23B90 bit 0 is set) only by
  the game's five camera functions: the projection builder 0x23E80 called from
  0x23B10 (the view-projection at +0xD0 is made from it) and the four that turn
  the vertical field of view into the horizontal one for culling (0x245F9,
  0x2DF92, 0x2E998, 0x31748). So the 3D view and what is culled widen together.
* d3d_presenter_sdl_gpu.cpp: the widescreen back buffer gets that ratio
  instead of 16:9, so the wider view is drawn at full width, pixel for pixel.

2D (HUD, menus) is laid out by the game in its 640-wide screen and so spans
the full width too. Without RECOMP_D3D_ASPECT nothing changes.
"""
from pathlib import Path
import sys

root = Path(sys.argv[1]) / "recomp-runtime"
MARK = "iOS port (tools/patch_upstream_ios.py)"


def patch(name, edits):
    path = root / name
    source = path.read_text()
    if MARK in source:
        print(f"{name}: already patched")
        return
    for old, new in edits:
        if source.count(old) != 1:
            sys.exit(f"{name}: upstream changed near:\n{old}\nreview tools/patch_upstream_ios.py")
        source = source.replace(old, new)
    path.write_text(source)
    print(f"{name}: patched")


ASPECT_HELPER = f"""
// {MARK}: RECOMP_D3D_ASPECT, the widescreen picture's width / height.
// 0 = upstream's 16:9.
static float ios_port_aspect()
{{
    static const float aspect = [] {{
        const char *env = std::getenv("RECOMP_D3D_ASPECT");
        const float value = env ? std::strtof(env, nullptr) : 0.0f;
        return std::isfinite(value) && value > 1.0f && value < 4.0f ? value : 0.0f;
    }}();
    return aspect;
}}
"""

patch("d3d_presenter_sdl_gpu.cpp", [
    ("""inline uint32_t mainHeight(const RecompD3dPresenter *p) {""",
     ASPECT_HELPER + """
inline uint32_t mainHeight(const RecompD3dPresenter *p) {"""),
    ("""    return static_cast<uint32_t>(p->widescreen
        ? (height * 16u + 8u) / 9u
        : (height * 4u + 1u) / 3u);""",
     """    if (p->widescreen && ios_port_aspect() > 0.0f) {
        return static_cast<uint32_t>(height * ios_port_aspect() + 0.5f);
    }
    return static_cast<uint32_t>(p->widescreen
        ? (height * 16u + 8u) / 9u
        : (height * 4u + 1u) / 3u);"""),
    ("""    return p->scale == 1.0f
        ? p->config.width""",
     """    return p->scale == 1.0f && !(p->widescreen && ios_port_aspect() > 0.0f)
        ? p->config.width"""),
    ("""    const uint32_t main_w = (scale == 1.0f) ? config->width
        : (widescreen ? (main_h * 16u + 8u) / 9u : (main_h * 4u + 1u) / 3u);""",
     """    const bool ios_wide = widescreen && ios_port_aspect() > 0.0f;
    const uint32_t main_w = ios_wide ? static_cast<uint32_t>(main_h * ios_port_aspect() + 0.5f)
        : (scale == 1.0f) ? config->width
        : (widescreen ? (main_h * 16u + 8u) / 9u : (main_h * 4u + 1u) / 3u);"""),
])

patch("runner.cpp", [
    ("#include <cerrno>\n", "#include <cerrno>\n#include <cmath> // " + MARK + "\n"),
    ("""    if (!materializeKernelDataExports(metadata, memory, error)) {
        return false;
    }""",
     f"""    {{
        // {MARK}: the game's widescreen aspect (16/9 at 0x281468,
        // read only by its camera and culling functions) as RECOMP_D3D_ASPECT.
        const char *env = std::getenv("RECOMP_D3D_ASPECT");
        const char *wide = std::getenv("RECOMP_D3D_WIDESCREEN");
        const float aspect = env ? std::strtof(env, nullptr) : 0.0f;
        constexpr std::uint32_t kAspect = 0x00281468u;
        float current = 0.0f;
        if (std::isfinite(aspect) && aspect > 1.0f && aspect < 4.0f && !(wide && std::strcmp(wide, "0") == 0) &&
            kAspect + sizeof current <= memory.size()) {{
            std::memcpy(&current, memory.data() + kAspect, sizeof current);
            if (std::fabs(current - 16.0f / 9.0f) < 1e-5f) {{
                std::memcpy(memory.data() + kAspect, &aspect, sizeof aspect);
                std::fprintf(stderr, "recomp ios: widescreen aspect %.4f (was %.4f)\\n", aspect, current);
            }} else {{
                std::fprintf(stderr, "recomp ios: 0x281468 holds %.4f, not 16:9; aspect left alone\\n", current);
            }}
        }}
    }}

    if (!materializeKernelDataExports(metadata, memory, error)) {{
        return false;
    }}"""),
])

# The game's 2D (HUD, menus) back to its own proportions at a wider aspect:
# the screen-space quads and lines the 2D task draws to the back buffer are
# drawn from a copy whose x is pulled into the middle 16:9 of the 640-wide
# screen. 0x0008A970 is the task that draws the 2D text, portraits, menus and
# the demo's logo (upstream docs/free-camera.md); the scheduler keeps the
# running task's index at 0x5F2E5C and its 32-byte records from 0x5F2C38
# (+0xC: the task's function). A quad spanning the whole width (a backdrop, a
# fade) keeps the full width. Screen-space draws of the 3D scene's tasks (a lens
# flare, a marker over a character) already sit where the wider camera put
# them and are left alone. Movie frames (the quads whose texture is what the
# CRI decoder wrote) are pulled in too, full width or not, whichever task
# draws them. RECOMP_IOS_HUD=stretch turns this off.
UI_HELPER = f"""
/* {MARK}: the 2D task's screen-space draws pulled into the middle 16:9. */
static float ios_port_ui_squeeze(void)
{{
    static float squeeze = -1.0f;
    if (squeeze < 0.0f) {{
        const char *aspect_env = getenv("RECOMP_D3D_ASPECT");
        const char *hud = getenv("RECOMP_IOS_HUD");
        const char *wide = getenv("RECOMP_D3D_WIDESCREEN");
        const float aspect = aspect_env ? strtof(aspect_env, NULL) : 0.0f;
        squeeze = 0.0f;
        if (isfinite(aspect) && aspect > 16.0f / 9.0f + 0.01f && aspect < 4.0f &&
            !(hud && strcmp(hud, "stretch") == 0) && !(wide && strcmp(wide, "0") == 0)) {{
            squeeze = (16.0f / 9.0f) / aspect;
            fprintf(stderr, "recomp ios: 2D task drawn in the middle 16:9 (x %.4f)\\n", squeeze);
        }}
    }}
    return squeeze;
}}

/* The frames the movie decoder wrote (cri_service_adapter.c), so a movie
   quad keeps the movie's own proportions whichever task draws it. */
static struct {{ const uint8_t *start, *end; }} ios_port_movie[4];
static unsigned ios_port_movie_next;

void recomp_ios_port_note_movie(const void *output, size_t bytes)
{{
    const uint8_t *start = output;
    for (unsigned i = 0u; i < 4u; ++i)
        if (ios_port_movie[i].start == start) {{ ios_port_movie[i].end = start + bytes; return; }}
    ios_port_movie[ios_port_movie_next].start = start;
    ios_port_movie[ios_port_movie_next].end = start + bytes;
    ios_port_movie_next = (ios_port_movie_next + 1u) % 4u;
}}

static bool ios_port_is_movie(const void *texture)
{{
    const uint8_t *p = texture;
    for (unsigned i = 0u; p != NULL && i < 4u; ++i)
        if (ios_port_movie[i].start != NULL && p >= ios_port_movie[i].start && p < ios_port_movie[i].end) return true;
    return false;
}}

static uint8_t *ios_port_center_ui(uint32_t device, const uint8_t *vertex_bytes, uint32_t count,
    uint32_t stride, uint32_t fvf, const void *texture)
{{
    const float squeeze = ios_port_ui_squeeze();
    if (squeeze <= 0.0f || fvf == 0x42u || count == 0u || stride < 16u) return NULL;
    if (*recomp_memory_u32(device + D3D_CURRENT_RENDER_TARGET_OFFSET) !=
        *recomp_memory_u32(device + D3D_BACK_BUFFER_OFFSET)) return NULL;
    const bool movie = ios_port_is_movie(texture);
    const uint32_t task = *recomp_memory_u32(0x005F2E5Cu);
    if (!movie && (task >= 17u || *recomp_memory_u32(0x005F2C38u + task * 0x20u + 0x0Cu) != 0x0008A970u))
        return NULL;
    float low = INFINITY, high = -INFINITY;
    for (uint32_t i = 0u; i < count; ++i) {{
        float x;
        memcpy(&x, vertex_bytes + i * stride, sizeof x);
        low = fminf(low, x);
        high = fmaxf(high, x);
    }}
    const float width = 640.0f;
    if (!movie && low <= 1.0f && high >= width - 1.0f) return NULL; /* a full-width backdrop or fade */
    static bool movie_reported;
    if (movie && !movie_reported) {{
        movie_reported = true;
        fprintf(stderr, "recomp ios: movie frames drawn in the middle 16:9\\n");
    }}
    if (low < -width || high > width * 2.0f) return NULL;  /* not the 640-wide screen */
    uint8_t *copy = malloc((size_t)count * stride);
    if (copy == NULL) return NULL;
    memcpy(copy, vertex_bytes, (size_t)count * stride);
    for (uint32_t i = 0u; i < count; ++i) {{
        float x;
        memcpy(&x, copy + i * stride, sizeof x);
        x = width * 0.5f + (x - width * 0.5f) * squeeze;
        memcpy(copy + i * stride, &x, sizeof x);
    }}
    return copy;
}}

"""

patch("d3d_draw_adapter.c", [
    ("""static void recomp_d3d_draw_vertices_up_adapter(void)
{""", UI_HELPER + """static void recomp_d3d_draw_vertices_up_adapter(void)
{"""),
    ("""    uint32_t device = 0u, fvf = 0u;
    const char *decline = NULL;
""", """    uint32_t device = 0u, fvf = 0u;
    const char *decline = NULL;
    uint8_t *ios_ui_vertices = NULL; /* """ + MARK + """ */
"""),
    ("""    if (!attach_draw_state(device, &command.data.draw)) {
        decline = "up-render-target";
        goto finished;
    }
""", """    if (!attach_draw_state(device, &command.data.draw)) {
        decline = "up-render-target";
        goto finished;
    }
    ios_ui_vertices = ios_port_center_ui(device, vertex_bytes, count, stride, fvf,
        command.data.draw.has_texture ? command.data.draw.texture_bytes : NULL);
    if (ios_ui_vertices != NULL) command.data.draw.vertex_bytes = ios_ui_vertices;
"""),
    ("""finished:
    free(line_indices);
    if (device != 0u) capture_up(device, fvf, stride, vertices, count, decline);""",
     """finished:
    free(line_indices);
    free(ios_ui_vertices);
    if (device != 0u) capture_up(device, fvf, stride, vertices, count, decline);"""),
])

patch("cri_service_adapter.c", [
    ("""static void recomp_mwp_color_convert_adapter(void)
{""", """void recomp_ios_port_note_movie(const void *output, size_t bytes); /* """ + MARK + """ */

static void recomp_mwp_color_convert_adapter(void)
{"""),
    ("""            RECOMP_MOVIE_COLOR_TABLE_ENTRIES, output, (size_t)bytes, pitch)) {
        recomp_stop(2, "cri-movie:invalid-color-conversion");
    }
""", """            RECOMP_MOVIE_COLOR_TABLE_ENTRIES, output, (size_t)bytes, pitch)) {
        recomp_stop(2, "cri-movie:invalid-color-conversion");
    }
    recomp_ios_port_note_movie(output, (size_t)bytes);
"""),
])
