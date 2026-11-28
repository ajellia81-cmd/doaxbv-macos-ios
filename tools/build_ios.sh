#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# build_ios.sh - DOAXBV for iPhone / iPad through macos-on-ios, as an unsigned
# IPA for LiveContainer. Runs on a Mac with Apple silicon or on GitHub's
# macos-15 runners (.github/workflows/ios.yml):
#
#   tools/build_ios.sh path/to/default.xbe     the game:  out/DOAXBV-LiveContainer.ipa
#   DOAXBV_IOS_CHECK=1 tools/build_ios.sh      no game:   out/DOAXBV-check.ipa
#
# Steps
#   1. sources at the commits in tools/pins.env
#   2. SDL3 twice from one source: for macOS (the runner links it) and for iOS
#      (it replaces the macOS one in the app; tools/patch_sdl_ios.py: native
#      pixels and a rumble without the first-vibration stutter)
#   3. the port library (port/ios) with the iOS SDK, extract-xiso linked in;
#      tools/test_host.sh runs its first-start code on the Mac
#   4. upstream's own macOS build (build_game.sh --imported) of the arm64
#      runner from default.xbe; port/cmake adds only port/mac_entry.cpp, and
#      tools/patch_upstream_ios.py makes the widescreen picture the screen's
#      aspect (two runtime sources; no generated code changes).
#      Check mode builds port/check/stub_runner.cpp instead - no game code.
#   5. a macOS .app around the runner
#   6. macos-on-ios convert_app.py: iOS Mach-O tags, libSystem shim, bundle
#   7. tools/package.py: the iOS SDL3 and the port library in, Info.plist,
#      icons, ad-hoc signature, IPA, checks
#
# The game IPA holds code generated from your disc. Never publish it.
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT=$(pwd)
# shellcheck source=tools/pins.env
source tools/pins.env

XBE=${1:-${DOAXBV_XBE:-$ROOT/default.xbe}}
CHECK=${DOAXBV_IOS_CHECK:-}
BUNDLE_ID=${DOAXBV_BUNDLE_ID:-io.github.doaxbv.ios}
VERSION=${DOAXBV_PORT_VERSION:-$(git -C "$ROOT" describe --always --dirty 2>/dev/null || echo dev)}
ICON=${DOAXBV_ICON:-}
B=$ROOT/build
DEPS=$B/deps
SRC=$B/src
OUT=$ROOT/out
JOBS=$(sysctl -n hw.ncpu 2>/dev/null || echo 4)

fail() { echo "::error::$*"; echo "Build failed: $*" >&2; exit 1; }
step() { echo; echo "==== [$1/7] $2"; }

# Shallow fetch of exactly one commit.
fetch_commit() {
    local url=$1 commit=$2 dir=$3
    if [ "$(git -C "$dir" rev-parse HEAD 2>/dev/null || true)" = "$commit" ]; then return; fi
    rm -rf "${dir:?}"
    mkdir -p "$dir"
    git -C "$dir" init -q
    git -C "$dir" remote add origin "$url"
    git -C "$dir" -c protocol.version=2 fetch -q --depth 1 origin "$commit"
    git -C "$dir" checkout -q --detach FETCH_HEAD
    [ "$(git -C "$dir" rev-parse HEAD)" = "$commit" ] || fail "$url is not at $commit"
}

# ---- tools
[ "$(uname -s)" = Darwin ] || fail "this build needs macOS with Xcode"
[ "$(uname -m)" = arm64 ] || echo "note: not an arm64 Mac; everything is cross-built for arm64"
xcrun --sdk iphoneos --show-sdk-path >/dev/null 2>&1 || fail "the iOS SDK was not found: install Xcode and run it once"
for tool in git cmake ninja python3 zip; do command -v "$tool" >/dev/null || fail "$tool not found (brew install cmake ninja python)"; done
python3 -c 'import sys; sys.exit(sys.version_info < (3, 12))' || fail "Python 3.12 or newer is needed (upstream's build_game.py)"
SDK_IOS=$(xcrun --sdk iphoneos --show-sdk-path)
SDK_MAC=$(xcrun --sdk macosx --show-sdk-path)
echo "Xcode: $(xcodebuild -version | head -1); iOS SDK $(xcrun --sdk iphoneos --show-sdk-version)"
echo "Port version: $VERSION; bundle id: $BUNDLE_ID; mode: $([ -n "$CHECK" ] && echo check || echo game)"
if [ -z "$CHECK" ]; then
    [ -f "$XBE" ] || fail "default.xbe not found (argument, DOAXBV_XBE or ./default.xbe)"
    sha=$(shasum -a 256 "$XBE" | cut -d' ' -f1)
    [ "$sha" = "$XBE_SHA256" ] || fail "$XBE is not the supported USA default.xbe (SHA-256 $sha)"
