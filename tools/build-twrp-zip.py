#!/usr/bin/env python3
"""Build the fully automatic TWRP flashable ZIP for the S7 iOS port.

The ZIP contains, and the phone-side script installs, in one flash:

  * the 20 GiB iOS root image (already gzip-compressed, four parts),
  * the XNU BOOT image,
  * the USERDATA drop-zone package (GPU, audio, Wi-Fi, media, on-device IPA
    installer, optional apps).

Everything runs on the phone: no adb, no PC commands after the flash.  The
script in the ZIP verifies the gzip stream, writes USERDATA and BOOT, writes
the drop zone, reads all three back, compares SHA-256, and reboots to iOS.

This builder is NOT part of the ZIP.  It is committed; the ZIP it produces is
not (it embeds Apple-derived code and is far larger than a git repository
should carry).

    python3 tools/build-twrp-zip.py \
        --root-parts ../work/root.img.gz.part* \
        --boot ../work/xnu-boot.img \
        --installer ../work/artifacts/installer \
        --out ../work/herolte-twrp.zip

Exit status is 0 only if every input was checked and the finished archive was
read back and verified.
"""

from __future__ import annotations

import argparse
import gzip
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
WORK = os.path.dirname(REPO)
WORKDIR = os.path.join(WORK, "work")
CHUNK = 4 << 20
ROOT_SIZE = 21474836480          # 20 GiB, the HFSX volume


def die(msg: str):
    print(f"build-twrp-zip: error: {msg}", file=sys.stderr)
    sys.exit(1)


def sha256_file(path: str, limit: int | None = None) -> str:
    h = hashlib.sha256()
    left = limit
    with open(path, "rb") as f:
        while True:
            n = CHUNK if left is None else min(CHUNK, left)
            if n == 0:
                break
            data = f.read(n)
            if not data:
                break
            h.update(data)
            if left is not None:
                left -= len(data)
    return h.hexdigest()


def sha256_parts(paths: list[str]) -> tuple[str, int]:
    """Hash of the concatenated files, as a plain byte stream."""
    h = hashlib.sha256()
    total = 0
    for p in paths:
        with open(p, "rb") as f:
            while True:
                data = f.read(CHUNK)
                if not data:
                    break
                h.update(data)
                total += len(data)
    return h.hexdigest(), total


class Chain:
    def __init__(self, paths):
        self.files = [open(p, "rb") for p in paths]

    def read(self, n=-1):
        out = b""
        while self.files and (n < 0 or len(out) < n):
            data = self.files[0].read(-1 if n < 0 else n - len(out))
            if not data:
                self.files.pop(0).close()
                continue
            out += data
        return out

    def close(self):
        for f in self.files:
            f.close()


def check_root(paths: list[str], image: str | None) -> tuple[str, str]:
    """Return (decompressed SHA-256, concatenated gzip SHA-256)."""
    gz_hash, gz_size = sha256_parts(paths)
    h = hashlib.sha256()
    size = 0
    stream = Chain(paths)
    try:
        with gzip.GzipFile(fileobj=stream) as gz:
            while True:
                data = gz.read(CHUNK)
                if not data:
                    break
                h.update(data)
                size += len(data)
    finally:
        stream.close()
    if size != ROOT_SIZE:
        die(f"the gzip parts decompress to {size} bytes, expected {ROOT_SIZE}")
    digest = h.hexdigest()
    if image:
        if not os.path.isfile(image):
            die(f"--root-image {image} does not exist")
        ref = sha256_file(image, ROOT_SIZE)
        if ref != digest:
            die(f"the parts do not match {image}: {digest} != {ref}")
        print(f"  root image matches {image}")
    print(f"  root image: {size} bytes, sha256 {digest}")
    print(f"  gzip parts: {gz_size} bytes, sha256 {gz_hash}")
    return digest, gz_hash


