# On-device IPA installer (`hero-installer`)

A small root daemon for the S7 iOS port. It is started at boot by
`hero-autorun` (which then execs `hero-run`) and listens on
**127.0.0.1:8081 only**. Open that address in Safari on the phone, choose an
`.ipa`, and it is unpacked and installed into `/Applications` without a PC.

It is deliberately **not TrollStore**: this port already boots with
`cs_enforcement_disable=1`, so copying a bundle into `/Applications` is
enough for LaunchServices to start it. There is no AMFI bypass, no CoreTrust
exploit and no per-app signing. The installer refuses what cannot run here:

- any Mach-O that is not **plain arm64** (the Exynos 8890 has no pointer
  authentication, so arm64e-only code is refused), and
- any Mach-O with a non-zero `LC_ENCRYPTION_INFO` `cryptid` (an App Store /
  FairPlay download).

Open-source IPAs and your own Xcode/CI builds work. App Store apps do not.

## What it does

1. Safari POSTs a multipart upload to `/install` (limit 256 MiB).
2. The daemon parses the ZIP central directory itself and inflates entries
   with zlib (iOS has no `unzip` binary), rejecting `..` paths and symlinks.
3. It requires exactly one `Payload/NAME.app` and validates the bundle
   (`Info.plist`, `CFBundleIdentifier`, `CFBundleExecutable`, at least one
   runnable Mach-O).
4. It moves the bundle to `/Applications/NAME.app` and writes a
   `.herolte-app` marker. It will not replace an app it did not install.
5. It registers the app with `LSRegisterURL` and, as the `mobile` user, with
   `LSApplicationWorkspace -registerApplication:`. If registration fails it
   drops `lsdb3.gone`, so the next clean boot rebuilds the LaunchServices
   database (the same recovery the drop-zone path uses).
6. Pages: `/` (upload form), `/apps` (apps it installed), `/log`
   (`/private/var/herolte/installer.log`), `/health`.

The inbox and logs are under `/private/var/herolte/inbox/` and
`/private/var/herolte/installer.log`.

## If `127.0.0.1:8081` does not answer

`hero-autorun` starts a **supervisor** that keeps the daemon alive: it logs
every start, the exit status or terminating signal of each attempt, and
restarts it up to 20 times. `hero-installer`'s stdout and stderr stay on
`/dev/console` (the persistent kernel ring), because that is the only log TWRP
can read; dyld writes `Library not loaded: ...` there. All messages are also
in `installer.log`. From TWRP, `tools/herolte-collect-twrp.py` pulls the ring,
that log, the crash reports and the hashes of the installed binaries.

A refused connection is therefore not ambiguous any more: the ring says
whether the fork, the dyld load, `bind`, or the app itself failed.

## Build

The binaries need the iPhoneOS SDK, so they are built by the existing
`mesa-ios` GitHub Actions workflow (macOS): `gpu/eagl/build-eagl.sh` compiles
them when `installer/` is present and signs them with
`gpu/eagl/test/hero-run.entitlements`. Download the `mesa-ios` artifact and
put `hero-installer` and `hero-autorun` in `work/artifacts/installer/`, then
build the TWRP ZIP with `tools/build-twrp-zip.py`. The ZIP builder includes them in the drop package
and checks that `hero-autorun` is the `autorun` entry.

Local build (on a Mac with Xcode) is the same commands as in the comments at
the top of each `.c` file. A plain arm64 build without the iPhoneOS SDK is not
useful: Foundation/LSApplicationWorkspace and the entitlements are required.