fi
mkdir -p "$B" "$DEPS" "$SRC" "$OUT"

# ---- 1. sources
step 1 "Sources"
fetch_commit "$CONVERTER_URL" "$CONVERTER_COMMIT" "$SRC/converter"
fetch_commit "$XISO_URL" "$XISO_COMMIT" "$SRC/xiso"
if [ "$(git -C "$SRC/sdl" rev-parse HEAD 2>/dev/null || true)" != "$SDL_COMMIT" ]; then
    rm -rf "$SRC/sdl"
    git clone -q --depth 1 --branch "$SDL_TAG" "$SDL_URL" "$SRC/sdl"
    [ "$(git -C "$SRC/sdl" rev-parse HEAD)" = "$SDL_COMMIT" ] || fail "SDL $SDL_TAG is not $SDL_COMMIT"
fi
if [ -z "$CHECK" ]; then
    fetch_commit "$UPSTREAM_URL" "$UPSTREAM_COMMIT" "$SRC/upstream"
    # Only what the game build uses: the lifter (required) and SMAA (optional
    # shader). third_party/recomp-net is not public and, like rbengine, only
    # upstream's docs and netplay tests use it.
    git -C "$SRC/upstream" submodule update --init --recursive -q -- tools/xboxrecomp third_party/smaa
    git -C "$SRC/upstream" submodule status -- tools/xboxrecomp third_party/smaa
    # The screen's aspect (Hor+): two small runtime changes, see the script.
    python3 tools/patch_upstream_ios.py "$SRC/upstream"
fi

# ---- 2. SDL3 for macOS and for iOS
step 2 "SDL3 $SDL_TAG for macOS and iOS"
SDL_STAMP="$SDL_COMMIT-$(shasum -a 256 tools/patch_sdl_ios.py tools/sdl/* tools/pins.env | shasum -a 256 | cut -c1-16)"
build_sdl() {
    local name=$1 source=$2; shift 2
    local prefix=$DEPS/sdl3-$name
    if [ -f "$prefix/.stamp-$SDL_STAMP" ]; then echo "SDL3 $name: cached"; return; fi
    rm -rf "${prefix:?}" "$B/sdl3-$name"
    cmake -S "$source" -B "$B/sdl3-$name" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
        -DSDL_INSTALL_DOCS=OFF -DCMAKE_INSTALL_PREFIX="$prefix" "$@" >"$B/sdl3-$name.configure.log" \
        || { tail -40 "$B/sdl3-$name.configure.log"; fail "SDL3 $name configure"; }
    cmake --build "$B/sdl3-$name" --parallel "$JOBS" >"$B/sdl3-$name.build.log" \
        || { tail -40 "$B/sdl3-$name.build.log"; fail "SDL3 $name build"; }
    cmake --install "$B/sdl3-$name" >/dev/null
    touch "$prefix/.stamp-$SDL_STAMP"
}
build_sdl macos "$SRC/sdl" -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET="$MAC_MIN"
if [ ! -f "$DEPS/sdl3-ios/.stamp-$SDL_STAMP" ]; then
    rm -rf "$SRC/sdl-ios"
    rsync -a --exclude .git "$SRC/sdl/" "$SRC/sdl-ios/"
    python3 tools/patch_sdl_ios.py "$SRC/sdl-ios"
fi
build_sdl ios "$SRC/sdl-ios" -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos \
    -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET="$IOS_MIN"
SDL_MAC_LIB=$DEPS/sdl3-macos/lib/libSDL3.0.dylib
SDL_IOS_LIB=$DEPS/sdl3-ios/lib/libSDL3.0.dylib
for lib in "$SDL_MAC_LIB" "$SDL_IOS_LIB"; do
    [ -f "$lib" ] || fail "$lib missing"
    [ "$(otool -D "$lib" | tail -1)" = "@rpath/libSDL3.0.dylib" ] || fail "$lib install name is not @rpath/libSDL3.0.dylib"
done
vtool -show-build "$SDL_IOS_LIB" | grep -q 'platform IOS$' || fail "$SDL_IOS_LIB is not an iOS library"

# ---- 3. the port library
step 3 "Port library (iOS)"
P=$B/port
rm -rf "$P"
mkdir -p "$P"
CC_IOS=(xcrun --sdk iphoneos clang -target "arm64-apple-ios$IOS_MIN" -isysroot "$SDK_IOS")
# extract-xiso warns a lot about its own style; it is built as its upstream builds it.
"${CC_IOS[@]}" -c -O2 -w -D__DARWIN__ -DXISO_SOURCE="\"$SRC/xiso/extract-xiso.c\"" -Iport/ios \
    port/ios/xiso_wrapper.c -o "$P/xiso_wrapper.o"