def build_drop(args, tmpdir: str) -> str:
    out = os.path.join(tmpdir, "drop.bin")
    cmd = [
        sys.executable, os.path.join(HERE, "build-drop.py"),
        "--out", out,
        "--mesa", args.mesa,
        "--drop", args.drop,
        "--media", args.media,
        "--installer", args.installer,
    ]
    if args.allow_missing_installer:
        cmd.append("--no-installer")
    else:
        cmd.append("--require-installer")
    for app in args.app:
        cmd += ["--app", app]
    print("Building the drop-zone package...")
    subprocess.run(cmd, check=True)
    return out


def zip_add(zf: zipfile.ZipFile, name: str, path: str, compress: bool):
    info = zipfile.ZipInfo(name, date_time=(2026, 12, 8, 0, 0, 0))
    info.external_attr = 0o100644 << 16
    info.compress_type = zipfile.ZIP_DEFLATED if compress else zipfile.ZIP_STORED
    with open(path, "rb") as src, zf.open(info, "w", force_zip64=True) as dst:
        shutil.copyfileobj(src, dst, CHUNK)


def zip_add_bytes(zf: zipfile.ZipFile, name: str, data: bytes, mode=0o100755):
    info = zipfile.ZipInfo(name, date_time=(2026, 12, 8, 0, 0, 0))
    info.external_attr = mode << 16
    info.compress_type = zipfile.ZIP_DEFLATED
    zf.writestr(info, data)


