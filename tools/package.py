#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Finish the converted app and make the LiveContainer IPA.

macos-on-ios leaves an iOS app whose executable is the retagged macOS runner,
linked to @rpath/libSDL3.0.dylib and to its libSystem shim. This adds the iOS
SDL3 (same release, same ABI) and the port library, writes the iOS
Info.plist, icons and licence notices, signs everything ad hoc (LiveContainer
signs again) and zips Payload/DOAXBV.app. Then it checks the result.
"""
import argparse
import hashlib
import json
import plistlib
import shutil
import struct
import subprocess
import tempfile
import zipfile
from pathlib import Path

ICON_SIZES = [("AppIcon60x60@2x", 120), ("AppIcon60x60@3x", 180),
              ("AppIcon76x76@2x", 152), ("AppIcon83.5x83.5@2x", 167)]
LANDSCAPE = ["UIInterfaceOrientationLandscapeLeft", "UIInterfaceOrientationLandscapeRight"]


def run(*args):
    return subprocess.check_output([str(a) for a in args], text=True, stderr=subprocess.STDOUT)


def is_macho(path):
    with open(path, "rb") as f:
        return f.read(4) in (b"\xcf\xfa\xed\xfe", b"\xca\xfe\xba\xbe")


def zero_fill_sections(data):
    """Zero-fill section headers with their file offsets (thin 64-bit Mach-O).

    The macOS linker can leave a file offset in a zero-fill section header; the
    iOS loader expects 0 there. Same check as the Sega Rally macos-on-ios port.
    """
    if data[:4] != b"\xcf\xfa\xed\xfe":
        raise ValueError("expected a thin 64-bit Mach-O")
    ncmds, sizeofcmds = struct.unpack_from("<II", data, 16)
    pos, end, found = 32, 32 + sizeofcmds, []
    for _ in range(ncmds):
        cmd, size = struct.unpack_from("<II", data, pos)
        if size < 8 or pos + size > end:
            raise ValueError("bad load command")
        if cmd == 0x19:  # LC_SEGMENT_64
            for i in range(struct.unpack_from("<I", data, pos + 64)[0]):
                sec = pos + 72 + i * 80
                if struct.unpack_from("<I", data, sec + 64)[0] & 0xff in (0x1, 0xc, 0x12):
                    name = data[sec + 16:sec + 32].split(b"\0")[0].decode() + "/" + data[sec:sec + 16].split(b"\0")[0].decode()
                    found.append((name, sec + 48, struct.unpack_from("<I", data, sec + 48)[0]))
        pos += size
    return found


def normalize_zero_fill(path):
    data = bytearray(path.read_bytes())
    fixed = []
    for name, field, offset in zero_fill_sections(data):
        if offset:
            struct.pack_into("<I", data, field, 0)
            fixed.append(name)
    if fixed:
        path.write_bytes(data)
    return fixed


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--app", type=Path, required=True)
    ap.add_argument("--sdl", type=Path, required=True)
    ap.add_argument("--port", type=Path, required=True)
    ap.add_argument("--icon", type=Path, required=True)
    ap.add_argument("--version", required=True)
    ap.add_argument("--ios-min", required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--report", type=Path, required=True)
    ap.add_argument("--notice", action="append", default=[], help="TITLE=path")
    ap.add_argument("--check", action="store_true", help="the check build (stub runner, no game code)")
    a = ap.parse_args()
    app = a.app.resolve()
    frameworks = app / "Frameworks"

    # 1. The iOS libraries.
    shutil.copyfile(a.sdl.resolve(), frameworks / "libSDL3.0.dylib")
    shutil.copyfile(a.port, frameworks / "libDOAXBVPort.dylib")
    (app / "embedded.mobileprovision").unlink(missing_ok=True)

    # 2. Info.plist: macos-on-ios wrote the Mac keys plus its iOS template; the
    # app delegate and scene delegate are SDL's (no AppKit shim in this app).
    path = app / "Info.plist"
    info = plistlib.loads(path.read_bytes())
    exe = info["CFBundleExecutable"]
    for key in ("LSMinimumSystemVersion", "NSHighResolutionCapable", "SHIMTrace", "SHIMControllerReplay",
                "LSApplicationCategoryType"):
        info.pop(key, None)
    build = a.version.replace("-dirty", "")
    info.update(
        CFBundleName="Dead or Alive Xtreme", CFBundleDisplayName="Dead or Alive Xtreme",
        CFBundleShortVersionString="1.0", CFBundleVersion="1",
        DOAXBVPortVersion=a.version, DOAXBVCheckBuild=a.check,
        MinimumOSVersion=a.ios_min,
        UIRequiredDeviceCapabilities=["arm64", "metal"],
        UISupportedInterfaceOrientations=LANDSCAPE,
        **{"UISupportedInterfaceOrientations~ipad": LANDSCAPE},
        UIRequiresFullScreen=True, UIStatusBarHidden=True, UIViewControllerBasedStatusBarAppearance=False,
        UILaunchScreen={},
        UIFileSharingEnabled=True, LSSupportsOpeningDocumentsInPlace=True,
        UIApplicationSupportsIndirectInputEvents=True,
        GCSupportsGameMode=True, GCSupportsControllerUserInteraction=True,
        GCSupportedGameControllers=[{"ProfileName": "ExtendedGamepad"}],
        NSLocalNetworkUsageDescription="Online Exhibition finds other players on your network.",
        MetalHudEnabled=False, SHIMStats=False, SHIMBlockNetwork=False,
        UIApplicationSceneManifest={
            "UIApplicationSupportsMultipleScenes": False,
            "UISceneConfigurations": {"UIWindowSceneSessionRoleApplication": [
                {"UISceneConfigurationName": "Default", "UISceneDelegateClassName": "SDLUIKitSceneDelegate"}]}},
    )
    print(f"Info.plist: {exe}, port {build}, SDL scene delegate")

    # 3. Icons.
    for name, pixels in ICON_SIZES:
        run("sips", "-s", "format", "png", "-z", pixels, pixels, a.icon, "--out", app / f"{name}.png")
    info["CFBundleIcons"] = {"CFBundlePrimaryIcon": {"CFBundleIconFiles": ["AppIcon60x60"], "UIPrerenderedIcon": True}}
    info["CFBundleIcons~ipad"] = {"CFBundlePrimaryIcon": {
        "CFBundleIconFiles": ["AppIcon60x60", "AppIcon76x76", "AppIcon83.5x83.5"], "UIPrerenderedIcon": True}}
    path.write_bytes(plistlib.dumps(info))

    # 4. Licence notices.
    notices = app / "Licenses"
    notices.mkdir(exist_ok=True)
    for entry in a.notice:
        title, source = entry.split("=", 1)
        safe = "".join(c if c.isalnum() or c in "-_." else "_" for c in title.split(" (")[0])
        shutil.copyfile(source, notices / f"{safe}.txt")

    # 5. Mach-O checks, then the ad-hoc signature.
    report = {"version": a.version, "check_build": a.check, "device_launch_verified": False, "macho": []}
    machos = sorted(p for p in app.rglob("*") if p.is_file() and not p.is_symlink() and is_macho(p))
    main_exe = app / exe
    assert main_exe in machos, "the executable is missing"
    for m in machos:
        before = m.stat().st_size
        fixed = normalize_zero_fill(m)
        # Debug info only: the symbol table stays, for readable crash logs.
        run("xcrun", "strip", "-S", m)
        fixed += normalize_zero_fill(m)
        assert run("lipo", "-archs", m).split() == ["arm64"], m
        build_version = run("vtool", "-show-build", m)
        assert "platform IOS" in build_version, (m, build_version)
        deps = run("otool", "-L", m)
        assert "/AppKit.framework/" not in deps and "/Cocoa.framework/" not in deps, (m, deps)
        report["macho"].append({"path": str(m.relative_to(app)), "bytes_before": before,
                                "bytes": m.stat().st_size, "zero_fill_fixes": fixed, "dependencies": deps})
    main_deps = run("otool", "-L", main_exe)
    for need in ("@rpath/libSDL3.0.dylib", "libShim_libSystem.dylib"):
        assert need in main_deps, f"{exe} does not link {need}"
    rpaths = run("otool", "-l", main_exe)
    assert "@executable_path/Frameworks" in rpaths, "the executable cannot find Frameworks/"
    for lib in ("libSDL3.0.dylib", "libDOAXBVPort.dylib", "libShim_libSystem.dylib"):
        assert (frameworks / lib).is_file(), lib
    for m in machos:
        if m != main_exe:
            run("codesign", "--force", "--sign", "-", m)
    run("codesign", "--force", "--sign", "-", app)
    run("codesign", "--verify", "--deep", "--strict", app)

    # 6. The IPA.
    out = a.out.resolve()
    out.unlink(missing_ok=True)
    with tempfile.TemporaryDirectory(prefix="doaxbv-ipa-") as tmp:
        payload = Path(tmp) / "Payload"
        payload.mkdir()
        shutil.copytree(app, payload / app.name, symlinks=True)
        subprocess.run(["zip", "-q", "-9", "-r", "-y", "-X", str(out), "Payload"], cwd=tmp, check=True)
    with zipfile.ZipFile(out) as z:
        assert z.testzip() is None
        names = z.namelist()
        assert f"Payload/{app.name}/Info.plist" in names
        assert not any(n.endswith(("embedded.mobileprovision", ".iso", ".xiso", ".xbe")) for n in names), "game data or profile in the IPA"
    with tempfile.TemporaryDirectory(prefix="doaxbv-ipa-verify-") as tmp:
        run("ditto", "-x", "-k", out, tmp)
        run("codesign", "--verify", "--deep", "--strict", Path(tmp) / "Payload" / app.name)
    report["ipa"] = out.name
    report["ipa_bytes"] = out.stat().st_size
    report["ipa_sha256"] = hashlib.sha256(out.read_bytes()).hexdigest()
    a.report.write_text(json.dumps(report, indent=2) + "\n")
    print(f"{out.name}: {report['ipa_bytes'] / 1e6:.1f} MB, sha256 {report['ipa_sha256']}")
    for item in report["macho"]:
        print(f"  {item['path']}: {item['bytes'] / 1e6:.1f} MB{'  zero-fill fixed: ' + ', '.join(item['zero_fill_fixes']) if item['zero_fill_fixes'] else ''}")


if __name__ == "__main__":
    main()
