/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * mac_entry.cpp - the process entry of the macOS runner this port builds.
 *
 * tools/build_ios.sh compiles upstream runner.cpp with main renamed to
 * doaxbv_runner_main (port/cmake/mac_runner_hook.cmake) and adds this file to
 * recomp_program_runner. Nothing else of the upstream build changes.
 *
 * On macOS SDL_RunApp just calls doaxbv_entry, which runs the runner with the
 * arguments it was given, so the Mac build still behaves like upstream's.
 *
 * After macos-on-ios converts the app and the packager swaps in the iOS SDL3,
 * the same SDL_RunApp starts UIApplicationMain and calls doaxbv_entry from the
 * app delegate. The iOS app also carries Frameworks/libDOAXBVPort.dylib (built
 * with the iOS SDK, port/ios): when it is present, it prepares the game folder,
 * the disc and the touch controls and then calls the runner.
 */
#define SDL_MAIN_HANDLED 1
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <dlfcn.h>
#include <climits>
#include <cstdio>
#include <cstring>

/* runner.cpp is C++, so its renamed main keeps C++ linkage; this file is C++
   for the same reason. */
int doaxbv_runner_main(int argc, char **argv);

typedef int (*DoaxbvPortMain)(int argc, char **argv, int (*runner)(int, char **));

static int SDLCALL doaxbv_entry(int argc, char **argv)
{
    Dl_info info;
    /* The image that holds this function, not the process: inside LiveContainer
       the process executable is LiveContainer's own. */
    if (dladdr(reinterpret_cast<const void *>(&doaxbv_entry), &info) && info.dli_fname) {
        const char *slash = strrchr(info.dli_fname, '/');
        const int dir = slash ? (int)(slash - info.dli_fname) : 0;
        char path[PATH_MAX];
        const int n = snprintf(path, sizeof path, "%.*s/Frameworks/libDOAXBVPort.dylib", dir, info.dli_fname);
        if (n > 0 && n < (int)sizeof path) {
            void *port = dlopen(path, RTLD_NOW | RTLD_LOCAL);
            if (port) {
                DoaxbvPortMain port_main = reinterpret_cast<DoaxbvPortMain>(dlsym(port, "doaxbv_port_main"));
                if (port_main) {
                    return port_main(argc, argv, doaxbv_runner_main);
                }
                fprintf(stderr, "[ios-port] %s has no doaxbv_port_main\n", path);
            }
        }
    }
    return doaxbv_runner_main(argc, argv);
}

int main(int argc, char **argv)
{
    return SDL_RunApp(argc, argv, doaxbv_entry, nullptr);
}
