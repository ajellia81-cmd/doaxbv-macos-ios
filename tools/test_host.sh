#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Host test of the port's first-start code (port/ios/disc_setup.c, settings.c,
# xiso_wrapper.c) with SDL's dummy video driver: a made-up "disc" with its
# own default.xbe stands in for the game, so no game file is involved.
#
#   tools/test_host.sh SDL3_PREFIX XISO_SOURCE_DIR
#
# build_ios.sh runs it in check mode with the macOS SDL3. It also runs on Linux.
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT=$(pwd)
SDL=$1
XISO=$2
T=$(mktemp -d "${TMPDIR:-/tmp}/doaxbv-host-test.XXXXXX")
trap 'rm -rf "$T"' EXIT
CC=${CC:-cc}
OS_DEFINE=-D__LINUX__
[ "$(uname -s)" = Darwin ] && OS_DEFINE=-D__DARWIN__
pass=0
check() { if "$@"; then pass=$((pass + 1)); else echo "FAIL: $*"; echo "--- last output:"; tail -30 "$T/out.log" 2>/dev/null; exit 1; fi; }

# A host extract-xiso to make the test images.
$CC -O1 -w "$OS_DEFINE" -o "$T/exiso" "$XISO/extract-xiso.c"
mkdir -p "$T/src/sub" "$T/src/\$SystemUpdate" "$T/bad"
head -c 300000 /dev/urandom >"$T/src/default.xbe"
echo hi >"$T/src/sub/a.txt"
echo update >"$T/src/\$SystemUpdate/u.bin"
head -c 7000 /dev/urandom >"$T/bad/default.xbe"
"$T/exiso" -c "$T/src" "$T/good.iso" >/dev/null
"$T/exiso" -c "$T/bad" "$T/bad.xiso" >/dev/null
GOOD=$(shasum -a 256 "$T/src/default.xbe" 2>/dev/null || sha256sum "$T/src/default.xbe")
GOOD=${GOOD%% *}

cat >"$T/main.c" <<'EOF'
#include "port.h"
#include <stdio.h>
#include <stdlib.h>
int main(int argc, char **argv)
{
    (void)argc;
    PortSettings s;
    char xbe[1024];
    port_settings_load(argv[1], 1320, 2868, &s);
    printf("env RECOMP_D3D_SCALE=%s RECOMP_D3D_MSAA=%s RECOMP_AUDIO_GAIN=%s touch=%d aspect=%s wide=%s\n",
           getenv("RECOMP_D3D_SCALE"), getenv("RECOMP_D3D_MSAA"), getenv("RECOMP_AUDIO_GAIN"), (int)s.touch,
           getenv("RECOMP_D3D_ASPECT") ? getenv("RECOMP_D3D_ASPECT") : "-", getenv("RECOMP_D3D_WIDESCREEN"));
    const bool ok = port_disc_prepare(argv[1], argv[2], &s, xbe, sizeof xbe);
    printf("prepare=%d xbe=%s\n", ok, xbe);
    return ok ? 0 : 1;
}
EOF
$CC -O1 -w "$OS_DEFINE" -D_GNU_SOURCE -DXISO_SOURCE="\"$XISO/extract-xiso.c\"" -Iport/ios -c port/ios/xiso_wrapper.c -o "$T/xiso.o"
$CC -O1 -std=gnu11 -Wall -Werror -DDOAXBV_XBE_SHA256="\"$GOOD\"" -I"$SDL/include" -Iport/ios "$T/main.c" \
    port/ios/disc_setup.c port/ios/settings.c "$T/xiso.o" -L"$SDL/lib" -lSDL3 -Wl,-rpath,"$SDL/lib" -o "$T/test"
command -v timeout >/dev/null || timeout() { perl -e 'alarm shift; exec @ARGV or exit 127' "$@" || { s=$?; [ "$s" = 142 ] && return 124; return "$s"; }; }
run() { # seconds base documents
    SDL_VIDEO_DRIVER=dummy SDL_RENDER_DRIVER=software timeout "$1" "$T/test" "$2" "$3" >"$T/out.log" 2>&1
}
waits() { # the screen keeps waiting: timeout's exit status
    local status=0
    run 4 "$1" "$2" || status=$?
    [ "$status" = 124 ]
}