PORT_FLAGS=(-O2 -Wall -Werror=implicit-function-declaration -I"$DEPS/sdl3-ios/include" -Iport/ios
            -DDOAXBV_PORT_VERSION="\"$VERSION\"" -DDOAXBV_XBE_SHA256="\"$XBE_SHA256\"")
for f in port/ios/*.c; do
    [ "$(basename "$f")" = xiso_wrapper.c ] && continue
    "${CC_IOS[@]}" -c -std=gnu11 "${PORT_FLAGS[@]}" "$f" -o "$P/$(basename "$f" .c).o"
done
for f in port/ios/*.m; do
    "${CC_IOS[@]}" -c -fobjc-arc "${PORT_FLAGS[@]}" "$f" -o "$P/$(basename "$f" .m).o"
done
"${CC_IOS[@]}" -dynamiclib "$P"/*.o -L"$DEPS/sdl3-ios/lib" -lSDL3 -framework Foundation -framework UIKit \
    -framework GameController -framework CoreGraphics -install_name @rpath/libDOAXBVPort.dylib \
    -Wl,-rpath,@loader_path -o "$P/libDOAXBVPort.dylib"
nm -gUj "$P/libDOAXBVPort.dylib" | grep -qx _doaxbv_port_main || fail "the port library does not export doaxbv_port_main"
echo "built $P/libDOAXBVPort.dylib"
# The same first-start code on the Mac with SDL's dummy driver.
CC=clang tools/test_host.sh "$DEPS/sdl3-macos" "$SRC/xiso"

# ---- 4. the runner (macOS arm64)
MAC_APP=$B/mac/DOAXBV.app
if [ -n "$CHECK" ]; then
    step 4 "Stub runner (check build: no game code)"
    mkdir -p "$B/check"
    xcrun --sdk macosx clang++ -std=c++17 -O2 -Wall -arch arm64 -mmacosx-version-min="$MAC_MIN" -isysroot "$SDK_MAC" \
        -I"$DEPS/sdl3-macos/include" port/mac_entry.cpp port/check/stub_runner.cpp \
        -L"$DEPS/sdl3-macos/lib" -lSDL3 -Wl,-rpath,@executable_path/../Frameworks -o "$B/check/runner"
    RUNNER=$B/check/runner
else
    step 4 "Upstream runner for macOS arm64 (build_game.sh --imported)"
    U=$SRC/upstream
    IMPORT=$U/private/ios-import
    rm -rf "${IMPORT:?}" "$U"/private/setup-* "$U/private/active-build.json"
    mkdir -p "$IMPORT/disc"
    cp "$XBE" "$IMPORT/disc/default.xbe"
    # The import receipt build_game.py --imported reads; only default.xbe is
    # needed to generate and compile the program.
    python3 - "$IMPORT" <<'PY'
import json, pathlib, sys
root = pathlib.Path(sys.argv[1])
xbe = root / "disc/default.xbe"
(root / "receipt.json").write_text(json.dumps({
    "status": "extracted", "iso_sha256": "not-used: iOS port build from default.xbe only",
    "files": {"default.xbe": xbe.stat().st_size}}, indent=2) + "\n")
PY
    export DOAXBV_SDL3_MAC_PREFIX=$DEPS/sdl3-macos DOAXBV_PORT_ROOT=$ROOT DOAXBV_MAC_MIN=$MAC_MIN
    export CMAKE_TOOLCHAIN_FILE=$ROOT/port/cmake/mac_runner_toolchain.cmake
    # The full output can show generated game code (compiler messages), so it
    # stays in build/ (the workflow keeps it only in the private repository).
    echo "Generating and compiling the game (this takes a while)..."
    if ! (cd "$U" && ./build_game.sh --imported private/ios-import) >"$B/build_game.log" 2>&1; then
        grep -E '^(Generated|Build failed|Setup|Installing|Built|Build receipt|Cannot|Install|tools/xboxrecomp)' "$B/build_game.log" || true
        fail "upstream build_game.sh failed; see build/build_game.log and the logs in $U/private/setup-*"
    fi
    grep -E '^(Generated|Built|Setup complete|Build receipt|iOS port)|generation|byte-for-byte' "$B/build_game.log" || true
    grep -q 'iOS port: runner.cpp main' "$U"/private/setup-*/configure.log \
        || fail "the configure did not load port/cmake/mac_runner_hook.cmake"
    RUNNER=$(python3 - "$U" <<'PY'
import json, pathlib, sys
root = pathlib.Path(sys.argv[1])
receipt = json.loads((root / json.loads((root / "private/active-build.json").read_text())["receipt"]).read_text())
assert receipt["status"] == "built-unverified", receipt["status"]
print(root / receipt["runner"])
PY
)
fi
[ -f "$RUNNER" ] || fail "no runner was built"
lipo -archs "$RUNNER" | grep -qw arm64 || fail "the runner has no arm64 code"

