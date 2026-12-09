#!/usr/bin/env python3
"""Put files into the S7's iOS root from TWRP, through the kernel's drop zone.

The 128 MiB of USERDATA right below the persistent log (beyond the 20 GiB
HFSX volume) hold a package that the kernel writes into the root volume on
every boot, just before launchd (bsd/dev/herolte_drop.c). Destinations must
be under /private/var/herolte/; /private/var/herolte/autorun runs once per
boot as root (launchd job com.herolte.autorun, tools/herolte-tune-ios-root.sh).

  herolte-drop.py ADB autorun=build/herogpu-test [lib/libfoo.dylib=out/libfoo.dylib ...]
  herolte-drop.py ADB ... app=Foo.ipa app=Bar.app
  herolte-drop.py ADB --clear

DEST=SRC: DEST is relative to /private/var/herolte/ (directories are created);
files keep SRC's executable bit (mode 0755 or 0644). Run with the phone in
TWRP, /data unmounted.

app=FILE.ipa or app=DIR.app: an iOS app (arm64) goes to apps/NAME.app, and
hero-run moves it to /Applications and registers it with LaunchServices on
the next boot. Only apps that are not encrypted: open-source or your own
builds (an .ipa from Xcode, AltStore sources of open-source apps...). App
Store downloads are encrypted with FairPlay, which this port cannot run;
they are refused.

The package format lives in tools/herolte_drop_lib.py so the TWRP ZIP builder
(tools/build-twrp-zip.py) can produce the same blob without adb.
"""
import argparse
import hashlib
import os
import subprocess
import sys

from herolte_drop_lib import BLOCK, DROP_BLOCKS, pack

DEV = '/dev/block/platform/155a0000.ufs/by-name/USERDATA'
LOG_BLOCKS = 1 + (4 << 20) // BLOCK


def adb(tool, *args, data=None):
    return subprocess.run([tool, *args], check=True, capture_output=True, input=data).stdout


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('adb')
    ap.add_argument('items', nargs='*', help='DEST=SRC')
    ap.add_argument('--clear', action='store_true', help='erase the package header')
    ap.add_argument('--blob', help='write this prebuilt package (tools/build-drop.py) instead of DEST=SRC items')
    args = ap.parse_args()

    size = int(adb(args.adb, 'shell', f'blockdev --getsize64 {DEV}').strip())
    first = size // BLOCK - LOG_BLOCKS - DROP_BLOCKS
    if args.clear:
        adb(args.adb, 'shell', f'dd if=/dev/zero of={DEV} bs={BLOCK} seek={first} count=1; sync')
        print('drop zone cleared')
        return
    if args.blob:
        blob = open(args.blob, 'rb').read()
        if len(blob) % BLOCK:
            ap.error(f'{args.blob} is not a multiple of {BLOCK} bytes')
        if len(blob) > DROP_BLOCKS * BLOCK:
            ap.error(f'{args.blob} is larger than the {DROP_BLOCKS * BLOCK} byte drop zone')
        entries, ident = [], args.blob
    elif not args.items:
        ap.error('nothing to drop')
    else:
        blob, entries, ident = pack([i.split('=', 1) for i in args.items])
    local = 'herolte-drop.bin'
    open(local, 'wb').write(blob)
    adb(args.adb, 'push', local, '/tmp/drop.bin')
    adb(args.adb, 'shell', f'dd if=/tmp/drop.bin of={DEV} bs={BLOCK} seek={first}; sync')
    back = adb(args.adb, 'shell', f'dd if={DEV} bs={BLOCK} skip={first} count={len(blob) // BLOCK} '
                                  f'2>/dev/null | sha256sum').split()[0].decode()
    adb(args.adb, 'shell', 'rm /tmp/drop.bin')
    os.remove(local)
    ok = back == hashlib.sha256(blob).hexdigest()
    shown = [e for e in entries if '/apps/' not in e[0]]
    for path, mode, data in shown:
        print(f'  {"dir " if mode == 0 else oct(mode)} {path} {len(data)} bytes')
    if len(shown) != len(entries):
        print(f'  ... and {len(entries) - len(shown)} entries of apps/')
    print(f'package {ident}: {len(blob)} bytes at block {first} -> {"verified" if ok else "MISMATCH"}')
    sys.exit(0 if ok else 1)


if __name__ == '__main__':
    main()
