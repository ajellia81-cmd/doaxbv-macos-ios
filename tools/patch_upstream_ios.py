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