# ---- 5. the macOS app
step 5 "macOS app"
rm -rf "$B/mac"
mkdir -p "$MAC_APP/Contents/MacOS"
cp "$RUNNER" "$MAC_APP/Contents/MacOS/DOAXBV"
EXE=$MAC_APP/Contents/MacOS/DOAXBV
# Build-machine rpaths point nowhere on a phone.
otool -l "$EXE" | awk '/cmd LC_RPATH/{r=1} r && $1=="path"{print $2; r=0}' | while read -r rp; do
    case "$rp" in /*) install_name_tool -delete_rpath "$rp" "$EXE";; esac
done
python3 - "$MAC_APP/Contents/Info.plist" "$BUNDLE_ID" "$VERSION" <<'PY'
import plistlib, sys
plistlib.dump({"CFBundleExecutable": "DOAXBV", "CFBundleIdentifier": sys.argv[2], "CFBundleName": "DOAXBV",
               "CFBundleDisplayName": "DOAXBV", "CFBundlePackageType": "APPL", "CFBundleShortVersionString": "1.0",
               "CFBundleVersion": "1", "LSApplicationCategoryType": "public.app-category.sports-games",
               "LSMinimumSystemVersion": "14.0", "NSHighResolutionCapable": True,
               "DOAXBVPortVersion": sys.argv[3]}, open(sys.argv[1], "wb"))
PY
echo "runner libraries:"
otool -L "$EXE" | tail -n +2
# What the port expects the runner to link: libSystem, libc++ and SDL3 only (no
# AppKit, whose macos-on-ios shim would replace SDL's UIKit app delegate).
otool -L "$EXE" | tail -n +2 | awk '{print $1}' | while read -r dep; do
    case "$dep" in
        /usr/lib/libSystem.B.dylib|/usr/lib/libc++.1.dylib|@rpath/libSDL3.0.dylib) ;;
        /System/Library/Frameworks/AppKit.framework/*|/System/Library/Frameworks/Cocoa.framework/*)
            fail "the runner links $dep";;
        *) echo "note: the runner also links $dep (macos-on-ios maps or shims it)";;
    esac
done
# Every SDL function the runner calls must exist in the iOS SDL3.
nm -u "$EXE" | grep -E '^_SDL_' | sort -u >"$B/runner-sdl-imports.txt"
nm -gUj "$SDL_IOS_LIB" | sort -u >"$B/sdl-ios-exports.txt"
missing=$(comm -23 "$B/runner-sdl-imports.txt" "$B/sdl-ios-exports.txt")
[ -z "$missing" ] || fail "the iOS SDL3 lacks: $missing"
echo "SDL3 ABI: $(wc -l <"$B/runner-sdl-imports.txt" | tr -d ' ') functions, all in the iOS SDL3"

# ---- 6. macos-on-ios
step 6 "macos-on-ios convert_app.py ($CONVERTER_COMMIT)"
rm -rf "$B/ios"
mkdir -p "$B/ios"
python3 "$SRC/converter/tools/convert_app.py" "$MAC_APP" "$B/ios/DOAXBV.app" "$BUNDLE_ID" \
    --profile /dev/null --identity - --team UNSIGNED --no-metal-hud --no-controller-replay 2>&1 | tee "$B/conversion.log"

# ---- 7. package
step 7 "IPA"
if [ -z "$ICON" ] || [ ! -f "$ICON" ]; then
    ICON=$B/icon.png
    python3 tools/make_icon.py "$ICON"
fi
NAME=DOAXBV-LiveContainer
EXTRA=()
if [ -n "$CHECK" ]; then
    NAME=DOAXBV-check
    EXTRA+=(--check)
else
    EXTRA+=(--notice "DOAXBV native port (GPL-3.0-or-later)=$SRC/upstream/NOTICE")
fi
python3 tools/package.py --app "$B/ios/DOAXBV.app" --sdl "$SDL_IOS_LIB" --port "$P/libDOAXBVPort.dylib" \
    --icon "$ICON" --version "$VERSION" --ios-min "$IOS_MIN" --out "$OUT/$NAME.ipa" --report "$OUT/$NAME.json" \
    --notice "SDL3 (zlib)=$SRC/sdl/LICENSE.txt" \
    --notice "extract-xiso (BSD-style)=$SRC/xiso/LICENSE.TXT" \
    --notice "macos-on-ios (MIT)=$SRC/converter/LICENSE" \
    --notice "DOAXBV iOS port (GPL-3.0-or-later)=$ROOT/LICENSE" \
    "${EXTRA[@]}"
echo
echo "Done: $OUT/$NAME.ipa"
[ -n "$CHECK" ] || echo "This IPA contains code generated from your disc. Keep it private."