def verify_zip(path: str, expected: dict[str, tuple[int, str]]):
    with zipfile.ZipFile(path) as zf:
        bad = zf.testzip()
        if bad:
            die(f"the finished ZIP is corrupt at {bad}")
        names = set(zf.namelist())
        for name, (size, digest) in expected.items():
            if name not in names:
                die(f"the finished ZIP is missing {name}")
            h = hashlib.sha256()
            n = 0
            with zf.open(name) as f:
                while True:
                    data = f.read(CHUNK)
                    if not data:
                        break
                    h.update(data)
                    n += len(data)
            if n != size or h.hexdigest() != digest:
                die(f"the finished ZIP has a bad {name} ({n} bytes, {h.hexdigest()})")
            print(f"  verified {name}: {os.path.basename(name)} {n} bytes")
        if "META-INF/com/google/android/update-binary" not in names:
            die("the finished ZIP has no update-binary")
        script = zf.read("META-INF/com/google/android/update-binary").decode("utf-8", "replace")
        if "@" + "VERSION@" in script or "@ROOT_SIZE@" in script:
            die("update-binary still contains unfilled placeholders")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--root-parts", nargs="+", required=True,
                    help="the gzip parts, in order (default: work/root.img.gz.part*)")
    ap.add_argument("--root-image", default=os.path.join(WORKDIR, "root.img"),
                    help="optional uncompressed image to cross-check against")
    ap.add_argument("--boot", default=os.path.join(WORKDIR, "xnu-boot.img"))
    ap.add_argument("--mesa", default=os.path.join(WORKDIR, "artifacts/mesa"))
    ap.add_argument("--drop", default=os.path.join(WORKDIR, "drop"))
    ap.add_argument("--media", default=os.path.join(REPO, "media"))
    ap.add_argument("--installer", default=os.path.join(WORKDIR, "artifacts/installer"))
    ap.add_argument("--app", action="append", default=[], help="an .ipa or .app to preinstall (repeatable)")
    ap.add_argument("--allow-missing-installer", action="store_true",
                    help="build a test ZIP without the on-device installer")
    ap.add_argument("--version", default=None)
    ap.add_argument("--out", default=os.path.join(WORKDIR, "herolte-twrp.zip"))
    args = ap.parse_args(argv)

    version = args.version or "2026.12.08"
    parts = sorted(os.path.abspath(p) for p in args.root_parts)
    if len(parts) != 4:
        die(f"expected 4 root parts, got {len(parts)}")
    for p in [*parts, args.boot]:
        if not os.path.isfile(p):
            die(f"missing input: {p}")
    if not args.allow_missing_installer:
        for name in ("hero-installer", "hero-autorun"):
            if not os.path.isfile(os.path.join(args.installer, name)):
                die(f"missing {name} in {args.installer}; run the mesa-ios workflow "
                    "and put its files there (or pass --allow-missing-installer for a test)")
    if " " in os.path.abspath(args.out):
        die("the output path contains a space; TWRP's ZIP handling is happier without one")

    print("Checking inputs...")
    boot_size = os.path.getsize(args.boot)
    if not (1 << 20) <= boot_size <= 41943040:
        die(f"BOOT image is {boot_size} bytes; the partition is 41943040")
    boot_sha = sha256_file(args.boot)
    print(f"  BOOT: {boot_size} bytes, sha256 {boot_sha}")
    root_sha, _ = check_root(parts, args.root_image)

    with tempfile.TemporaryDirectory(prefix="herolte-twrp-") as tmpdir:
        drop = build_drop(args, tmpdir)
        drop_size = os.path.getsize(drop)
        if drop_size % 4096:
            die(f"drop package is not a multiple of 4096: {drop_size}")
        if drop_size > 128 * 1024 * 1024:
            die(f"drop package is too large: {drop_size}")
        drop_sha = sha256_file(drop)
        print(f"  drop: {drop_size} bytes, sha256 {drop_sha}")

        template = open(os.path.join(REPO, "twrp", "update-binary.in"), encoding="utf-8").read()
        script = (template
                  .replace("@VERSION@", version)
                  .replace("@ROOT_SIZE@", str(ROOT_SIZE))
                  .replace("@ROOT_SHA256@", root_sha)
                  .replace("@BOOT_SIZE@", str(boot_size))
                  .replace("@BOOT_SHA256@", boot_sha)
                  .replace("@DROP_SIZE@", str(drop_size))
                  .replace("@DROP_SHA256@", drop_sha))
        if "@" + "VERSION@" in script:
            die("the update-binary template has an unknown placeholder")

        sums = (f"{root_sha}  root.img\n{boot_sha}  boot.img\n{drop_sha}  drop.bin\n"
                f"{version}  VERSION\n").encode()

        out = os.path.abspath(args.out)
        os.makedirs(os.path.dirname(out), exist_ok=True)
        if os.path.exists(out):
            os.remove(out)
        print(f"Writing {out} ...")
        with zipfile.ZipFile(out, "w", allowZip64=True) as zf:
            zip_add_bytes(zf, "META-INF/com/google/android/update-binary", script.encode())
            zip_add_bytes(zf, "META-INF/com/google/android/updater-script",
                          b"# The shell update-binary next to this file does the work.\n", 0o100644)
            zip_add(zf, "payload/SHA256SUMS", _write_tmp(tmpdir, "SHA256SUMS", sums), True)
            zip_add_bytes(zf, "payload/VERSION", (version + "\n").encode(), 0o100644)
            for p in parts:
                zip_add(zf, "payload/" + os.path.basename(p), p, False)
            zip_add(zf, "payload/boot.img", args.boot, False)
            zip_add(zf, "payload/drop.bin", drop, True)

        print("Verifying the finished archive...")
        expected = {"payload/" + os.path.basename(p): (os.path.getsize(p), sha256_file(p)) for p in parts}
        expected["payload/boot.img"] = (boot_size, boot_sha)
        expected["payload/drop.bin"] = (drop_size, drop_sha)
        verify_zip(out, expected)

    total = os.path.getsize(out)
    print()
    print(f"OK: {out}")
    print(f"    {total} bytes ({total / (1 << 30):.2f} GiB)")
    print(f"    flash in TWRP, then the script verifies and reboots by itself")
    return 0


def _write_tmp(tmpdir: str, name: str, data: bytes) -> str:
    path = os.path.join(tmpdir, name)
    with open(path, "wb") as f:
        f.write(data)
    return path


if __name__ == "__main__":
    raise SystemExit(main())
