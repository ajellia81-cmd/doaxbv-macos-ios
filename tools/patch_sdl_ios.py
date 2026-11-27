#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Adapt the iOS copy of SDL3 for the converted runner. Stops if SDL changed.

Upstream's presenter (recomp-runtime/d3d_presenter_sdl_gpu.cpp) creates its
window without SDL_WINDOW_HIGH_PIXEL_DENSITY: right on macOS, where the window
is a desktop window, but on UIKit SDL then sizes the Metal drawable in points,
a third of an iPhone's pixels. The app is always full screen, so the iOS SDL
treats every window as high density instead of changing the runner.
"""
from pathlib import Path
import sys

root = Path(sys.argv[1])
path = root / "src/video/uikit/SDL_uikitwindow.m"
source = path.read_text()
marker = "    /* DOAXBV iOS port: native pixels */\n"
anchor = """bool UIKit_CreateWindow(SDL_VideoDevice *_this, SDL_Window *window, SDL_PropertiesID create_props)
{
    @autoreleasepool {
"""
if marker in source:
    print("SDL iOS patch: already applied")
    sys.exit(0)
if source.count(anchor) != 1:
    sys.exit(f"SDL iOS patch: UIKit_CreateWindow changed in {path}; review the patch")
source = source.replace(anchor, anchor + marker +
                        "        window->flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;\n")
path.write_text(source)
print("SDL iOS patch: every UIKit window is high pixel density")
