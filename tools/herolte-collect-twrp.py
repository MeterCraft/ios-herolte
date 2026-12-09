#!/usr/bin/env python3
"""Collect the iOS-side evidence from TWRP (read-only, over adb).

The phone only exposes adb while TWRP is running.  This script does not write
to any partition: it reads the persistent kernel ring (tool 0206) and the HFSX
root volume through tools/herolte-hfs-read.py, so the installer log and the
crash reports become readable without pulling the 27 GB USERDATA partition.

    tools/herolte-collect-twrp.py [--out work/logs/twrp-2026-12-09] [--artifacts DIR]

It writes:

    ring.txt            decoded kernel ring (boot messages, hero-* console)
    ring.bin            raw ring area (may contain identifiers)
    root-ls.txt         listing of /private/var/herolte
    crash-ls.txt        listing of /private/var/mobile/Library/Logs/CrashReporter
    installer.log       the installer's own log (if the daemon ran)
    crash/*.ips         matching crash reports
    drop-sha256.txt     hashes of the installed drop binaries

Keep the output out of git: it contains device identifiers and Apple paths.
"""

from __future__ import annotations

import argparse
import datetime
import hashlib
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
WORK = os.path.dirname(REPO)
DEFAULT_OUT = os.path.join(WORK, "work", "logs")

DROP_DIR = "/private/var/herolte"
CRASH_DIR = "/private/var/mobile/Library/Logs/CrashReporter"
INTERESTING = ("ish", "safari", "mediaserverd", "springboard", "backboardd",
               "launchd", "assertion", "panic", "jetsam", "watchdog")


def run(cmd: list[str], **kw):
    return subprocess.run(cmd, capture_output=True, text=True, **kw)


def adb_ready() -> bool:
    p = run(["adb", "devices"])
    lines = [l for l in p.stdout.splitlines()[1:] if l.strip()]
    print("adb devices:", ", ".join(lines) if lines else "(none)")
    # TWRP reports the state as "recovery", not "device".
    return any(("\tdevice" in l or "\trecovery" in l) for l in lines)


def hfs(*args: str):
    return run([sys.executable, os.path.join(HERE, "herolte-hfs-read.py"), *args])


def get_tree(path: str, out: str) -> bool:
    """Copy one file from the HFSX root; False when it does not exist."""
    p = hfs("get", path, out)
    if p.returncode != 0 or not os.path.exists(out):
        print(f"  missing: {path}" + (f" ({p.stderr.strip()[:120]})" if p.stderr.strip() else ""))
        return False
    print(f"  {path} -> {out} ({os.path.getsize(out)} bytes)")
    return True


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", default=None, help="output directory (default: work/logs/twrp-DATE)")
    ap.add_argument("--artifacts", default=os.path.join(WORK, "work", "artifacts", "installer"),
                    help="local installer build to compare the installed binaries with")
    args = ap.parse_args(argv)

    if not adb_ready():
        print("Boot TWRP (Volume Up + Home + Power), connect USB, then run this again.", file=sys.stderr)
        return 1

    out = args.out or os.path.join(
        DEFAULT_OUT, "twrp-" + datetime.date.today().isoformat())
    os.makedirs(os.path.join(out, "crash"), exist_ok=True)
    print("output:", out)

    print("== kernel ring")
    ring = run([sys.executable, os.path.join(HERE, "herolte-log-pull.py"), "adb",
                os.path.join(out, "ring.txt")])
    print(ring.stdout.strip() or ring.stderr.strip())

    print("== /private/var/herolte")
    ls = hfs("ls", DROP_DIR)
    with open(os.path.join(out, "root-ls.txt"), "w") as f:
        f.write(ls.stdout + ls.stderr)
    print(ls.stdout.strip() or ls.stderr.strip())
    get_tree(DROP_DIR + "/installer.log", os.path.join(out, "installer.log"))

    print("== crash reports")
    crash_ls = hfs("ls", CRASH_DIR)
    with open(os.path.join(out, "crash-ls.txt"), "w") as f:
        f.write(crash_ls.stdout + crash_ls.stderr)
    names = []
    for line in crash_ls.stdout.splitlines():
        parts = line.split(None, 2)
        if len(parts) == 3 and parts[0] == "f":
            names.append(parts[2])
    picked = [n for n in names if any(k in n.lower() for k in INTERESTING)]
    print(f"  {len(names)} files, {len(picked)} matching {INTERESTING}")
    for name in picked:
        get_tree(f"{CRASH_DIR}/{name}", os.path.join(out, "crash", name))

    print("== installed drop binaries")
    hashes = []
    for name in ("autorun", "hero-run", "hero-installer"):
        local = os.path.join(out, "installed-" + name)
        if get_tree(f"{DROP_DIR}/{name}", local):
            with open(local, "rb") as f:
                hashes.append((name, hashlib.sha256(f.read()).hexdigest(), os.path.getsize(local)))
    if os.path.isdir(args.artifacts):
        for name in ("hero-autorun", "hero-installer"):
            p = os.path.join(args.artifacts, name)
            if os.path.isfile(p):
                with open(p, "rb") as f:
                    hashes.append(("local " + name, hashlib.sha256(f.read()).hexdigest(), os.path.getsize(p)))
    with open(os.path.join(out, "drop-sha256.txt"), "w") as f:
        for name, digest, size in hashes:
            f.write(f"{digest}  {size:9d}  {name}\n")
            print(f"  {digest}  {size:9d}  {name}")

    print("done. Send back:", ", ".join(os.path.join(out, f) for f in
          ("ring.txt", "installer.log", "drop-sha256.txt")))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
