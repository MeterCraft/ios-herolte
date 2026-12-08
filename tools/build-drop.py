#!/usr/bin/env python3
"""Build the 128 MiB HEROLTE drop-zone package without adb.

Used by tools/build-twrp-zip.py, but also useful on its own:

    python3 tools/build-drop.py --out ../work/drop.bin \\
        --mesa ../work/artifacts/mesa --drop ../work/drop \\
        --installer ../work/artifacts/installer --app ../work/apps/iSH.ipa

The package is byte-for-byte the format tools/herolte-drop.py writes with
`pack()`; the kernel (xnu/patches/0240...) consumes it on the next boot.
"""

from __future__ import annotations

import argparse
import os
import sys

from herolte_drop_lib import DROP_BLOCKS, BLOCK, pack

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
WORK = os.path.dirname(REPO)
WORKDIR = os.path.join(WORK, "work")


def add(items, dest, path, required=False):
    if os.path.isfile(path):
        items.append((dest, path))
        return True
    if required:
        sys.exit(f"missing required file: {path}")
    return False


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", default=os.path.join(WORKDIR, "drop.bin"))
    ap.add_argument("--mesa", default=os.path.join(WORKDIR, "artifacts/mesa"))
    ap.add_argument("--drop", default=os.path.join(WORKDIR, "drop"))
    ap.add_argument("--media", default=os.path.join(REPO, "media"))
    ap.add_argument("--installer", default=os.path.join(WORKDIR, "artifacts/installer"))
    ap.add_argument("--app", action="append", default=[], help=".ipa/.app to install (repeatable)")
    ap.add_argument("--no-installer", action="store_true", help="do not add the on-device IPA installer")
    ap.add_argument("--require-installer", action="store_true", help="fail if the installer binaries are missing")
    args = ap.parse_args(argv)

    items = []

    # The boot-time autorun.  With the installer, a tiny wrapper starts the
    # localhost installer and then execs hero-run, so both are available and
    # the boot tweaks still happen even if the installer cannot start.
    installer = os.path.join(args.installer, "hero-installer")
    wrapper = os.path.join(args.installer, "hero-autorun")
    have_installer = os.path.isfile(installer) and os.path.isfile(wrapper)
    if have_installer and not args.no_installer:
        add(items, "autorun", wrapper, required=True)
        add(items, "hero-installer", installer, required=True)
        add(items, "hero-run", os.path.join(args.mesa, "hero-run"), required=True)
    else:
        if args.require_installer:
            sys.exit(f"installer binaries not found under {args.installer} (hero-installer, hero-autorun)")
        add(items, "autorun", os.path.join(args.mesa, "hero-run"), required=True)
        print("note: installer binaries not found; autorun is hero-run directly")

    add(items, "test", os.path.join(args.mesa, "eagl_ca_test"), required=True)
    add(items, "lib/libdrm.2.dylib", os.path.join(args.mesa, "lib/libdrm.2.dylib"), required=True)
    add(items, "lib/libOSMesa.8.dylib", os.path.join(args.mesa, "lib/libOSMesa.8.dylib"), required=True)
    add(items, "lib/libheroeagl.dylib", os.path.join(args.mesa, "lib/libhakiosgl.dylib"), required=True)
    add(items, "lib/libherosb.dylib", os.path.join(args.mesa, "lib/libherosb.dylib"), required=True)
    add(items, "lib/libheroapp.dylib", os.path.join(args.mesa, "lib/libheroapp.dylib"), required=True)
    add(items, "audio/HakiosAudio", os.path.join(args.mesa, "audio/HakiosAudio"), required=True)
    add(items, "audio/Info.plist", os.path.join(args.mesa, "audio/Info.plist"), required=True)

    # Optional runtime configuration (kept outside git: Wi-Fi secrets, Apple
    # derived wallpaper/ADT payloads).
    for name in ("gl.env", "test.env", "disabled.list", "gestures.off", "wallpaper.png"):
        add(items, name, os.path.join(args.drop, name))
    for name in ("fw.bin", "nvram.txt", "network.txt"):
        add(items, "wifi/" + name, os.path.join(args.drop, "wifi", name))

    # The same media pack the LAN server uses, so iSH/Files can see it too.
    media_count = 0
    for root, _, names in os.walk(args.media):
        for name in sorted(names):
            full = os.path.join(root, name)
            rel = os.path.relpath(full, REPO).replace(os.sep, "/")
            if rel.endswith(".pyc"):
                continue
            add(items, rel, full)
            media_count += 1

    for app in args.app:
        items.append(("app", os.path.abspath(app)))

    # The kernel writes the package into the root volume in the background,
    # after launchd has already started (0241 starts a thread that waits for
    # the read-write remount).  launchd's com.herolte.autorun job can run
    # while that write is still in progress, so anything autorun execs must
    # already be on disk: write autorun last, after hero-run and the libs.
    autorun = [it for it in items if it[0] == "autorun"]
    items = [it for it in items if it[0] != "autorun"] + autorun

    if not items:
        ap.error("nothing to pack")
    blob, entries, ident = pack(items)
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with open(args.out, "wb") as f:
        f.write(blob)
    if len(blob) > DROP_BLOCKS * BLOCK:
        sys.exit(f"{args.out}: package is too large ({len(blob)} bytes)")
    print(f"drop package {ident}: {len(blob)} bytes, {len(entries)} entries -> {args.out}")
    print(f"  installer: {'yes' if have_installer and not args.no_installer else 'no'}; "
          f"media files: {media_count}; apps: {len(args.app)}; "
          f"free in drop zone: {(DROP_BLOCKS * BLOCK - len(blob)) >> 10} KiB")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