# 1. An image in Documents: extracted, verified, moved to disc/, image removed.
D=$T/one; mkdir -p "$D/DOAXBV"; cp "$T/good.iso" "$D/game.ISO"
check run 30 "$D/DOAXBV" "$D"
check grep -q "prepare=1 xbe=$D/DOAXBV/disc/default.xbe" "$T/out.log"
# An iPhone 18 Pro Max (1320 x 2868): the screen's 2.17:1 at its 1320 lines.
check grep -q "RECOMP_D3D_SCALE=2.7500 RECOMP_D3D_MSAA=1 RECOMP_AUDIO_GAIN=1.0000 touch=0 aspect=2.17273 wide=1" "$T/out.log"
check cmp -s "$T/src/default.xbe" "$D/DOAXBV/disc/default.xbe"
check test -f "$D/DOAXBV/disc/sub/a.txt"
check test ! -e "$D/DOAXBV/disc/\$SystemUpdate"
check test ! -e "$D/game.ISO"
check test ! -e "$D/DOAXBV/disc.partial"
check test -f "$D/DOAXBV/settings.ini"
# 2. Next start: straight through.
check run 10 "$D/DOAXBV" "$D"
check grep -q "prepare=1" "$T/out.log"
# 3. Settings are read.
printf 'aspect = 16:9\nresolution = 720\nmsaa = 4\nvolume = 50\ntouch_controls = off\nenv.RECOMP_TEST_EXTRA = 7\n' >"$D/DOAXBV/settings.ini"
check run 10 "$D/DOAXBV" "$D"
check grep -q "RECOMP_D3D_SCALE=1.5000 RECOMP_D3D_MSAA=4 RECOMP_AUDIO_GAIN=0.5000 touch=2 aspect=- wide=1" "$T/out.log"
printf 'aspect = 4:3\n' >"$D/DOAXBV/settings.ini"
check run 10 "$D/DOAXBV" "$D"
check grep -q "RECOMP_D3D_SCALE=2.7500 .* aspect=- wide=0" "$T/out.log"
# 3b. The first version's untouched defaults move to this version's; an edited value stays.
printf '# x\n# 3D 렌더 높이 (render height): 480 = 원본, 720, 960, 1080, 1440. 높을수록 무거워요.\nresolution = 960\nmsaa = 2\n# 16:9 화면 (0 = 원본 4:3)\nwidescreen = 1\n' >"$D/DOAXBV/settings.ini"
check run 10 "$D/DOAXBV" "$D"
check grep -q "RECOMP_D3D_SCALE=2.7500 RECOMP_D3D_MSAA=2 .* aspect=2.17273 wide=1" "$T/out.log"
check grep -q "^resolution = native" "$D/DOAXBV/settings.ini"
check grep -q "^aspect = screen" "$D/DOAXBV/settings.ini"
check grep -q "^msaa = 2" "$D/DOAXBV/settings.ini"
printf 'resolution = 1080\nwidescreen = 1\n' >"$D/DOAXBV/settings.ini"
check run 10 "$D/DOAXBV" "$D"
check grep -q "RECOMP_D3D_SCALE=2.2500 .* aspect=2.17273" "$T/out.log"
check grep -q "^resolution = 1080" "$D/DOAXBV/settings.ini"
# 4. A wrong disc and a wrong image: nothing changes, the screen waits.
D=$T/two; mkdir -p "$D/DOAXBV/disc"; cp "$T/bad/default.xbe" "$D/DOAXBV/disc/"; cp "$T/bad.xiso" "$D/DOAXBV/"
head -c 600000 /dev/urandom >"$D/broken.iso"
check waits "$D/DOAXBV" "$D"
check grep -q "bad.xiso is not the supported disc" "$T/out.log"
check grep -q "broken.iso could not be extracted" "$T/out.log"
[ "$(grep -c '\[ios-port\] extracting' "$T/out.log")" = 2 ] && pass=$((pass + 1)) \
    || { echo "FAIL: a failed image was tried again"; exit 1; }
check test -f "$D/DOAXBV/bad.xiso"
check test -f "$D/broken.iso"
check cmp -s "$T/bad/default.xbe" "$D/DOAXBV/disc/default.xbe"
# 5. Then the right image: the wrong disc/ is kept aside, not deleted.
cp "$T/good.iso" "$D/DOAXBV/right.iso"
check run 30 "$D/DOAXBV" "$D"
check grep -q "prepare=1" "$T/out.log"
check cmp -s "$T/src/default.xbe" "$D/DOAXBV/disc/default.xbe"
ls -d "$D"/DOAXBV/disc.replaced-* >/dev/null && pass=$((pass + 1)) || { echo "FAIL: the old disc/ was not kept"; exit 1; }
# 6. The status screen draws.
D=$T/three; mkdir -p "$D/DOAXBV"
export DOAXBV_SCREEN_DUMP="$T/screen.bmp"
check waits "$D/DOAXBV" "$D"
unset DOAXBV_SCREEN_DUMP
check test -s "$T/screen.bmp"
echo "host test: $pass checks passed"
