# Working on the HEROLTE port (Galaxy S7 SM-G930F, Exynos 8890)

- Maintainer of this fork: **MeterCraft** (<https://github.com/MeterCraft>); upstream: wardevsa/ios-a5xelte. Credit both when publishing.
- Read `HEROLTE_PROGRESS.md` and `docs/herolte-bringup.md` first; record new device evidence in the former. The A5XELTE files below are the reference implementation this port adapts.
- XNU trials may write only BOOT (`/dev/block/platform/155a0000.ufs/by-name/BOOT`). Keep the stock BOOT and a TWRP backup of EFS (IMEI) off the phone; never write EFS, RECOVERY or the bootloader partitions. Confirm every other partition write with the user first.
- A full install also writes USERDATA (`sda18`) with the iOS HFSX root and the drop zone; that is destructive by design and documented in `docs/herolte-howto.md`. Never write EFS, RECOVERY, the bootloader or any other partition.
- Keep Apple-derived files out of git: the root image and its parts, `d22ap.adt`, Wi-Fi firmware (`fw.bin`, `nvram.txt`), `network.txt`, logs with SSIDs/serials, and the generated TWRP ZIP. They live under `work/`, which is outside the repository.
- Test claims separately: a successful build, a verified flash, a boot reaching SpringBoard, and a working feature are four different statements. Write down which one was actually observed.

## Current state (2026-12-08)

The `herolte` branch boots the **iPhone X iOS 16.7.16** userland on a flat
SM-G930F from a **Linux-built** root. Working: home screen, GPU acceleration
(OpenGL ES through Mesa Panfrost and the EAGL bridge), 8 cores with thermal
limits, touch, buttons, battery, Wi-Fi (WPA2), Bluetooth, front camera,
loudspeaker, wallpaper and Control Center blur. Not working: modem, rear
camera, sensors, deep sleep, Metal, vibration, iOS wallpaper gallery
thumbnails. Start iOS from TWRP (Reboot → System); an iOS-internal reboot can
leave the touch panel unpowered.

The last confirmed device state in `HEROLTE_PROGRESS.md` is a booted system
with a working LAN media server, and iSH installed in `/Applications` whose
LaunchServices registration needed one clean extra boot. The phone was not
reachable for the 2026-12-08 work, so the media fixes, installer and TWRP ZIP
below were validated on the PC only; the progress log says so explicitly.

## Repository structure (the relevant parts)

| Path | What it is |
| --- | --- |
| `docs/herolte-howto.md` | full macOS/CI install guide; also the manual TWRP path |
| `docs/herolte-linux-howto.md` | the same install built on Linux, start to finish |
| `docs/herolte-bringup.md` | porting notes and hardware evidence |
| `HEROLTE_PROGRESS.md` | chronological device evidence; append, do not rewrite |
| `xnu/patches/` | the kernel patch series (numbered; keep numbers stable) |
| `shim/herolte/` | loader and boot shim |
| `gpu/` | Mesa/Panfrost, EAGL bridge, audio plug-in, Metal experiments |
| `tools/herolte-drop.py` | drop-zone packer/flasher over adb (TWRP) |
| `tools/herolte_drop_lib.py` | the drop-zone binary format, shared by the packer and the ZIP builder |
| `tools/build-drop.py` | builds the 128 MiB drop package without adb |
| `tools/herolte-flash-root.py` | resumable, chunk-verified USERDATA flasher |
| `tools/build-twrp-zip.py` | builds and verifies the one-flash TWRP ZIP (not shipped in it) |
| `twrp/update-binary.in` | the phone-side flash script (placeholders filled by the builder) |
| `installer/` | the on-device IPA installer (`hero-installer`, `hero-autorun`) |
| `media/` | freely licensed test tracks (48 kHz AAC + MP3 + WAV) and baseline JPEGs |
| `tools/serve_media.py` | Range-capable LAN media server (iOS Safari needs 206) |
| `apps/` | small example apps built by the `ios-apps` workflow |

## Media rules

- `media/music/` must stay at **48 kHz stereo** (HakiosAudio advertises
  `HAKIOS_AUDIO_RATE` = 48000). Keep the `.m4a` `+faststart` (moov before
  mdat) and keep the `.mp3` fallback. `00-speaker-test.wav` isolates the
  speaker from the decoders.
- `media/photos/` must stay **baseline JPEG**, sRGB, stripped of EXIF, at most
  1400 px on the long side; `photos/thumbs/` holds the 700 px gallery versions.
  Progressive JPEGs crashed Safari when opened as a raw image document.
- Serve with `tools/serve-test-media.sh` (`tools/serve_media.py`), not with
  `python3 -m http.server`: the stock server does not answer `Range`, so iOS
  Safari reports every valid track as an error.
- Do not commit replacement media without checking its license and updating
  `media/README.md`. Keep the 48 kHz / baseline-JPEG properties.

## The TWRP ZIP

- Build it locally from **your own** `work/root.img.gz.part00..03`,
  `work/xnu-boot.img`, `work/artifacts/mesa/` and
  `work/artifacts/installer/`. The result contains Apple-derived code and must
  never be committed or attached to a release.
- `tools/build-twrp-zip.py` runs `tools/build-drop.py`, verifies the gzip
  stream, fills `twrp/update-binary.in`, writes the archive and reads every
  payload member back. Exit 0 means all of that passed.
- The phone-side script writes only USERDATA and BOOT, checks SHA-256 after
  every write, refuses to run on another device, remounts `/data` read-only if
  the ZIP is on internal storage, and reboots to iOS on success.
- If `/data` is mounted and the ZIP is on `/sdcard`, the script remounts
  `/data` read-only; an external SD card or USB OTG is the cleaner path.
- Never add code to `twrp/update-binary.in` that writes any other partition.
- Keep the script inside TWRP's tool set, which was verified on the device:
  `/sbin/sh` is **32-bit** for `$(( ))` (25 GiB values wrap, so compute in
  512-byte sectors or with `awk`), `gzip` is toybox and has **no `-t`** (use
  `gzip -dc >/dev/null`), `unzip` is Info-ZIP (ZIP64 end records work), and
  `dd`, `sha256sum`, `stat`, `blockdev` are available. Re-run the `/tmp`
  simulation from `HEROLTE_PROGRESS.md` after changing the script; a PC
  busybox test does not catch these.

## The on-device IPA installer

- `installer/hero-installer.c` is a root daemon on `127.0.0.1:8081`; it reads
  an uploaded IPA (ZIP + deflate through zlib), checks for exactly one
  `Payload/*.app`, checks every Mach-O is plain arm64 and not FairPlay
  encrypted, copies it to `/Applications`, registers it with LaunchServices
  and sets `lsdb3.gone` for the next boot if registration fails.
- `installer/hero-autorun.c` starts the daemon and then becomes `hero-run`.
- This is **not TrollStore**: there is no AMFI/CoreTrust bypass. The port runs
  with code-signing enforcement off, which is why copying bundles works. App
  Store IPAs are encrypted and cannot run; open-source and self-built apps can.
- Build the two binaries in the `mesa-ios` GitHub workflow (they need the
  iPhoneOS SDK; `gpu/eagl/build-eagl.sh` compiles `installer/`); put the
  artifact in `work/artifacts/installer/` before building the ZIP. The ZIP builder refuses to finish without them unless
  `--allow-missing-installer` is passed for a test.

## Documentation and the Wiki

- The GitHub Wiki is a real wiki (`ios-herolte.wiki.git`), not a `wiki/`
  directory in the repository. Its source of truth for user-facing install,
  installer, media and troubleshooting pages lives there; keep this repository
  and the Wiki consistent when a procedure changes.
- `AGENTS.md` (this file) is the engineering/handoff contract; `README.md`
  points newcomers at it. Do not delete existing donor/A5XELTE instructions.

## Known limitations (do not "fix" by guessing)

- No phone access on 2026-12-08: audio/image/installer changes are not
  device-verified. Record a boot log before claiming they work.
- LaunchServices on this setup sometimes returns `-1` on the install boot; the
  next clean boot rebuilds its database. Do not reboot during that rebuild.
- TWRP cannot mount HFS+, so the drop zone is the only install path for files
  on the iOS volume. There is no on-device unzip, tar, zip or codesign binary;
  the installer implements ZIP reading itself.
- The S7's cores have no pointer authentication: apps and dylibs must be plain
  arm64, not arm64e.
- The Wi-Fi ceiling is about 11.7 Mbit/s (kernel stack, not the LAN); large
  media is slow and Safari performance is CPU-bound.

# Working on the A5XELTE fork

- For Samsung SM-A510F work, read `A5XELTE_PROGRESS.md` and `docs/a5xelte-migration-map.md` first. Record new device evidence in the former and commit completed changes. Keep private VM addresses, passwords, device dumps and downloaded Apple binaries out of git.
- Preserve recovery p11, EFS p3 and the existing Linux BOOT checkpoint. Current XNU trials may write only the explicitly authorized BOOT p10; the donor's Xiaomi `fastboot` and USERDATA instructions are not A5XELTE instructions.
- Keep build success, recovered kernel markers, physical screen reports and iOS runtime behavior as separate claims. `NOTES.md` below is SWEET donor history; do not edit it to imply Samsung behavior.

## Original SWEET contributor instructions (donor reference)

- Read `NOTES.md` before starting; it contains the project goal, hardware facts,
  current blocker, local artifact locations and the next concrete action.
- The user switches agents frequently. Update the active handoff in `NOTES.md`
  after each milestone and before stopping. Record commits, CI run IDs, exact
  build/boot results and unfinished work. Distinguish observations from guesses.
- Commit completed changes. Use `gh` for GitHub Actions kernel builds and logs.
  Local single-file cross-compiles are useful before spending a CI run.
- Device bring-up uses temporary `fastboot boot` images. Preserve the Android
  installation and partition backups. The user approved (2026-10-15) using
  internal UFS for iOS and said Android may be deleted: the iOS root goes
  into the existing `userdata` partition (no GPT changes). Keep bootloaders,
  recovery, modem, persist and the backups intact, and confirm each
  destructive step with the user before running it.
- Keep device dumps, serial numbers and downloaded Apple artifacts out of git.
