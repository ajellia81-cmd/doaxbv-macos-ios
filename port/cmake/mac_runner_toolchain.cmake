# SPDX-License-Identifier: GPL-3.0-or-later
# Passed to upstream's build through the CMAKE_TOOLCHAIN_FILE environment variable
# (tools/build_ios.sh), so tools/build_game.py runs unchanged. It only pins the
# host build (arm64, the port's SDL3) and adds mac_runner_hook.cmake.
set(CMAKE_OSX_ARCHITECTURES arm64 CACHE STRING "" FORCE)
set(CMAKE_OSX_DEPLOYMENT_TARGET "$ENV{DOAXBV_MAC_MIN}" CACHE STRING "" FORCE)

if(NOT DEFINED ENV{DOAXBV_SDL3_MAC_PREFIX} OR NOT DEFINED ENV{DOAXBV_PORT_ROOT})
    message(FATAL_ERROR "Run this build through tools/build_ios.sh")
endif()
# The SDL3 this port built, never a Homebrew one: its ABI must match the iOS SDL3
# that replaces it in the app.
set(SDL3_DIR "$ENV{DOAXBV_SDL3_MAC_PREFIX}/lib/cmake/SDL3" CACHE PATH "" FORCE)
list(PREPEND CMAKE_PREFIX_PATH "$ENV{DOAXBV_SDL3_MAC_PREFIX}")
set(CMAKE_FIND_PACKAGE_PREFER_CONFIG ON)

set(CMAKE_PROJECT_INCLUDE "$ENV{DOAXBV_PORT_ROOT}/port/cmake/mac_runner_hook.cmake")
