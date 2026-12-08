#!/usr/bin/env python3
"""Build the HEROLTE drop-zone package (shared by herolte-drop.py and the ZIP builder).

The on-disk format is the one xnu/patches/0240-herolte-drop-zone-herogpu-log.patch
reads: a 4096-byte header followed by (path length, mode, data length, path,
padding, data, padding) records.  Everything lives under /private/var/herolte/.
"""

from __future__ import annotations

import os
import struct
import sys
import time
import zipfile

LC_ENCRYPTION_INFO, LC_ENCRYPTION_INFO_64 = 0x21, 0x2c
CPU_TYPE_ARM64 = 0x0100000c

PREFIX = "/private/var/herolte/"
BLOCK = 4096
DROP_BLOCKS = 32768
# The drop zone is the 128 MiB below the 4 MiB console log, at the end of
# USERDATA.  The first block is computed from the partition size; keep this
# value in sync with tools/build-twrp-zip.py and twrp/update-binary.
DROP_FIRST_BLOCK = 6555647


def macho_slices(data: bytes):
    """(cputype, cpusubtype, offset) of each Mach-O in data, [] if it is not one."""
    if len(data) < 8:
        return []
    magic = struct.unpack_from(">I", data, 0)[0]
    if magic in (0xcafebabe, 0xcafebabf):          # fat, big-endian header
        n = struct.unpack_from(">I", data, 4)[0]
        wide = magic == 0xcafebabf
        out = []
        for i in range(min(n, 16)):
            if wide:
                ct, st, off = struct.unpack_from(">IIQ", data, 8 + i * 32)
            else:
                ct, st, off = struct.unpack_from(">III", data, 8 + i * 20)
            out.append((ct, st & 0xffffff, off))
        return out
    if struct.unpack_from("<I", data, 0)[0] in (0xfeedfacf, 0xfeedface):
        ct, st = struct.unpack_from("<II", data, 4)
        return [(ct, st & 0xffffff, 0)]
    return []


def macho_encrypted(data: bytes, off: int) -> bool:
    magic, _, _, _, ncmds = struct.unpack_from("<IIIII", data, off)
    p = off + (32 if magic == 0xfeedfacf else 28)
    for _ in range(ncmds):
        cmd, size = struct.unpack_from("<II", data, p)
        if cmd in (LC_ENCRYPTION_INFO, LC_ENCRYPTION_INFO_64) and struct.unpack_from("<I", data, p + 16)[0] != 0:
            return True
        p += size
    return False


def app_items(src: str):
    """[(dest, bytes, mode)] of an app bundle, from an .ipa or a .app folder; exits on what cannot run here."""
    files = []
    if os.path.isdir(src):
        name = os.path.basename(os.path.normpath(src))
        for root, _, names in os.walk(src):
            for n in names:
                full = os.path.join(root, n)
                if os.path.islink(full):
                    continue
                rel = os.path.relpath(full, src).replace(os.sep, "/")
                files.append((rel, open(full, "rb").read()))
    else:
        z = zipfile.ZipFile(src)
        apps = sorted({i.split("/")[1] for i in z.namelist() if i.startswith("Payload/") and i.split("/")[1].endswith(".app")})
        if len(apps) != 1:
            sys.exit(f"{src}: expected one Payload/NAME.app, found {apps}")
        name = apps[0]
        for info in z.infolist():
            if info.is_dir() or not info.filename.startswith(f"Payload/{name}/"):
                continue
            if (info.external_attr >> 16) & 0o170000 == 0o120000:       # symlink
                continue
            files.append((info.filename[len(f"Payload/{name}/"):], z.read(info)))
    if not name.endswith(".app"):
        sys.exit(f"{src}: not an app bundle")
    machos = 0
    for rel, data in files:
        slices = macho_slices(data)
        if not slices:
            continue
        machos += 1
        arm64 = [s for s in slices if s[0] == CPU_TYPE_ARM64 and s[1] != 2]    # 2: arm64e, PAC the S7 lacks
        if not arm64:
            sys.exit(f"{name}/{rel}: no plain arm64 code (only {[hex(s[0]) for s in slices]}); it cannot run on the S7")
        if any(macho_encrypted(data, s[2]) for s in arm64):
            sys.exit(f"{name}/{rel}: encrypted (FairPlay, an App Store download): this port cannot run it")
    if machos == 0:
        sys.exit(f"{src}: no executable found")
    size = sum(len(d) for _, d in files)
    print(f"app {name}: {len(files)} files, {machos} Mach-O, {size >> 10} KiB")
    return [(f"apps/{name}/{rel}", data, 0o755 if macho_slices(data) else 0o644) for rel, data in files]


def pack(items):
    """items: [(dest, src)]; dest 'app' selects an .ipa/.app.  Returns (blob, entries, ident)."""
    payload = bytearray()
    dirs = set()
    entries = []
    files = []
    have_apps = False
    for dest, src in items:
        if dest == "app":
            files += app_items(src)
            have_apps = True
            continue
        data = open(src, "rb").read()
        mode = 0o755 if os.access(src, os.X_OK) or dest == "autorun" else 0o644
        files.append((dest, data, mode))
    if have_apps:
        files.append(("apps/.ready", b"ready\n", 0o644))     # last: hero-run waits for it
    for dest, data, mode in files:
        if dest.startswith("/"):
            # an absolute destination, only where the kernel takes one (Note FE 0404, in 0342):
            # /System/Library/xpc/launchd.plist and files in /private/var/mobile/Library/TCC/
            entries.append((dest, mode, data))
            continue
        dest = dest.strip("/")
        parts = dest.split("/")
        for i in range(1, len(parts)):
            d = PREFIX + "/".join(parts[:i])
            if d not in dirs:
                dirs.add(d)
                entries.append((d, 0, b""))
        if len(PREFIX + dest) > 255:
            sys.exit(f"path too long for the drop zone: {dest}")
        entries.append((PREFIX + dest, mode, data))
    for path, mode, data in entries:
        p = path.encode()
        payload += struct.pack("<IIQ", len(p), mode, len(data)) + p
        payload += b"\0" * (-len(payload) % 8)
        payload += data
        payload += b"\0" * (-len(payload) % 8)
    if len(payload) > (DROP_BLOCKS - 1) * BLOCK:
        sys.exit(f"package too large: {len(payload)} bytes")
    ident = int(time.time())
    header = struct.pack("<8sIIQQ", b"HERODRP1", 1, len(entries), len(payload), ident)
    blob = header + b"\0" * (BLOCK - len(header)) + bytes(payload)
    blob += b"\0" * (-len(blob) % BLOCK)
    return blob, entries, ident
