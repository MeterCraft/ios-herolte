# HEROLTE (Galaxy S7 SM-G930F, Exynos 8890): progress

Keep these separate: build, recovered markers, what is visible on screen and
iOS behaviour. Plan and hardware map in `docs/herolte-bringup.md`.

## 2026-10-20

- Device: SM-G930F, unlocked bootloader, TWRP installed.
- `shim/herolte/probe.S` + `probe.c` built with Arm GNU Toolchain 14.2.rel1
  (`aarch64-none-elf`): 10,784-byte Image, only PC-relative relocations
  (ADR_PREL_PG_HI21, ADD_ABS_LO12_NC, CALL26), no library calls.
  **Build only**; it did not run on the phone.
- `tools/herolte-pack-boot.py` tested with a synthetic BOOT image
  (2048-byte page, DTBH v2 with chip 8890): keeps the DTBH and ramdisk, copies
  `text_offset`/flags from the stock kernel, recomputes the header SHA-1.
  Not yet tested with the S7's real BOOT.
- Phone BOOT (custom ROM, not stock), read with `dd` from TWRP:
  41,943,040-byte partition, 2048-byte page, 38 MB uncompressed arm64 kernel
  with `text_offset=0x80000`, DTBH v2 with 3 Exynos 8890 DTBs
  (hw_rev 4–7, 8, 9). DTB: RAM `0x80000000+0x7e400000` and `0x880000000+2G`,
  initrd at `0x82000000`, TIMA reservations `0xb1000000`, ION from
  `0xc0000000`, modem `0xf0000000`. `0xe2a00000` falls in a free hole.
- `probe-boot.img` built from that BOOT (1,495,056 bytes).
- **First test on the phone (user report):** the probe shows white text over
  the logo and the "TWRP IN 60 S" countdown; when it finishes, the phone
  reboots to TWRP by itself. This proves that S-Boot runs our Image (correct
  arm64 header + DTBH), that the `0xe2a00000` framebuffer with the DECON_F HW
  trigger works, that CNTPCT advances, and that reboot to recovery through the
  PMU `0x105c0000` (INFORM2/INFORM3/SWRESET) works.
- **Probe photo:** EL 1; SCTLR `0x30c5183e` (MMU off); FDT `0x8a000000`;
  IMAGE `0x800bc000`; MIDR `0x410fd034` (Cortex-A53 r0p4); MPIDR
  `0x80000100`; MMFR0 `0x1122` (no 16 KiB); PFR0 `0x2222`; ISAR0 `0x11120`
  (AES/SHA1/SHA2/CRC32, **no LSE**); CNTFRQ **0** (like the A5: frequency
  from the ADT, 26 MHz); previous DECON trigger `0x12b0`; initrd
  `0x89000000..0x890dbf7e` (the ROM's ramdisk).
- Consequence: there are 16 MiB between initrd and FDT, little for the XNU
  payload. `xnu_boot` now looks for the payload appended to its Image
  (`herolte-pack-boot.py --append`) and uses the initrd only as a fallback.
- Patch series normalised on `xnu-8796.141.3` (see
  `docs/herolte-bringup.md`): 123 patches apply with plain `git apply`,
  including `0200-herolte-board-target`. 12 moved to `xnu/patches-pending/`
  (the 10 broken ones plus the A5 GPU `0133`/`0134`, published later).
  **The HEROLTE kernel has not been built yet**: Actions pending.
- `shim/herolte/xnu_boot` (loader) and `tools/mkadt_herolte.py` written and
  built/run locally; not tested on the phone.
- `0106`/`0107` rewritten as `0201-herolte-amfi-bridge` and
  `0202-herolte-4k-unsigned-dyld-cache`; 125 patches apply in order.
- **First HEROLTE kernel built on Actions** (fork `wardevsa/ios-a5xelte`,
  branch `herolte`, run 39477885586, commit fb6194b): `xnu-kernel` artifact
  of 61 MB. The LSE check found a single match, inside `K256` (SHA-256
  constants in `__TEXT`), i.e. data: the kernel code has no LSE atomics. The
  check now ignores `K256`.
- Actions publishes build errors as public annotations (logs require a GitHub
  session).
- **First XNU boot on the S7** (`xnu-boot.img`: loader + 16,474,720-byte
  appended payload; kernel sha256 `61a9dd49…ca5d`, cmdline
  `debug=0xc serial=3 cpus=1 keepsyms=1 -enable_kprintf_spam -noprogress`).
  User photo: XNU console on the framebuffer with VM bootstrap, zone_init,
  firehose, scheduler, KDP serial, `iBoot version: herolte-entry`,
  `SWEET PRNG`, `A5XELTE pthread: libpthread-514.100.2 registered`,
  `SWEET AMFI: built-in interface registered`, platform expert started. Panic
  in `SweetCPU.cpp:86`: `unsupported topology cpu=0 mpidr=0x100 count=1` (the
  check expected the A5's MPIDR 0).
- `0203-herolte-boot-mpidr`: the boot MPIDR is a board constant
  (`A5XELTE_BOOT_MPIDR`: A5 `0x0`, herolte `0x100`).
- **Full kernel through the root wait** (run 39481021599, kernel sha256
  `ffa3d8ea…432f`, same cmdline). User photo: `A5XELTE CPU: cpu=0 mpidr=0x100
  came alive; SGI1 OK`, `1/1 CPUs initialized, SGI1 verified`, BSD init,
  AppleKeyStore, IOWatchdog, IOCoreSurfaceRoot, button/touch HID, SWEET AMFI
  (0201) and Sandbox registered, HFS 627.100.6, Skywalk self-tests `PASSED`,
  `lo0`/`gif0`/`stf0`, and finally `Waiting on <dict>IOProviderClass IOMedia,
  Content Apple_HFS</dict>`. This is the expected point: no storage driver
  yet.
- **First UFS probe** (`0204`, run 39484347438, kernel `d3905386…45f2`,
  `ufsprobe=1`): `cap 0x383ff0f ver 0x200 hcs 0x10f hce 0x1 is 0
  utrlba 0x0:ef002000 dbr 0 rsr 1`, `txprdt 0xc rxprdt 0xc nexus 0xffff`.
  The host stayed alive after S-Boot and took our list. TEST UNIT READY on
  LUN 0 (3 times): `ocs 0x7 upiu 0x21 response 0x1 status 0x2`, i.e. a real
  response UPIU with CHECK CONDITION: the transport (UTRD with byte offsets,
  PRDT, NEXUS, doorbell) works. The probe did not continue to READ because it
  aborted after the TUR. Next: print the sense data, try LUN 0..7 and read
  LBA1 even if the TUR fails.
- **Second UFS probe** (run 39486812960, kernel `00f0b0da…deb1`): LUN 0–3
  answer NOT READY (sense key 2, ASC/ASCQ 0/0); LUN 4–7 ILLEGAL REQUEST
  ASC 0x25 (they do not exist: the S7 has 4 LU). READ(10) LBA1 on LUN 0: NOT
  READY. Hypothesis: S-Boot leaves the device in a low-power mode; Linux
  wakes it with START STOP UNIT (ACTIVE) on the UFS Device W-LUN (`0xD0`).
  `0204` now does that before the first command (probe and init).
- **Third UFS probe: reads working** (run 39489906319, kernel
  `869c4c5f…d74a`). W-LUN `0xD0` TUR: NOT READY ASC/ASCQ 04/02
  ("initializing command required"); `START STOP UNIT (ACTIVE) 0`; LUN 0–3
  TEST UNIT READY 0; `READ(10) LBA1 0, signature EFI PART`; GPT of 128
  128-byte entries at LBA 2; partitions p1 `BOTA0` … p17 `USERDATA`
  (~21.5 GB, 4 KiB blocks). First read from the UFS under XNU.
- **First root mounted from UFS.** 32 MiB HFSX volume
  (`hfs-test-image`, sha256 `043f1459…8b94`) written by adb/TWRP to the start
  of USERDATA (`/dev/block/sda18`); BOOT with `rd=ufsroot0 ufsroot=USERDATA
  cs_enforcement_disable=1` (same kernel `869c4c5f…`); both verified by
  readback. Photo: `"USERDATA" on LUN 0: first block 0x22e0ac, 21566 MiB,
  read-only`, `BSD root: ufsroot0, major 1, minor 0`, `hfs: mounted HEROTEST
  on device b(1, 0)`, `root volume is not authenticated (error 25);
  continuing unsealed`, `devfs_kernel_mount: kernel_mount failed: 2` (the
  image has no `/dev`), and the expected panic `exec of /sbin/launchd failed,
  errno 2`. Next: iOS 16 root image.
- **iOS 16.7.16 (iPhone X, D22AP) root on USERDATA.** `ios-root` workflow in
  the private repo `wardevsa/ios-herolte-root` (the image is Apple software;
  it is not published): 20480 MiB HFSX, 3 gzip parts verified by SHA-256.
  Written with `tools/herolte-flash-root.py` (64 MiB blocks with SHA-256
  readback, zeros written on the phone; a dropped adb server connection was
  resumed from the state file): 320/320 blocks, image sha256 `2e200c51…13ca8`,
  `HX` signature at offset 1024. ADT with the real D22AP `/product` (63
  properties) and kernel `d706ccd8…e271` (includes 0205). Boot:
  `rd=ufsroot0 ufsroot=USERDATA ufsrw=1 rootrw=1 cs_enforcement_disable=1
  unentitled_ios_sim_launch=1 ignition_level=1 launchd_unsecure_cache=1
  wdt=-1 -wdt_no_pmu wdt_test=no_user_checkin`, verified by readback.
- **First iOS boot** (persistent log 0206, kernel `012d056a…af10`, 53
  flushes): launchd does the whole early boot (fsck, mount-phase-1/2, keybag,
  obliteration, launchd_cache_loader with `launchd_unsecure_cache`) and
  reaches `Early boot complete`; it launches SpringBoard, backboardd, keybagd,
  bluetoothd, fairplayd.H2, etc. SpringBoard aborts in a loop (24 times):
  `NSInternalInconsistencyException: We expect a valid bounds for
  configuration ... Main-External ... CADisplay.name = Wireless ... bounds
  {{0,0},{0,0}}` — there was no main display: the ADT's `disp0` said
  `samsung,herolte-display` and AppleCLCD matches `samsung,a5xelte-display`.
- **With the ADT fixed** (boot `67953d9b…ea19`, same kernel): `SWEET FB:
  AppleCLCD 1440x2560 stride 5760 at 0xe2a00000 ... presented as 1125x2436`,
  backboardd configures the display (`display on`) and creates 1440x2560 and
  1125x2436 surfaces; **SpringBoard no longer crashes** (only CommCenter,
  without a modem, and driverkitd). After ~5 min of log there is still no
  `swap`.
- **Long boot (~20 min) with the fixed ADT:** log up to flush #37 (46 KB).
  backboardd does `SwapBegin` (sel 4) and sel 52, but never `SwapEnd` (sel 5):
  no `SWEET FB: swap`, no vsync notification registration. The log stops
  growing well before the end. `0207`: thread sampler (`sweet_sample.c`,
  SpringBoard/backboardd, at 90 s and every 120 s) and `HEROLTE LOG: alive N
  s` heartbeat every 60 s.
- **0207 samples** (kernel with sampler, ~14 min, stable heartbeat every 60 s:
  the system is not hung). Symbolicated against the image's dyld cache:
  backboardd's `IOMFBServer` thread rasterises with QuartzCore's CPU renderer
  (`CA::OGL::SW::scanline`, vImage's `vAlpha_Blend`) and retries `eagl_init`
  (looking for a GPU) on every `render_for_time`; backboardd's main thread is
  stuck in `CA::Display::Display::update` (mach_msg) and SpringBoard waits in
  `FBSystemShellInitialize` (synchronous check-in with backboardd). With a
  single A53 the first frame never finishes.
- `0208`: SMP on the 4 A53s (MPIDR `0x100..0x103`) through PSCI `CPU_ON`,
  GICv2 IPIs directed by each core's ITARGETSR0 mask (adapted from the A5's
  pending 0112/0113). Requires `cpus=4`.
- **First boot with 4 cores** (`cpus=4`, boot `77af8df8…d298`): photo
  `A5XELTE CPU: cpu=1..3 PSCI CPU_ON rc=0 ... came alive; SGI1 OK`,
  `4/4 CPUs initialized, SGI1 verified`; boot is noticeably faster. Log
  (flush #67, 11 min): backboardd's main thread no longer blocks; it now waits
  in `DMPerformMigration` (synchronous XPC) while
  `com.apple.migrationpluginwrapper` aborts (3 times), and SpringBoard stays
  in `FBSystemShellInitialize`. CommCenter crashes 45 times (no modem). Still
  no `swap`.
- `tools/herolte-tune-ios-root.sh` (in the `ios-root` workflow): like the
  donor's v12/v13 images, `LastSystemVersion` in
  `com.apple.migration.plist`, CommCenter out of `launchd.plist`,
  `BKNoWatchdogs` + watchdog exception for Setup, and the
  `/private/var/containers` skeleton. `herolte-flash-root.py --diff` rewrites
  only the 64 MiB blocks that changed.
- **Tuned root** (22 blocks rewritten with `--diff`, image `6e77614c…c156`):
  no migration or CommCenter. **First SwapEnd from backboardd** (`sel 5`,
  1132-byte registration), immediately followed by `display off` (the driver
  fades to black and does not present), then `display on`; SpringBoard creates
  its first IOSurfaces (ids 7–10). Sample at ~6 min: SpringBoard in
  `GSEventRunModal` (UI started), backboardd rasterising on 4 threads
  (`CA::OGL::SW::image_sampler`). Next BOOT (`a3bce0c3…0758`):
  `a5fb_keep_on=1 a5fb_noconsole=1 a5fb_perf=1`.
- **0209 (swap register dump):** the first two swaps are deliberately black
  frames (`0x104=0x80000007`, all surface ids 0, background
  `0x10c=0xff000000`); afterwards no swap with content arrives. backboardd
  creates its render surfaces as `0x62336138` ('b3a8', 2 planes) of 1440x2560
  and 1125x2436: the default surface (1440x2560 panel) contradicts the
  presented size (1125x2436).
- **🍎 iOS on screen (2026-10-22, boot `a2d97ebe…2239`, `sweetfb_native=1`):**
  with the real panel size, first the Apple logo and then the "Hello" setup
  screen (bonjour), with time, battery and the iPhone X start indicator. Touch
  and buttons have no driver yet.
- `0210`: buttons via GPIO ALIVE (`0x10580000`, from the BOOT DTB): Power
  GPA2 pin 4; Vol+/Vol-/Home GPA0 pins 3/4/5, active low, read-only with
  debounce (parameterised A5 driver). Touch: `sec_ts` at 0x48 of HSI2C
  `0x14E10000`, IRQ GPA1 pin 0 (pending).
- **Buttons on the phone (boot `8c9c5843…dd25`, 0210):** all four are detected
  and reach iOS (`SWEET HID: key 0xe9/0xea/0x40/0x30`). Power locks/unlocks
  (with `a5fb_keep_on` the image freezes and on wake returns to "Hello"); Home
  and volume change nothing on "Hello" (iPhone X identity: swipe up is used).
- `0211`: touch driver `bsd/dev/herolte_touch.c` (sec_ts at 0x48 of HSI2C
  `0x14E10000`, GPF1-0/1 pins function 2, INT GPA1-0 sampled every 5 ms;
  8-byte `0x71` events, 0..4095 coordinates scaled to 1440x2560) and
  `SweetHID` with the S7 panel geometry. It does not touch PMIC LDO32/33: if
  it does not respond, it leaves a note.
- **0211 on the phone:** GPF1 `dat=0` and GPA1 `dat=0` (SDA/SCL and INT low),
  the touch HSI2C stays at `trans=0x2000c` with the first byte in the FIFO:
  sec_ts is unpowered after S-Boot.
- **0212 on the phone:** the PMIC batcher (`0x10550000`) completes the
  register send, but the read stays at `bat_state=0x200` with an empty RX
  FIFO; nothing was powered (the voltage check never ran). `0213`: bus init
  like the Linux probe (reset, master, HS code `0x0f`, HS|AUTO), three read
  methods (Linux ext, 7-bit, with STOP) and a register dump on every failure.
- **0213/0214:** both froze the phone (0213 after resetting the PMIC HSI2C;
  0214 when starting the batcher's first program at ~56 s).
- **0215 (read-only probe, booted fine):** PMU APM `config=0x1 status=0x10000
  option=0` (M3 powered but held, no `ENABLE_APM`), mailbox `0x11240000` all
  zero, SRAM `0x11200000` with a valid Cortex-M vector table
  (`00004000 0000009d …`): S-Boot leaves the APM firmware loaded and the M3
  stopped.
- `0216`: touch power via the APM, like Linux with the screen on: release the
  M3 (`APM_CONFIG |= 1`, mailbox IRQ to 0, `APM_OPTION |= ENABLE_APM`) and
  ask it via mailbox for S2MPS16 reads/writes (LDO32/33). The batcher is
  behind `herotouch=2`.
- **🖐 Touch working (0216, boot `626b33c7…2d1d`):** the APM answers via
  mailbox (S2MPS16 `id=0x2`, `L32CTRL=0x2e`, `L33CTRL=0x3c`; writes
  `0xee`/`0xfc` with response `0xa`, readback correct); with the LDOs on,
  SDA/SCL rise (`GPF1 dat=0x3`), sec_ts is in app mode (`0x20`, id `ac a5 52`,
  tx=15 rx=26) and touches reach iOS (coordinates 0..4095 confirmed). Very
  slow and the swipe-up gesture does not complete: I2C reads with `int=0x400`
  (NACK) right after the finger lands lose the movement events.
- `0217`: read retries like `sec_ts_i2c_read()` (up to 10),
  `moves/i2c_retries/lost_reads` counters; the 11 s pauses only with
  `herotouchslow=1` (touch is ready within a few seconds).
- **0217 on the phone:** `moves=835 i2c_retries=6 lost_reads=0`: movements
  arrive complete; the "Hello" gesture does not advance because Setup waits
  for CoreTelephony/activation (same as the donor).
- **🏠 iOS home screen (2026-10-23):** image with Setup marked complete (image
  `035edb65…d60a`, 155-block differential flash): home screen and Control
  Centre with touch. No apps (staging excluded `/Applications`; two
  "Waiting…" icons) and very slow.
- `STAGE_ALL_APPS=1` in `ios-root` (all apps, ~215 MiB) and `0218` + ADT
  `cpu4..7`: the 4 Mongoose (MPIDR `0x0..0x3`) as logical 4–7 with `cpus=8`.
- **8 cores (ADT with `arm,cortex-a53` also on the Mongoose):**
  `8/8 CPUs initialized`; `0219` confirms the counter is common to both
  clusters (lag < 1 ms) and timers wake on all 8 (21 ms over 20). The Mongoose
  report `midr=0x531f0011`, `ctr=0x84448005` (128 B I-cache line vs 64 B on
  the A53s).
- With all apps it stayed on the logo: `lsd` never finished seeding the
  LaunchServices database because MobileGestalt computed the UDID and waited
  forever for `mac-address-bluetooth0` (it was not in `/chosen`). With
  synthetic MACs in the ADT (`02:48:45:52:4f:0x`): **home screen with icons**
  (Photos, App Store, Settings, Phone, Safari, Messages) and Settings > About
  opens ("iPhone X", iOS 16.7.16, 21 GB).
- **Battery (0220/0221):** the fuel gauge is the MAX77854's (`0x36` on
  HSI2C_1 `0x13650000`, GPD1-2/3 pins; no ACK on HSI2C_0). Real readings on
  the phone: 100 %, 4339 mV, +114 mA with charger; 4043 mV, −749 mA without;
  FULLCAP ≈ 2000 mAh. iOS shows 100 % → 99 %.
- **Power button (0220):** with `a5fb_keep_on` the screen-off is accepted if
  it arrives < 3 s after pressing Power; it locks and turns the screen off,
  and returns with the lock screen.
- `0222`: experimental `sweetfb_scale=1`, iOS draws 960x1706 and the kernel
  scales x1.5 (fewer pixels for CPU rendering).
- **More RAM (2026-10-23):** the second DRAM bank (`0x880000000`,
  2 GiB, no `reserved-memory`) for XNU with `mkadt_herolte.py --bank2`.
  With 2 GiB the kernel sees the memory but panics in
  `kmem_range_init` (its virtual ranges do not fit). With
  `--bank2-mb 1024` it boots; the secondaries did not arrive (CPU_ON rc=0 with
  entry > 4 GiB) and `0223` enters through a trampoline at `0x8fffe000`:
  **1 GiB and 8/8 cores**, home screen "quite a bit smoother, opens
  everything much faster".
- **0224:** parallel screen copy (3 helper threads): from 10–20 ms to
  ~5 ms per frame, up to 16 fps with motion. The `kmem` log showed why 2 GiB
  did not fit: the kernel (macOS configuration) reserves a 16 × RAM compressor;
  `vm_compression_limit` limits it. With 2 GiB it passes that point but panics
  in `write_pte_fast` (unaligned PTE, 16 KiB pages over 4 KiB). **Current
  configuration: `--bank2 --bank2-mb 1536`, `vm_compression_limit=98304`,
  `cpus=8`: 1.5 GiB, boots.**
- **Mali-T880 GPU (0225/0226):** the G3D domain and clocks already come up on
  from S-Boot; `GPU_ID=0x08802000` (Mali-T880 r2p0), 12 shader cores
  (`0xff0f`), 1 tiler, 1 L2. With `herogpu=3`: L2, shader core 0 and tiler on
  (ready `0x1`) and **first job on the GPU**: `WRITE_VALUE` on JS1/AS0 with
  `irq=0x2 mmu=0 exception=1 output=0`, no faults and no effect on iOS.
- **🎨 The GPU draws (0227–0230, 2026-10-24):** the T720's simple descriptor
  (SFBD) gives `DATA_INVALID_FAULT`; with Mesa's v5 multi-target (MFBD) and
  the "disabled with hierarchy" tiler (4096 mask, 512-byte header) the
  fragment job writes **256/256 pixels** into private memory, and with
  `herogpu=6` **paints the whole 1440x2560 screen green in 16.6 ms with a
  single shader core** (user photo). The iOS copy pauses for 8 s
  (`sweet_fb_hold_until`) so it can be seen.
- **0231:** all **12 shader cores** (`0xff0f`) come up at S-Boot's voltage and
  paint the whole screen in **3.26 ms** (5× faster than one core), stable.
  `COHERENCY_FEATURES=0`: the GPU does not see the CPU caches, so reading an
  iOS surface requires cleaning it first (3.8 ms, one core). The render
  target's "preload" copy gives `DATA_INVALID_FAULT`; Mesa does not use
  preload on Midgard (it copies with a fragment shader). Copying CPU-drawn
  frames with the GPU does not pay off: real acceleration goes through shaders
  (a triangle first) and, in the long run, through translating what
  CoreAnimation/Metal ask for.
- **0232/0233: first 3D drawing, a triangle with a shader** (user photo). A
  tiler job (JS1) stores the triangle in the polygon list (32-word header,
  48-word body) and a fragment job (JS0) clears the screen and runs a Midgard
  shader from a hand-assembled bundle (`tools/herolte-midgard-shader.py`). All
  in 16 ms. In 0232 nothing was visible because Midgard's fixed alpha test
  stayed at NEVER; with ALWAYS (0233) the triangle appears. It comes out
  almost black (`02020202`): the shader writes r0 as fp32, and the fp16
  constants 1.0 read as ~0.008. Next: textures → GPU scaling (iOS at 720p).
- **0234: first texture, GPU scaling** (`herogpu=9`, user photo). A 180x320
  image is drawn as a full-screen quad with bilinear filtering: the GPU
  enlarges it 8× to 1440x2560. No vertex shader, like Mesa's preload: a
  varying with unnormalised texel coordinates. A 4-bundle shader assembled by
  hand (ld_vary, imov to r28, texture, writeout). The pixels read match their
  texels, and at a quad edge the filter blend appears. **3.26 ms with all
  12 cores** (34 ms with one). Next: have iOS draw at 720x1280 and the GPU
  scale each frame to the screen.
- **0235: iOS on screen through the GPU** (`sweetfb_scale=1
  sweetfb_gpu=1`). Each iOS frame is the texture of the 0234 quad: ~4.4 ms per
  frame including the cache clean, no faults. Smoother, but the bottleneck is
  CoreAnimation drawing on the CPU (3-11 fps depending on the screen).
  960x1706 is 320 points @3x, narrower than any iOS 16 iPhone: the interface
  breaks. 1125x2001 (0236) does not work either: UIKit picks the status bar by
  pixel width and notch.
- **0237:** like syncmodz/ios-s9, the ADT describes a whole iPhone XR
  (`--scale2`: 828x1792 @2x, subtype 1792). The GPU draws it at full height
  with black bars at the sides; touch is normalised over that strip. Untested.
- **0238 (from ios-s9):** UI and render threads go to the Mongoose (cpus 4-7)
  instead of the A53s, and AppleKeyStore answers wrap/unwrap (securityd
  retried endlessly and every call went to the log). Tested: smoother, AKS log
  from 1600 to 19 lines. The XR leaves black bars and Control Centre without
  blur (black background: the blur is Metal).
- **0239: HeroGPU, stage 1 of full acceleration.** IOKit service so iOS
  processes can use the Mali (GetParam with Panfrost's numbers,
  CreateBO/FreeBO/MapBO, Submit). Self-test on the phone: `GPU_ID 0x880
  rev 0x2000 shaders 0xff0f`, a WRITE_VALUE from a user buffer at VA
  0x40000000 → **OK in 115 µs**. Next: Mesa Panfrost built for iOS with a
  libdrm on HeroGPU (like Bergamota with freedreno), then Chlorophyll's Metal
  layer.
- **0240-0242: iOS programs on the GPU.** "Drop" zone in USERDATA
  (`tools/herolte-drop.py` from TWRP, the kernel installs it in
  `/private/var/herolte/` when the root goes read-write; launchd runs
  `autorun`). 0242 fixes `pmap_sync_page_attributes_phys`, which truncated
  physical addresses above 4 GiB (panic in MapBO). Tested with `herogpu-test`
  from iOS: Panfrost parameters, WRITE_VALUE → OK in 358 µs and a 64x64
  FRAGMENT clear → **4096/4096 pixels OK in 197 µs**.
- **Stage 2 (`gpu/mesa`, `mesa-ios` workflow):** Mesa 25.0.7 Panfrost
  (Gallium + Midgard compiler) inside OSMesa, built for iOS, with a libdrm
  that translates Panfrost ioctls to HeroGPU. `osmesa-test` draws a triangle
  with OpenGL and measures fps; the result is in the kernel log.
- **First OpenGL on the Mali from iOS.** `GL_RENDERER = Mali-T880
  (Panfrost)`, GL 2.1. Two fixes were needed: 0243 configures the GPU like
  Linux for a T880 r2p0 (`SHADER_CONFIG.LS_ALLOW_ATTR_TYPES`, tiler clock gate,
  JM throttle), and libdrm returns the real tiler heap size to Mesa (32 MiB,
  not the 128 requested: the tiler was writing over other buffers →
  DATA_INVALID_FAULT 0x58). Result: no faults, red centre `0xff0000ff`, blue
  background, 8192 triangle pixels exact; **256x256 at 159 fps** with
  `glFinish` on every frame. Next: Chlorophyll's Metal layer on top of this
  Panfrost, for CoreAnimation.
- `sweetfb_scale=1` (0222) shows the image striped and duplicated (the
  960x1706 surfaces have a different format): it stays off.
- Pending: ADT `/product` node from the IPSW; root (UFS).

## 2026-10-31: usable GPU acceleration

- Internal iPhone 8 resolution (750x1334 @2x, `mkadt_herolte.py --iphone8`),
  scaled by the GPU to the panel. Smoothness improves a lot.
- Boot args: `sweetfb_native=1 sweetfb_scale=1 sweetfb_lw=750 sweetfb_lh=1334
  sweetfb_gpu=1 herogpu_mhz=650 herocpu_mhz=2600 herosb=1`.
- Measured: Mongoose 2598 MHz at 1075 mV, GPU 650 MHz. Idle 7-22 % of 800 %
  CPU.
- `hero-run` moves `BTAudioHALPlugin` out of `HAL/`: `launchd` and
  `mediaserverd` stop using CPU. The tip is from ios-s9.
- Wallpaper: still image from SpringBoard (`herosb.c`, `herosb=1`). There are
  no PosterBoard providers, the gallery stays empty.
- Disabled service list: `tools/herolte-disabled.list`, copied as
  `disabled.list` to the drop zone. With 41 services SpringBoard did not draw:
  some service among the other 13 is needed, unidentified.
- Gestures: with `home-button-type` 2 the red bar appears. With 1 there is no
  bar, but no gestures either. Forcing `_UIStatusBarVisualProvider_Phone` in
  SpringBoard makes it close; `gestures.off` in the drop zone leaves those
  hooks off.
- `JOB_READ_FAULT` (0x42): after it not a single kernel-memory job runs;
  neither a hard reset nor powering off the G3D domain cures it. Not seen since
  the resolution change, in a few tests. Cause unknown.
- Missing: thermal limit, audio, Wi-Fi.

## Screen at a real 60 Hz (0296-0297)

The bootloader leaves DECON_F's vclk on the 26 MHz oscillator (`MUX_DISP_PLL`,
CMU_DISP0 +0x200, bit 12 at 0): 363 cycles per line, 35.8 ms per frame, a TE
every three, 20 Hz, even if iOS drew 40-50 fps. With the vclk on DISP_PLL
(62.5 MHz): 14.88 ms per frame, 16.74 ms period (59.7 Hz), measured with the
line counter (DECON +0x8c). Unrelated: eclk, bus clocks, MULTI_PKT_CNT. The
horizontal tearing remains: a single frame in memory, rewritten while DECON
reads it.

## Sound in iOS (0300-0303)

The I2S is in reset until `CON_RSTCLR` (+0x00 bit 31); without it a write
hangs a core. MOD: OPCLK from PCLK, CDCLK from input, slave. `heroaudio=3`:
`/dev/hakios-audio` before mediaserverd starts and HakiOS's AudioServerPlugIn
plug-in (`gpu/hakios-audio`, MIT) in
`/System/Library/Audio/Plug-Ins/HAL/HakiosAudio.driver`. The kernel feeds the
FIFO by hand, on a timer. Tested: ringtone and keyboard through the speaker,
volume bar.

- **Extensions, GPU and Wi-Fi (2026-11-01):** the kernel now answers AMFI's
  query `0x60` (idea from the JM21 kernel): iOS goes from 1 to 516 plug-ins and
  widgets and wallpapers appear. The hang that followed was our own bug:
  user-pool L3 table number 176 fell on GPU level 0 (`0x8ffc0000`), about
  350 MB of buffers, and no reset fixed it; `0307` gives the pool its block at
  `0x8fc00000`. Wi-Fi: with Samsung's order and timings the PCIe link comes up
  on the first try, `14e4:4415`, ChipCommon `0x17094359`. Firmware and driver
  still missing. Pending: `CalendarWidgetExtension` uses 2 cores for about
  7 minutes after every boot and launchd retries `AegirPoster`.
- **Wi-Fi scans (0308-0311, 2026-11-02):** `bsd/dev/herolte_wifi.c` loads the
  phone's firmware (from VENDOR, in the drop zone, outside the repository) into
  the TCM like brcmfmac and starts it: RTE 9.96.17 on BCM43596 C0. msgbuf
  queues in host RAM (`0x8f000000`, 1 MB), ioctls through the control queue:
  `cur_etheraddr`, `ver`, CLM, `WLC_UP`, `event_msgs` and `escan`; the first
  scan saw 11 networks on 2.4 and 5 GHz. `0310` grows the io_map to 64 MB.
  Missing: associating with WPA2, the data path and the interface for iOS.
- **WPA2 (0312-0313):** with `sup_wpa=1` the firmware answers -23
  (BCME_UNSUPPORTED): Samsung's firmware does not include a supplicant (Android
  uses wpa_supplicant). In 0312 it associates and the link comes up, but the AP
  kicks it every ~5 s with reason 15 (4-way handshake timeout), 33 s without
  keys. `0313` does the handshake in the kernel like wpa_supplicant: buffers in
  the rx ring, a flow ring to the AP, our RSN element through `wpaie`, PMK via
  PBKDF2, PTK, MIC, AES unwrap of the GTK and keys via `wsec_key`; then a
  broadcast DHCP DISCOVER to test both keys. SHA-1/HMAC/PBKDF2/AES written in
  the file (the kernel only has SHA-256), verified in a Python transcript
  against hashlib and IEEE/RFC 3394, and again on the phone at boot.
- **📶 Wi-Fi connected with WPA2 (0313, run 41519331439, kernel
  `8c2f42a5…acaf`, log `wifi-0313`):** `crypto check: PBKDF2 ok, AES key
  unwrap ok`, PMK in 18 ms, `wpaie 0`, flow ring 2 open, handshake 1/4→2/4 and
  3/4→4/4 (GTK index 1, 16 bytes), `keys: pairwise 0, group 0`, **`CONNECTED
  with WPA2 in 1649 ms`** (-46 dBm) and **`DHCP OFFER: 192.168.1.25 from
  192.168.1.1`** sent to broadcast: both keys work; 3 of 3 frames sent. The
  Wi-Fi test BOOTs (0310-0313) used a line without `heroaudio=3` (that is why
  there was no sound); daily BOOT `xnu-boot-0313-daily` = daily line +
  `herowifi=1`, without `herotwrp`. Missing: always drain the rings (thread),
  `en0` and Apple80211 for iOS.
- `0314` (en0 for iOS): the apollo layers (xnu 0128-0135, from HackiOS,
  APSL 2.0) for the same xnu-8796 and iOS 16.7.16: `sweet_net.c` (en0 with the
  interface KPI), `sweet_sta.c`, `sweet_apple80211.c` (wifid's requests),
  `SweetWLAN.cpp` and `IONetworkStack` (`SweetNetworkStack.cpp`, with the IOKit
  daemon substitute; `herowifiquiet=0` removes it). `herolte_wifi.c` is the link
  and the station below it: service thread (1-5 ms), scans and joins requested
  by wifid, en0 output through a queue, the ADT address (`mac-address-wifi0`)
  set in the firmware with `cur_etheraddr`, `network.txt` as a fixed network.
  en0 is created in `bsdinit_task` before launchd.
- **🌐 Internet over Wi-Fi in iOS (0314, run 41525337235, kernel
  `1bb58e29…4649`, log `wifi-0314`):** en0 created before launchd,
  `SweetNetworkStack: opened by configd; busy state 0`, the station connects by
  itself to the fixed network (1727 ms) and `en0's link (the BCM4359) is up`;
  configd reads SSID/BSSID/AUTH_TYPE; **`en0 so far 9391 frames sent, 11076
  received (15154960 bytes)`**. Safari tries to load apple.com (blinks
  white/black: drawing, not network). No Wi-Fi icon: **wifid is never
  launched** (no wifid request): its job has `_LimitLoadToDeviceTree = ("wlan",
  "marconi-wifi")` and the ADT had no `wlan` (apollo, boot 53).
  `mkadt_herolte.py` adds `/arm-io/wlan`; BOOT `xnu-boot-0314-wlan` = the daily
  one with that node, not yet tested.
- **With wlan (log `wifi-0314w`):** wifid starts and talks (CARD_CAPABILITIES,
  POWER, RSSI_BOUNDS, scans; Wi-Fi icon). Safari blinks: WebContent is launched
  56 times and dies with `sig 11, pc 0x0`, `lr` outside the dyld cache;
  symbolicated: `WebCore::Document::resolveStyle` → CSS selector JIT code that
  jumps to 0. Heat: `CalendarWidgetExtension` at 200 % for several minutes and
  `xpcproxy` relaunching WebContent; the kernel idles at 5-6 %. The daily boot
  line + `herowifi=1` went over 607 characters and cut off `sweetsample=-`.
- `0315`: `mmap(MAP_JIT)` refused (`herojit=1` allows it), as for an app
  without dynamic-codesigning; Wi-Fi on by default (`herowifi=0` turns it off)
  and as soon as `wifi/fw.bin` exists (before, a fixed 45 s);
  `CalendarWidgetExtension` does not start (like `AegirPoster`); `WLC_SET_PM`
  2 on connect; the chip thread sleeps 20 ms when idle. BOOT: the daily line
  without `herowifi=1`.
- **0315 on the phone (log `boot-0315`):** Wi-Fi 1 s after the files are there,
  connects in 1.6 s. `HEROLTE JIT: com.apple.WebKit asks for JIT memory:
  refused`: WebContent no longer crashes in a loop (5 launches, not 56) and
  gets to draw, but the page is **black**; 2 of 5 die with `sig 5` in
  `_WebContentServiceInitializer` → JavaScriptCore. Refusing
  `CalendarWidgetExtension` was worse: SpringBoard, Maps and Game Center
  widgets at 150-390 % asking for it (all 800-1300 %). `0316` lets it start
  again.
- **Safari black and missing wallpapers: the CPU cache.** In `hakios-gl`
  (eagl.c) a "shared" image (the texture is the IOSurface's memory) that
  another process draws with the CPU was never synchronised:
  `my_glBindTexture` and the frame-start loop skip shared ones ("a GPU that has
  the memory shows what is there"), and the Mali is not coherent
  (`COHERENCY_FEATURES=0`): it reads stale RAM. Every frame said `0 textures
  refilled`. Now `shared_picture_fresh()` cleans the IOSurface cache (HeroGPU's
  SyncBO) when its seed changes and every 30 frames. Untested.
- **0316 + hakios-gl with cache cleaning (log `boot-0316`):** the cleans happen
  (20 logged), but it is the same: the original iOS 16 wallpaper black (some
  wallpapers do work) and Safari black. iOS wallpapers arrive as **ASTC 4x4**
  (`0x93b0`, 750x1334, 1004672 bytes): the T880 accepts them without error and
  they come out black. `herodrm` now hides the ASTC bits from Panfrost in
  `TEXTURE_FEATURES0` (20-23; `HERO_ASTC=1` leaves them) and Mesa decodes them
  on the CPU when uploading. Safari: the IOSurface-creation log cuts off at the
  first 64 of the boot and selectors are logged once for all, so it is not
  known what WebKit asks for; `0317` logs the first 160 WebKit/Safari calls
  separately with their answer. Also: `SWEET Sandbox: com.apple.WebKit.Ne
  privilege 10001 denied`.
- **0317 (log `boot-0317`):** `texture features 0xfffe003f: ASTC hidden` (but
  that boot had no ASTC uploads). WebKit's IOSurface calls: creates surfaces
  without error (sel 0), ports (35), sel 20/44/9; WebKit's GPU process draws
  the pages into 10-bit surfaces **`'w30r'` (750x1024) and `'b3a8'`**, and
  backboardd never makes a texture of any "displayed" 10-bit format (only 8-bit
  BGRA/RGBA): CoreAnimation over our OpenGL ES does not show them → black.
  Cause: `/product artwork-display-gamut = "P3"` (iPhone X).
  `mkadt_herolte.py` sets `"sRGB"`; BOOT `xnu-boot-0317-srgb` = 0317 with that
  ADT, untested.
- **With the sRGB ADT (logs `boot-0317s`, `boot-0317s2`):** PosterBoard
  switches to `'BGRA'` surfaces (before `'b3a8'`), but WebKit's GPU process
  stays on `'b3a8'` (23) and `'w30r'` (5); Safari and the original wallpaper
  are still black. Disassembly of `WebCore::screenSupportsExtendedColor`: it
  uses what the UI process passes and otherwise `MGGetBoolAnswer` with the
  obfuscated key `Aixt/MEN2O2B7f+8m4TxUA`: the P3 answer is still in
  MobileGestalt's cache. `hero-run` deletes
  `SystemGroup/*/Library/Caches/com.apple.MobileGestalt.plist` once
  (`mgcache.gone`); it takes effect from the next boot.

## Ideas from the S9 (Scion, 2026-11-06)

Scion (HakiOS fork, Galaxy S9) shows the image without copying it (`fb_zc`,
its PR 160): backboardd's screen surface comes from a contiguous pool below
4 GiB and the display IDMA points at it on the next refresh; scaling is done
by the display hardware (VGF0). Also: `fb_ca_hz=120` (CoreAnimation at 120 Hz)
was its biggest gain, and the GPU cache clean skips the pool pages (two 11 MB
pages less per frame). Its wallpapers are not documented.

For the 8890 (Samsung kernel `drivers/video/fbdev/exynos/decon_8890`, GPL;
local copy in `C:\Users\amanc\herolte\ref`, outside the repo):
- IDMA channels: G0 `0x13951000`, G1 `0x13952000`, VG0 `0x13953000`,
  VG1 `0x13954000` (DISP0); G2/G3/VGR0/VGR1 `0x13e01000-0x13e04000` (DISP1).
  VG/VGR scale (`VG_H_RATIO` 0x44, `VG_V_RATIO` 0x48).
- Read address: `VG_BASE_ADDR_Y(n)` = 0x74 + 4n, shadow at 0xb74; size in
  `VG_SRC_SIZE` 0x10 / `VG_IMG_SIZE` 0x18; `VG_PINGPONG_UPDATE` 0x1c.
- DECON_F: `WIN_CONTROL(w)` = 0x130 + 0x20w, channel in bits 14:12 (CHMAP);
  `SHADOW_REG_UPDATE_REQ` 0x60.
- **0320 (log `boot-0320`):** S-Boot uses window 0 → channel **G1**
  (`0x13952000`): `IN_CON 0xff800000`, `SRC_SIZE 0xa0005a0`,
  `BASE_ADDR_Y(0) = 0xe2a00000`, same shadow. G1 does not scale.
- **0321-0323 + herosb/hero-run (2026-11-06, untested):** from Scion/S9+
  (`danstronics/ios-s9plus-exynos`): 0321 UI threads from an A53 to a Mongoose
  as soon as one is free (its `sched_slow_secondaries`); 0322 double buffering
  on G1 (second buffer `0x91000000`, `herofb2=0` turns it off); 0323 no timer
  coalescing (`sweetfb_tcoal=1` leaves it) and `IOMFBDisplayRefresh` 120 Hz
  (`sweetfb_cahz`); herosb raises SpringBoard's `CAFrameRateRange`s to 60
  (`fps.off`); hero-run moves widgets and heavy daemons to `PRIO_DARWIN_BG`
  (`widgets.fg`); CPU at 2288 MHz. CollectionsPoster now dies with SIGSEGV
  (`far` = end of page) without a message: still to symbolicate.
- **0323 on the phone (log `boot-0323`, "works very well"):** `HEROLTE FB2:
  two buffers` with flips alternating, `timer coalescing off; CoreAnimation
  told 120 Hz`, Mongoose at 2288 MHz, herosb raises the fps caps. No jetsam
  deaths (RAM is not the limit today).
- **Original wallpaper (Clownfish):** the plist is fine and the `.ca` files
  exist; `Background.HEIC` (1.4 MB) decodes (hero-run: `UIImage {460, 604}`).
  CollectionsPoster no longer dies in 0323, but it only creates a 1x1 surface
  and no wallpaper-sized texture reaches backboardd. The 0320 SIGSEGV was in
  malloc inside
  `-[WKLegacyWallpaperBundleLoader _loadAllValidWallpaperBundlesFromLegacyLocation]`
  → `wk_colorWithHexString` (intermittent). Next: samples of
  `sweetsample=CollectionsPoste,PosterBoard` (BOOT `0323s`).
- Symbolicated crashes (boot-0323, `tools/herolte-dsc-sym.py`): Siri
  TTS/Kona/MacinTalk exception at PlugInKit start (relaunched in a loop);
  MusicWidgets `strlen(NULL)` in `-[MPMediaLibrary _MediaLibrary_coreLibrary]`;
  PassbookWidgets Swift assertion in FinanceKitUI; assetsd/mediaserverd
  uncaught exception in dispatch.
- **0324-0325 (log `boot-0325`):** XNU CPU limit (30 % of one core) for
  processes with "Widge" in the name, and out go the voice synthesizers that
  aborted in a loop: idle CPU from 225-290 % to 29-34 % of 800 %,
  CalendarWidgetExtension from 199 % to ~58 %, 0 TTS crashes (before 54).
- **🧠 ~3 GiB of RAM (0326-0329, 2026-11-07, "great"):** port of
  Scion/danstronics' `1512-sparse-ram-banks` plus four S7-specific fixes, where
  the extra banks are *below* the boot bank: (1) no `kprintf` inside
  `arm_vm_init` (the UART is mapped only in `serial_init`: silent hang at
  stage 7); (2) `pmap_object` by page index, not `pa - gPhysBase` (negative:
  `vm_page_insert_internal ... past object bounds`); (3) out go the zones
  S-Boot gives on the Linux cmdline and not in the DTB (`ess_setup=0x91200000`,
  `sec_tima_log=0x200000@0x92e02000`, `sec_avc_log`, `auto_summary_log`; TWRP
  `/proc/cmdline`); (4) each bank's VA congruent with its PA
  (`ARM64_GRANULE_ALLOW_BLOCK`): the shim pages in 4 KiB and `topOfKernelData`
  was 4 KiB from a 16 KiB page, the sub-tables of a page never merged and
  pmap_destroy's `tt_entry_free` assert failed. Banks:
  `tools/herolte-adt-ram-banks.py` (3058 MiB).
- iOS surfaces are in bank 2 (`0x880000000`): the IDMA is 32-bit, so they
  cannot be shown directly. Plan: our own double buffer below 4 GiB (free
  window `0x90000000-0xb0000000`), the Mali draws into the back one and
  `VG_BASE_ADDR_Y` is changed during blanking. No tearing and no waiting for
  the 1.9 ms hole. Then scale with the display hardware on a VG channel.

- **0330-0331 (2026-11-07, logs `boot-0330`/`boot-0331`):** idle: with the
  screen off (Power) for 3 s the Mongoose cluster returns to the bootloader's
  frequency and voltage (MNGS_PLL M=336 P=3 S=2 = 728 MHz, `vdd_mngs 0x3c` =
  675 mV, dividers and EMA saved before raising it) and back to 2288 MHz on
  wake; vsync at 5 Hz with the screen black. It works (`Mongoose to 728 MHz
  (screen off)` / `to 2288 MHz`). The MAX77854 TEMP stayed fixed at 28.0 C
  (Android writes it): the thermal limit uses the four TMUs
  (`0x10060000`/`4000`/`8000`/`c000`, no clocks of their own; TRIMINFO bits
  7:0 code at 25 C, 15:8 at 85 C; CURRENT_TEMP 0x40 bits 7:0): 31 C at boot,
  45 C peak; with 80 C (`herohot`) it drops to 728 MHz, returns below 70 C.
- **Apps:** `herolte-drop.py app=FILE.ipa|DIR.app` + hero-run (`/Applications`
  and LaunchServices). It refuses encrypted binaries (FairPlay, App Store:
  ipatool's IPA was) and arm64e-only ones.
- **Black blur (App Library, Today, Control Centre), paused:** the hakios-gl
  census shows ds8/vrd/vrb/vcm are drawn with our programs and only 61 "edr"
  and 66 "lub" (full screen) remain undrawn. Traced frame (`gltrace_at` from
  `gl.args`): each box is built separately as a grey rectangle (program 78,
  0.7256) and pasted with program 0 (no CoreAnimation shader), texture
  coordinates in pixels, and after that draw the framebuffer cannot be read.
  The trace now says which function each program-less draw is (hakios-gl
  a743004): the next step if this is resumed.

## 2026-11-12: reinstall and original wallpaper

- **Reinstall from HyperOS** (BOOT and EFS backup on the PC): new 4-part root
  (`e3cc2519…47c5`), drop with the 0333 libraries, BOOT `0331r`. The first
  boots froze at ~3 min: `hero-run` launches the LaunchServices migrator at
  60 s and `_LSPrivateRebuildApplicationDatabasesForSystemApps`; `lsd` at
  125-130 % and SpringBoard waiting for it. Cut short, `database2.done` is
  not written and the rebuild starts again on every boot. With BOOT `0325`
  and without touching the phone it finished (`database rebuilt: 1`, 515
  plug-ins, the child exits 0) and killed ~29 extensions at once (the black
  wallpaper for a moment). Afterwards, `0331r` boots normally. Pending in
  `hero-run`: mark the rebuild done as soon as it returns and do not kill the
  child at 300 s.
- **Original wallpaper:** `CollectionsPoster` does draw it (`420f` surfaces of
  512x512 from the HEIC, `L008` masks, BGRA of 1105x1160). In backboardd it
  arrives through `-texImageIOSurface` as a format-less surface of 1105x1160
  (4448 bytes per row) that the kernel could not wire to the client's memory
  (`not wired, copied`). The hakios-gl census (`c9741a6`, log `boot-c974`)
  shows it **all zero** (1281800 of 1281800 pixels): the copy is taken before
  the client draws. `0332` wires only the pixel pages (the rounded size can go
  past the end of what the client reserved) and, if read-write fails, tries
  read-only; it logs both results.
- **Black wallpaper gallery:** the 400x400 thumbnails (also format-less,
  copied) **do have content**: ~40-60 % zero pixels, opacity in byte 3 (RGBA),
  reasonable colour means. The gallery's black comes from further on (drawing
  or filters), not from the copy.
- **0332 on the phone (log `boot-0332`, kernel `a0cec9c`):** the wallpaper now
  arrives as 1380x1812 (5536 bytes per row) and the kernel **does** wire it to
  the client's memory, but read-only (`read-write 0x2, read 0x0`: the client
  memory is read-only); the small icons are wired too. The census is still
  **zero** (2500560 of 2500560): the memory itself is empty when backboardd
  uses it, it is not the copy. It is still not visible on screen. Next
  suspicion: the 512x512 `420f` tiles that `CollectionsPoster` decodes (HEIC
  through VideoToolbox, no hardware HEVC decoder on this phone) come out
  empty; a census of those tiles inside `CollectionsPoster` (libheroapp) is
  missing.
- **Cause of the original wallpaper (log `boot-heic`, libheroapp
  `21943b5`+):** inside `CollectionsPoster`, the fish `Background.HEIC` opens
  fine with ImageIO (`public.heic`, 1380x1812) but drawn into a bitmap gives
  **0 of 2500560 pixels** different from zero: HEIC/HEVC decoding comes out
  empty with no error (there is no hardware HEVC decoder and ImageIO does not
  fall back to a software one). The kernel (0332) and hakios-gl are no longer
  the problem. Possible fix: convert the wallpaper HEICs to PNG when building
  the root (`sips` in the private `ios-root` workflow, rewriting the `.ca`
  references), or a software HEIC decoder (libheif/libde265) inside libheroapp
  for all of iOS (Photos and apps too).

## 2026-11-12 (night): smoothness is the CPU, not the GPU

- **Measured (log `boot-heic`, `boot-prof` with `HERO_PROF=1`):** with motion
  the Mali is busy 22-29 % of the time; backboardd takes 18-20 ms of CPU per
  frame (~30 GPU jobs per frame, ~1100 per second) and SpringBoard uses
  120-160 %. The backboardd profiler: `mach_msg2_trap` 32.7 % and
  `surface_changed` 12.5 %; Mesa as a whole 13.9 %.
- **0333 (kernel):** `herolte_gpu_submit()` waited for every job by spinning
  in `delay(10)`; now, after 4 polls, it sleeps in 50 us steps
  (`herogpu_sleep_us=N`; 0 = as before). Only for client jobs (`hg_run_nap`);
  presentation and boot tests keep spinning. **hakios-gl:**
  `surface_changed()` adds one eighth of the rows per frame, rotating (a change
  is visible in 8 frames), instead of the whole surface. Commit `8c57e53`,
  BOOT `boot-0333.img` (recipe from `0331r`: loader taken from its BOOT,
  `herolte-banks2.adt`, line from `payload-0331r.bin`; reproduces `0331r` byte
  for byte).
- **0333 on the phone (log `boot-0333`, little motion):** backboardd CPU per
  displayed frame from ~88 ms (4 windows with >=15 fps in `boot-prof`) to
  ~60 ms (1 window). Small sample: repeat with the same usage. At idle
  `mach_msg2_trap` is still ~33 % of samples: what remains seems to be the
  kernel's screen copy (`avg_copy_us` 3-5.5 ms per frame, ~17 % of a core at
  30 fps). Next: present without a copy (like Scion's `fb_zc`) and reduce the
  ~30 jobs per frame.
- Final drop with hakios-gl `8c57e53` and without `HERO_PROF`; BOOT `0333`.
  Phone off.

## 2026-11-13: sleeping presentation and PNG wallpapers

- **0334:** each frame's scaling job (`sweetfb_gpu=1`, 3-5 ms) is also waited
  for sleeping (`hgp_draw_locked` from `AppleCLCD::present()` in the work loop,
  with only `hg_mtx`); `herogpu_sleep_present=0` spins as before. **On the
  phone (BOOT `0334`, drop `6684c12`):** the user finds it smoother and **it
  heats less** than with 0331r/0332.
- **HEIC wallpapers as PNG:** `tools/herolte-wallpaper-png.sh` (macOS, `sips`)
  converts every `.HEIC` in `/Library/Wallpaper` to PNG with the same name; the
  `ios-root` workflow runs it and publishes `walls.tar.gz` (the 375w-812h ones,
  with `walls/list`). `hero-run` puts them over the HEICs from the drop
  (`walls/N`, `walls/list`), without reflashing the root. The workflow moved to
  `macos-15` (`macos-14` no longer exists: the first attempt was cancelled
  instantly).
- Scion (S9, Exynos 9810) has hardware H.264/HEVC decoding with the MFC v10
  (`drivers/media/mfc/hakios.exynos_mfc.c`, APSL) and copy-free display
  (`fb_zc`, pool below 4 GiB in `hakios.exynos_dpu.c`): candidates for the S7
  (8890: MFC of the same family; 32-bit IDMA like the 9810).
- **🐟 Original iOS 16 wallpaper on screen (2026-11-14):** `walls.tar.gz` from
  release `ios-root-16.7.16-43472966859` (16 PNGs, fish and WWDC 2022), padded
  to widths that are multiples of 8 px (`tools/herolte-png-pad8.py`) and
  installed by `hero-run` (log `boot-walls8`: `15 put`; census in
  CollectionsPoster `public.png`, 2507808 of 2507808 pixels with colour).
  backboardd's crash when opening the gallery (SIGSEGV in QuartzCore's memmove,
  5128192-byte image) came from `hero-run`'s `ask_for_old_wallpaper()`
  (SBSUIWallpaperSetImages with the fish): off unless `oldwallpaper.on`
  (`54b4a00`). No crash now.
- **Wallpaper gallery:** still black/white thumbnails. Weather and Astronomy
  draw with Metal. `drawViewHierarchyInRect:afterScreenUpdates:` instead of
  `renderInContext` for PosterBoard's previews (`b988536`, `preview.cpu` goes
  back) changed nothing visible; it does not crash. Pending: see whether the
  thumbnails go through the filters/blur (the black of the blurs) or through
  poster surfaces.
- **Control Centre blur: works** (2026-11-14, the user sees it blurred).
  Traces `boot-blur`, `boot-cc*`: functions 61 (`edr`) and 66 (`lub`) are not
  the blur: they appear in every frame (final screen adjustment, neutral
  values: `edr` [inf 1], `lub` [0.05 1 1]) and not drawing them changes
  nothing. `gltrace_draws=N` now triggers at N or more (`c6165d1`).
- **Profile with 0334 (logs `boot-prof2`, `boot-prof3`):** max fps 44.4
  (before 38.6); `surface_changed` 0.9 % (before 12.5 %); GPU 23-33 %.
  `mach_msg2_trap` is still ~36 % of backboardd's samples. HeroGPU calls over
  5 s with motion (`de36f17`): submit ~4700-5200 (1.65 s wall, almost all
  sleeping), syncbo 150-175 (180-260 ms: cache clean, ~1.3 ms each), create
  ~50-120 (35-46 ms), map ~50-110 (14-18 ms): ~0.1 core in total; the rest of
  the kernel time is not HeroGPU (IOSurface, IOMobileFramebuffer,
  CoreAnimation messages). Presentation costs `avg_copy_us` ~5 ms per frame
  (GPU scaling + `dc cvac` of 4 MB) and holds `hg_mtx` meanwhile: backboardd's
  jobs wait. Next: copy-free display with hardware scaling (DECON_F's VG,
  backboardd surfaces in a pool below 4 GiB), like Scion's `fb_zc`.

## 2026-11-14: hardware scaling (VGR0)

- **0335 (log `boot-0335`, read-only):** at 30 s DISP1 is on
  (`status 0x3000f`), VGR0 (`0x13e03000`) stopped (ratio 0x100000, IRQ 0x36)
  and its SysMMU (`0x13e30000`) disabled and locked (`ctrl 0x3`). DECON_F:
  `RESOURCE_OCCUPANCY_INFO_1 0x100000`, `RESOURCE_SEL_1 0x33033333` (VGR0's
  nibble different).
- **0336 (log `boot-0336`):** at 40 s, SysMMU to `0` (bypass), VGR0 programmed
  like `vpp_reg_8890.c` (750x1334 → 1440x2560, ratios 0x85555/0x85666,
  `vpp_coef.h` coefficients) reading a test image at `0x92000000`, and window
  0 to channel 5 for 8 s. VGR0: `enable 0x4` (OP_STATUS), `irq 0x10001`
  (**FRAMEDONE**, no read error and no deadlock); DECON continued at 60 Hz
  afterwards (11 frames in 200 ms). Nobody looked at the screen during the
  test. **Afterwards the Apple logo stayed forever**, with iOS running behind
  it: the test coincided with backboardd's FB2 flips; flip 5 (to FB2) was not
  taken, `hfb_give_up` saw the shadow already on FB and did not rewrite `0x74`,
  and when it returned G1 took that pending flip: it showed the old FB2 frame
  while the GPU drew into FB.
- **0337 (`753a4d6`):** `hfb_give_up` always points G1 at FB; the test runs 3 s into the bus thread (before any presentation, and not if flips have already started) and logs DECON state, pending interrupts, resource occupancy and a frame measurement with VGR0 and again with G1.
- **0337 on the phone (log `boot-0337`):** the user saw the test image (four colours, full screen) and then iOS booted normally. With window 0 on VGR0 the panel received a frame every 83.7 ms (75.5 ms reading it, `pend` with FIFO bit 8): VGR0 on the 26 MHz oscillator. Back on G1, 60 Hz.
- **0338 (`dbe14cd`, BOOT `boot-0338b.img`):** iOS frames go through VGR0. The Mali draws the frame 1:1 (750x1334, 768 pixels per row) into FB or FB2 and VGR0 scales it to the panel, with the same two buffers and flips (base/pingpong/shadow registers same as G1). Window 0 returns to G1 on FB when the CPU writes the panel (backup copy, fade on power-off) and returns to VGR0 on a later GPU frame (at most once per second); read error or untaken flip: G1 forever. Clocks: the user muxes `ACLK_DISP1_0_400_USER`/`ACLK_DISP1_1_400_USER` of CMU_DISP1 (`0x13F00000` +0x200/+0x204, bit 12; Linux `clk-exynos8890.c`) go from the oscillator to `gout_top_aclk_disp1_*_400` of CMU_TOP (`herovgrclk=0` leaves them). The first time the panel frames are measured: fewer than 10 in 200 ms, it returns to G1 forever. `herovgr=0` leaves scaling on the GPU; the colour test asks for `herovgrtest=1`. **On the phone: "smoother"** (2026-11-14); log missing.

## 2026-11-14 (night): vibration and first step of the video decoder

- **0339-0341: vibration motor.** From the phone's own device tree (TWRP `/proc/device-tree`, copy in `priv\dt-twrp`): `/haptic` pwm_id 1, period 37950 ns, duty 32500 ns, reg2 0x82, regulator `VDD_MOT_3.3V` = LDO34 of the S2MPS16; `pwm@136c0000`, TOUT1 on gpd0-5 function 2; PWM clocks in CMU_PERIC0 (+0x800 bit 8, +0x844 bit 0). The haptic block of the MAX77854 (0x66, on the battery gauge bus, which now has a lock) like Scion's MAX77705 (S9). `/dev/hakios-haptic` receives the Actuator samples from the audio plug-in. 0339: S-Boot leaves PWM prescaler 0 at 0x41 (15 steps per period) and the motor was rejected; 0341 sets it to 0 (987 steps of 26 MHz). **The motor vibrates** (half-second test at boot, felt). `herohaptic=0` without motor, `herohaptictest=0` without the test.
- **iOS does not use it yet.** `mkadt_herolte.py` adds `/product/haptics` (closed-loop 1, supports-3rd-party-haptics 1, from the IPSW 16.7.16 DeviceTree.d22ap); BOOT `0341` with `priv\herolte-banks3.adt`. `hero-run` clears the MobileGestalt cache when the drop's `mgcache.token` changes. MobileGestalt answers `DeviceSupportsClosedLoopHaptics = true`, but `AudioServicesPlaySystemSound(4095)` (`haptics.probe` probe in hero-run) never starts the Actuator I/O in mediaserverd. Diagnosis in progress: `hero-oslog` (live logd logging with LoggingSupport, as a hero-run test) and a CoreHaptics test with its errors. Scion runs `sound_test springboard route` first.
- **0340: MFC (read-only probe).** `mfc0@152E0000` (ip_ver 0xe, 400 MHz, SPI 302), `pd-mfc` domain PMU 0x105c4180, two SysMMUs (0x15200000, 0x15220000). At boot the domain is **on** (`status 0x3000f`) and `ACLK_MFC_600` enabled (`enable 0x1`). The firmware `mfc_fw.bin` (778268 bytes) is in the VENDOR partition (copy in `priv\fw`). Reference: Scion's `hakios.exynos_mfc.c` (MFC v10, 9810) and its VideoToolbox decoder (`mfc_decoder.c`).
- Drop: `priv\drop-20261114` (gl.env without `HERO_PROF`, `mgcache.token`, `haptics.probe`).

## 2026-11-15: Note FE work on the S7 (0342-0344)

- **0342:** the kernel patches from the Galaxy Note FE port (egemengunel/ios-a5xelte, branch `gracerlte`, 76abd2e; the same Exynos 8890, which started from this port in 0331) merged three-way onto 0332-0341, in a single patch. Out: 0400 (Note FE panel address) and 0402 (that chip's ASV voltages). Conflicts: the gauge bus carries the motor (0339) and the charger (0406/0411) under a lock; `hg_run()` waits for the GPU interrupt (0415) or sleeps (0333). Work tree: `merge-notefe2` (outside the repo), base taken from the 0341 CI buildtree.
- **0343:** brightness floor 64/255 (`herobrightmin`): auto-brightness, with no light sensor, asked for 1 and the screen went black (boot-0342).
- **0344:** on the S7 the GPU interrupt wait (`herogpuirq`) and the call counter (`notefe_uc`) are off by default: boot-0342 averaged 19.5 fps against 31.4. No `herogov` on the boot line; `herocap=coreduetd:20` stays.
- **Front camera: works** (S5K4E6; same S2MPB02 LDO5/6/7/13 rails and gpc0-4/gpc1-1/gpk0-2 pins as the Note FE, verified in the phone's tree). `hero-run` does the Note FE boot sequence with `cam.level=8` (`kern.notefe_cam=7`, restarts mediaserverd, MobileGestalt); `gpu/camera` = libnotefecam.dylib, loaded by libheroapp with `cam.media=1`.
- **Bluetooth: works** (lists devices). The S7 module is **Semco** ("BCM4359C0 Grace SWB-B90S" after VENDOR's `bcm4359C0_semco.hcd` patch, in the drop as `bt-murata.hcd`). It took: `bluetoothd` out of `heronoexec`, its job with another label in `launchd.plist` (drop with an absolute destination; launchd keeps its own disabled list) and the ADT node `/arm-io/bluetooth` (`bluetooth,n88`) + `/arm-io/isp` (`priv\herolte-banks4.adt`). BOOT `boot-0344b.img`.
- **Touch needs to boot from TWRP:** rebooting from iOS, the APM SRAM has no firmware (Linux/TWRP leaves it), the APM does not answer and the touch panel has no power ("no supply").

## 2026-11-15: iOS 18 on the S7? Measured

- **iOS 18.7.8 shared cache (iPhone XR, arm64e), `tools/dsc-lse-scan.py` via `dsc-scan.yml`:** 609 M instructions in `__text`; **463,816 LSE atomics** (iOS 16.7.16 arm64: 990 in 375 M, none in libobjc/CoreFoundation/Foundation/UIKitCore/QuartzCore), 93,674 LDAPR/LDAPUR, **19.6 M PAC operations** to rewrite (plus 9.2 M in HINT space, NOPs on ARMv8.0). `objc_retain`, `objc_release`, `swift_retain`, `swift_release`, `os_unfair_lock_lock` have 1 LSE each; `pthread_mutex_lock` 2.
- **Emulation cost on the S7 (0345 = v80emu from branch v80emu-test, `tools/ios/v80stress.c`, log `boot-0345`):** native LL/SC 13 ns; emulated LDADDAL **1364 ns (105x)**; emulated LDAPR 1696 ns; an emulated PAC ~1.4 us. Semantics: 31,302 checks without failures; 8 threads x 20,000 mixed atomics exact. 4 failures in the `si_addr` of page-fault signals (the emulator reports another address).
- **Conclusion:** emulating `retain`/`release` through traps (millions per second) is unviable; PAC and LDAPR are rewritten 4 bytes by 4 (Bergamota's Renegade; LDAPR -> LDAR); hot LSEs would need the cache rewritten with jumps to separate routines (cold ones can stay on traps, counting sites with `kern.v80emu`). Plus kernel xnu-11215 with all drivers ported (branch `herolte-ios18`). Big and with no guarantee of being usable; the Edge 30 (ARMv8.2, native LSE) avoids the LSE part.

## 2026-11-15 (afternoon): iOS 18 on the S7, going ahead anyway

- **User decision:** continue with iOS 18 on the S7 (20 fps is enough; Wi-Fi/BT may be missing).
- **Kernel xnu-11215 (branch `herolte-ios18`):** `50fef0c` fixes the build (9162: MPIDR_CORETYPE_* in A5XELTE.h, UBSan verifier skipped for HEROLTE; 9079/9084/9095 without what Bergamota already brings). It compiles everything; linking was missing: `b266564` (9163) gives stubs to sweet_early_*/sweet_reboot_note_panic and removes SweetAdreno for A5XELTE. Build of b266564 in CI, no result yet.
- **iOS 18.7.8 cache (`tools/dsc-tramp-space.py`, log `logs/dsc-tramp-space.txt`):** 463,816 LSE (ldadd64al 165k, ldadd64 151k, ldadd32* 99k, cas ~37k, casp ~870, swp ~6k). Free padding (zeros) between images: 7.8 MiB in 3836 holes; inside the segments: 0. With 64-byte routines 117,762 fit (48 B: 148,562); the rest stays on traps. The hot images must be located first (libobjc, libswiftCore, libsystem_*, libdispatch, CoreFoundation, Foundation, UIKitCore, QuartzCore); most sites are in Recon3D, WebCore, AppleCV3D, libusd, VectorKit. Other classes: LDAPR 93,670, FP16 22,574, FCMA 2,455, SHA3/512 848, FJCVTZS 474, RCpc with offset 4.
- **`tools/ios18/v80strip.py`:** LDAPR/LDAPUR #0/STLUR #0 -> LDAR/STLR in place; each LSE -> B to its own LDXR/STXR routine (temporary registers saved under the red zone, NZCV preserved, CASP writes back if the comparison fails), LDAPUR/STLUR with offset -> LDUR+DMB ISHLD / DMB ISH+STUR. `ios-tools` (9a00099) builds `v80stress-r`: 44 rewritten sites, disassembly reviewed (capstone), no LSE/RCpc left.
- **Next:** test `v80stress-r` on the phone with iOS 16 (semantics and ns per atomic); v80strip cache mode prioritising hot images; iOS 18 root with Renegade (`ref/bergamota/tools/renegade`) + v80strip.
- **Kernel xnu-11215 on the S7 (2026-11-15, branch `herolte-ios18`, iOS 16 root still on USERDATA):** BOOT 18k1/18k2 (`ed5bc42`): only marks 1-7 (the A5 console was deliberately turned off in `arm_vm_init`). **9165** keeps the early console alive: alias of the screen in TTBR1 after the low globals (with 4 KiB pages, `VM_MIN_KERNEL_ADDRESS` + one block falls in another L1 entry without a table; 18k3) and marks 21-29 inside `arm_vm_init`. 18k4 (`baf6902`): passes all of `arm_vm_init` and `kprintf` (mark 20) and panics when starting the secondaries: `cpu_common.c:855 cpu_signal == SIGPdisabled (0x8)`: the IRQ window of 0208 in `SweetCPU::initCPU` took its own SGI before 11215's `processor_cpu_reinit()`. 18k5 (`cpus=1`, log `boot-18k5`): UFS and root mounted, audio (the beep), Wi-Fi connected (WPA2), touch, battery, GPU, APM; `init` stays in `herolte_wifi_early()` without `en0` (single core). **9166** removes that window: 18k6 (`36bc7e8`, 8 cores) reaches launchd, and the iOS 16 launchd exits: `initproc exited -- exit reason namespace 7 subcode 0x1: could not set up inheritance port` (libxpc; the 16 userland does not work with the 18 kernel, as expected). v80emu was already in the 11215 series (`9157-0400`). Next: the iOS 18 root (`ios18-root` workflow) on USERDATA (the user approved deleting USERDATA).
- **`v80stress-r` on the S7 (iOS 16, BOOT 0345, log `logs/boot-0345-v80r.txt`): ALL OK, 31,448 checks, 0 failures** (the 4 `si_addr` failures of the emulation disappear: the routine fails in user space with the real address). **LDADDAL per routine 19 ns** against 14 ns for native LL/SC and 1364 ns per trap; LDAPR -> LDAR 6 ns. The v80strip routines solve the cost of iOS 18's atomics.
- `90612e8`: shorter routines (old value directly in Rt when possible: LDADDAL w8,w9,[x10] = 9 words) and `tools/ios18/v80strip_cache.py` (whole cache, by priority: runtime and UI first; the rest to v80emu; page hashes recomputed). Plan on 18.7.8 in `dsc-scan`.
- **iOS 18 root on USERDATA (2026-11-16/17, built in WSL, BOOT 18k12/18k13):** launchd, boot tasks and FIPS pass; SpringBoard and backboardd start and the screen turns on. Fixes along the way: duplicate pads in `v80strip_cache` (two routines at the same address: launchd died in `os_unfair_lock_unowned_abort`; `7b219ef` merges them and verifies each routine), SHA-256 constants in corecrypto's `__text` taken by atomics (`d0da131`, capstone 5 as a neighbour test). backboardd died with SIGILL on FP16 (the Exynos 8890 has no FEAT_FP16): `5568864` rewrites FP16 arithmetic as FP32 routines (`tools/ios18/fp16.py`, tested against unicorn with `test_fp16.py`). 18k13 stayed the same (`fmov h1, #imm` in QuartzCore): the prefilter's scalar masks never matched. `b044d8f` fixes them and uses WebGPU's `__text` (no initialisers or +load, only runs with a Metal device) as space: in cache 22H352 every tier-0 site gets a routine (3401 FP16, 16216 atomics; before, 886 FP16 from CoreGraphics and 510 atomics from libobjc were missing).
- **iOS 18.7.8 BOOTS to SpringBoard on the S7 (2026-11-17, BOOT 18k12 + root `b044d8f`, user photos):** home screen (rotated horizontal), Control Centre (Wi-Fi marked on, battery 99 %), Settings and About: "iPadOS Version 18.7.8", "Model Name iPhone X", Capacity/Available "Zero KB", Songs/Videos/Photos "Loading...". This boot left no new log (the one read was identical to 18k13). Still to polish: OS name (iPadOS) and model in MobileGestalt, disk capacity, real Wi-Fi/BT in iOS 18, performance, the 22 RenderBox FP16s without a slot.
- **iOS 18 heat (boot-18k15, `sweettop`): 1100-1400 % of 800 % CPU.** Widgets (Calendar, Stocks, Weather, WorldClock, HealthBalance...) at ~200 % each, kernel_task 150-210 %, backboardd up to 424 % (CPU composition), launchd relaunching every 10 s what heronoexec denies (~40 attempts of analyticsd/homed/cloudd/ReportCrash/searchd in 7 min). The 11215 series only reached 0316: without 0330/0331 there was no heat limit (Mongoose fixed at 2288 MHz). **Fixes:** `ca49e8b`/`5cdcfda`/`cdcb785` (branch `herolte-ios18`) port 0317-0325 and 0330-0341 as 9171-9190 (without RAM banks 0326-0329, nor 0332/0343/0344); 9175 returns `false` (bool in 11215); 9178 limits every name with "Wid". Kernel CI run 44157236108 (0 LSE). `c3fe5eb` (branch `herolte`): in 22* builds `herolte-tune-ios-root.sh` removes 31 jobs from launchd.plist (herolte-disabled.list + heronoexec + spaceattributiond/wifip2pd).
- **Mali on iOS 18:** the OpenGLES function table (`-getMacroContextPrivate`) of iOS 18 is identical to 16.5's (457/457 entries), so `libhakiosgl` (eagl.c + Mesa) should work unchanged; `ca_hooks.c`'s hooks (16.7 addresses) refuse by themselves on 18. The iOS 16 drop package carried 16's `/System/Library/xpc/launchd.plist` (copy in `priv/drop-ios16-onphone`); one was written for iOS 18 without launchd.plist, hero-run, libheroapp or camera, with `wallpaper.png` (Clownfish). BOOT 18k16g = kernel cdcb785 + `herogl=1 herosb=1`, drop active, without `serial=3 -enable_kprintf_spam`; 18k16 = the same without GL and with `herodrop=0` (fallback).
- **18k16g/18k17g (2026-11-17):** SoC 37-38 °C with 0330/0331 (before it burned); widgets ~60 %, kernel_task ~70 %. With 9175 (UI to fast cores) there were SIGSEGVs in libobjc/malloc of SpringBoard, runningboardd, dasd, geod, searchpartyd (two at almost the same address: over-releases); with `sweetfast=0` (18k17g) only 1 SIGSEGV remains, from backboardd (garbage pc from QuartzCore +0x2203c8 through dispatch, when opening Control Centre). `herosb` wallpaper visible (Clownfish). **Mali is not used on iOS 18:** `CA::WindowServer::AccelServer::renderer()` (0x18476d7c4) only creates Metal (`new_metal_context`, 0x18489631c); without a Metal device it returns NULL. The GLES renderer remains (`GLESContext::GLESContext(void*)` 0x1848f968c; backend table 0x1ef98d348 = gles_new_context 0x184928e38 (info type 3 = EAGLContext), metal_new_context, sw_new_context), but the server never asks for it; `CA_ENABLE_OGL` is read with getenv and discarded. Plan: hook in libhakiosgl that, without Metal, sets up GLESContext + Renderer in AccelServer (+0x400 context, +0x408 Renderer of 0x68 bytes) as the Metal path does. Local symbols in `/root/cacheorig/dyld_shared_cache_arm64e.symbols` (WSL, `/root/syms-QuartzCore.txt`).
- **18k17h (2026-11-17): first boot with the Mali on iOS 18.** `ca_server_hook.c` (`509dbd4`, from Bergamota) installed the two hooks and set up the GLES renderer; interface with blur, backboardd 120-220 % (before 250-400), frames of ~27 ms, SoC up to 50 °C. Faults: red veil on the lock screen and half-filled Control Centre shapes (iOS 18's CA functions changed numbers). `ffa76f2`: `ca_hooks.c` with the 22H352 GLESContext vtable (0x1ef986be0, slots 0x3d8/0x3e8 = GLContext::function_supported/function_uniform) and the 22H352 numbers in `eagl.c` (c4p 22, ds8 29, vrd 39, vrb 40, sb3 42, vcm 48; name table 0x1e7311c60). Pending: wifid 150-190 % and findmylocated ~100 % all the time (iOS 16 idle: 45-200 % of 800 % in total; iOS 18: 1100-1400 %). BOOT 18k18g = 18k17g without herocap and with `sweetsample=wifid,findmylocated`.
- **18k19/18k20 (2026-11-17): iOS 18 colours good.** The census (`glcensus=1`) showed `vcm` (48) drawn 1466 times as an image (the red veil) and no numbers delivered: the hooks were in the GLContext vtable (0x1ef986be0), which the GLESContext constructor replaces with its own (`__ZTVN2CA3OGL11GLESContextE` 0x1ef984ea8, same slots 0x3d8/0x3e8). `0dd0e5a` passes the CA context to eagl.c when creating it; `0ac1f0d` hooks the correct vtable and uses the 22H352 function names. 18k20: lock screen and Control Centre good (user: "all that is 10/10"). backboardd ~23 % CPU; frames of 18-45 ms (2-18 ms waiting for the GPU, the rest CPU); SoC up to 54 °C. Remaining usage: widgets ~200 % between them all (NewsToday2 is not caught by the cap), searchpartyd ~70 %, launchd ~49 %, mobileassetd ~33 %. `3e1cbc4`/`6fba12f`: also out cryptexd, passd, findmylocated, nehelper, searchpartyd, mobileassetd, osanalyticshelper, PerfPowerServices. Settings icons still do not load (no crash or iconservicesagent error in the log; they were already missing before the Mali).
- **18k21/18k22 (2026-11-17/18):** 9192 (`d58b00f`, branch `herolte-ios18`) with the screen off removes cores 4-7 from the recommended set (`sched_perfcontrol_update_recommended_cores(0x0f)`): log "screen off: only the A53s run", SoC 43 -> 38 °C; the user: "it does not heat as much". 9191 puts libheroapp (software CoreImage) into iconservicesagent: it entered, but Settings icons are still empty. The census points at `c4p` (22): it receives its matrix (5x4, colour to mask) but eagl.c does not draw it because there is no texture in unit 0 (~700 times). Screen: on power-off the fade is written by the CPU and the kernel moves window from VGR0 to G1 and back on wake: the shutdown animation looks broken and the lock wallpaper cut; BOOT 18k23g tests `herovgr=0`. Panel fps in motion: ~15 average (iOS 16 on 0345: 10.6), 30 max on both. The wallpaper gallery (PosterBoard) is still empty (it needs Metal, as on iOS 16).
- **18k23-18k25 (2026-11-18):** black wallpaper due to root HFS+ corruption (no journal: every forced reboot to TWRP left the block map behind; "BlockMarkFreeInternal() trying to free unallocated blocks", drop without wallpaper.png, error 5). `2aafd7a`: the root is formatted with `mkfs.hfsplus -s -J`, the attribute is turned off for the Renegade steps and `tools/ios18/hfs-journal.py on` turns it on at the end; on the phone "hfs: Initializing the journal", root "journaled". The first boot of every new root rebuilds the LaunchServices database (lsd ~86-100 % for minutes). The wallpaper gallery has been white since 18k21: libheroapp in PosterBoard and in the poster extensions; `d30481f` gives it `heroapp.off` (the kernel does not delete files from the drop). 18k25: text as solid blocks after 3 min: eagl.c's table of 256 IOSurfaces filled up ("more textures with IOSurfaces than there is room for"); `68b1156`: 4096 with a name index. Stable state (18k25): 13 fps average in motion, backboardd frame 25 ms with 3.4 ms GPU (Mali 6 % busy): CPU limit; SpringBoard 91 %, backboardd 70 %, chronod 52 %.
- **18k26-18k29 (2026-11-18/19):** wallpaper gallery with thumbnails again (18k29, with mobileassetd back: `37507f5`). 9193 (`c6786c6`): per-minute v80emu report: at most ~33,000 traps/s for two minutes (almost all audiomxd in libBNNS/MIL), the rest <4,000/s: emulation is not the bottleneck (~4 % of one core). Without 9175 (`3aec31f`) and with `sweetfast` by default (UI to the Mongoose): without the SIGSEGV wave; backboardd frame 22 ms (GPU 4.5 ms). With `herovgr=0` kernel_task rose from ~20 to ~52 % (per-frame GPU scaling); 9194 (`d972dd2`) blanks the screen immediately on power-off (the fade mixed G1's old buffer) to return to VGR0, and the widget cap also takes "Today" (NewsToday2). Crash loops that remain: KaleidoscopePoster (SIGSEGV x12), MauiAUSP/SiriAUSP (abort x23).
- **18k30/18k31 (2026-11-19):** the user: "quite a bit better" with VGR0 back (9194) and the UI on the Mongoose, but it burns "especially when I want to turn it off": on the S7 `PEHaltRestart(kPEHaltCPU)` returned without doing anything and `halt_all_cpus()` spun in `while (1)` with the screen black. 9195 (`d66a6b2`): real power-off by lowering PS_HOLD (PMU +0x330c bit 8, like Samsung's exynos-reboot.c), reboot with SWRESET, log before, PMU mapped at boot, and WFI instead of the loop. Measured pending in 18k30: backboardd sent 10,481 jobs to the GPU in 5 s (~2000/s) and the submit calls cost 2.8 s of CPU in those 5 s (~265 us each, HeroGPU): the next thing for smoothness and heat. Space: deleted old `dl` artifacts, CI logs, `/root/cachemod` and `/root/wslk` (+15 GB on C:).
- **18k32-18k37 (2026-11-19/20): real heat.** The user burned a finger: the TMU reading was badly decoded (9-bit TRIMINFO: code at 25 °C in 8:0, at 85 °C from bit 9; CURRENT_TEMP at +0x40, 8:0), the SoC was at ~117 °C real. 9197 (`e437bc3`, branch `herolte-ios18`, CI 44634907571): 9-bit reading and steps: 70 °C -> 1976 MHz, 80 °C -> 728 MHz, 90 °C -> A53 only, 105 °C x3 readings -> power-off; leaves each step 8 °C below. BOOT 18k37 verified (peak 78 °C, dropped to 1976 MHz at 70). Out networkserviceproxy (~180 %) and the update daemons (`f6e5f90`). Wallpapers: the Collections converted to PNG as on iOS 16 (heic2png); iOS 18's default wallpaper (MercuryPoster) is Metal-only and stays black.
- **Metal M1/M1b (2026-11-20, `docs/herolte-metal.md`):** Scion's AIR frontend + ios-b1lte fixes + `gpu/mesa/air-herolte.py` (`7c49803`, `ad32a4a`). boot-18k39: libhakiosair opened "Mali-T880 (Panfrost)" and compiled `post` for Midgard. boot-18k40: **`fluidity::sdf` compiled and drew on the T880** (exit 0), the first MercuryPoster pipeline on the GPU; `post`/`fluidity`/`tori` fell into `air_metal_test` (fixed shapes: texture3d, 256-byte buffer, 3 attributes), not into the compiler; `shippou::one::compute` (~73K NIR instructions) kept the compiler at 199 % for several minutes without finishing. M2: `gpu/mesa/hero-metal-test.c` (`cd962ea`) builds each pipeline from what its functions declare. The WSL disk `Ubuntu` (`E:\WSL`, Metal bench in `/root/metal`, root in `/root/ios18`) has not been connected since 2026-11-20.
- **Metal M2 (2026-11-20, boot-18k41..45, `docs/herolte-metal.md`):** `hero_metal_test` (`cd962ea`, `9a04b3d`, `e0acc3d`) on the T880: all of MercuryPoster's render pipelines compile (0.01-2.7 s) and draw (1-6 ms). At first no pixel changed: `postVertex`'s constant `quadVertices[6]` array went to scratch without its initial value (all vertices at one point; fix `a3e0fa3`); then the colours came out wrong because Midgard reads the output as 32-bit and the shaders write `half4` (`e0acc3d`). **18k45: `postVertex` + `postFragment` draw the whole image with plausible colours** (gradient; RGBA32Float and RGBA8 match). `fluidity` and `pro24` draw; `fluidity::sdf` and `tori` need their real data (M3). `pro24`: bicubic as linear. `shippou::one::compute`: no `b2i8` (lowered inside Midgard) but >90 s in Midgard's register allocator (~73K NIR instructions). The Metal bench is in the WSL `Ubuntu-24.04` (`/root/metal`, with the corpus); only the iOS 18 root was in `E:\WSL`.
- **Metal M3 (2026-11-21, BOOT 18k46 = xnu `5f3c6f2` with 9198; userland `eca3381`):** `MTLCreateSystemDefaultDevice()` returns "Mali-T880 (Panfrost) (Hakios)" on the S7. The kernel names `HeroMetal.bundle` in HeroGPU's `IOAcceleratorES`; hero-run installs it in `/System/Library/Extensions`; the plug-in (a `_MTLDevice` subclass: with NSObject Metal did not call it, boot-18k46) gives a device only to processes in `/private/var/herolte/metal.allow` and loads Scion's driver there (Panfrost version of ios-b1lte). `hero_mtl_test` through real Metal: MercuryPoster library, `post` pipeline, two complete command buffers (3 and 1 ms), pixels identical to `hero_metal_test`'s. backboardd/SpringBoard still use OpenGL. Next: M4, MercuryPoster with its `CAMetalLayer` (drawables over IOSurface).
- **Metal M4 (2026-11-21, BOOT 18k46, userland `5fda253`..`33aa84d`):** Metal drawables over IOSurfaces through HeroGPU's SurfaceBO (`gpu/metal/metal-herolte.py`), 4096/4096 identical pixels in IOSurface and `CAMetalLayer` (boot-18k48). With `MercuryPosterExtension` in `metal.allow`, iOS 18's wallpaper (fluidity style) draws on the T880: first only the pink gradient (18k49), then with both passes a blue gradient (18k50, user photo). Fixes: unallocated textures read zeros; loss of ~430 4 KB BOs every 5 s (`setBytes` + autorelease without a pool on the poster thread; blank widgets and stutters) fixed in 18k53 (0 new BOs, pool 505/512 reused); the shape was missing because the SDF uniforms' `bool` (8-bit load_ubo) was misread on Midgard and G stayed 0 (`33aa84d`, untested). Pending: function constants (`isPhone`=0) and ~14.5 ms of synchronous submit per frame.
- **iOS 26, P0 (2026-11-22, `docs/herolte-ios26.md`):** kernel `xnu-12377.121.6` (the same commit as ios-b1lte) with KDK 26.5 25F71 (darwin-xnu-build with `MACOS_VERSION=26.5`, runner `macos-26` with Xcode 26.x). IPSW chosen: **iPhone 11 (iPhone12,1) 23G90**, iOS 26.6.2. Its cache and the 16 Pro Max's are the same code (828,714 against 829,081 LSE), so a newer model gains nothing. Against iOS 18: 1.8x atomics, LDAPR 133k, FP16 25.5k and FCMA 25k (10x, new). Measured with `dsc-tramp-space.py` (logs `logs/ios26-23G90-*-dsc-tramp.txt`). Deleted from the PC: the decrypted DMGs from the 22H352 IPSW (11.8 GB) and the 16 Pro Max cache.
- **iOS 26 on the S7 (2026-11-22, branch `herolte-ios26`):** kernel xnu-12377.121.6 built in CI (`macos-26`, run 45051390067, `5a06746`) with Bergamota's series + our 197 patches (3-way merge) + 9199/9200. 26k1: panic `Unsupported memory configuration` (12377 enables ARM_LARGE_MEMORY through `ARM64_LARGE_MEMORY`; 9200 turns it off). iOS 26.6.2 root (23G90, iPhone12,1) with Renegade + v80strip in WSL, on USERDATA (`priv/ios26/root26.img.gz.part*`). **26k2: launchd, backboardd and SpringBoard run**, the screen and touch work; stuck on the logo because `imagent` at ~1100 % (26k3 removes it with `heronoexec`). 26k3: SpringBoard SIGILL on a RenderBox FP16 with no routine (tier 2) -> launchd restarts it; RenderBox moves to tier 0 in `v80strip_cache.py`. Pending: 1380 CoreGraphics FP16s without a slot (no space at ±128 MiB) and libobjc's atomics emulated by the kernel (millions of traps).
- **iOS 26: backboardd on OpenGL ES (2026-11-23, boot 26k7d, BOOT 26k7 + drop zone):** `ca_server_hook26.c` (9edb20a) patches `AccelServer::renderer()`/`new_metal_context()` and QuartzCore sets up its own `GLESContext` over our EAGL (Mesa Panfrost, Mali-T880): `window server renderer #1: GLESContext`, Control Centre's blur draws, much smoother according to the user. What the kernel injects is `/private/var/herolte/lib/libheroeagl.dylib` and it has to be the artifact's **`libhakiosgl.dylib`** (26k7b/26k7c did not test it for that reason). Drawing faults remain: overlapping/ghost rows when scrolling in Settings, magenta triangles, widgets "Waiting...", empty Control Centre modules; 2 QuartzCore shaders do not compile (`gl_FragData[0] = s0;`, `s0' undeclared`) and Panfrost rejects an IOSurface with 3008 bytes per row. `ca_hooks.c` does not recognise 23G90: in this cache `__ZTVN2CA3OGL11GLESContextE` = 0x1ee982ab0, `function_supported` (0x18415dd6c, same as in 18: number in ctx+0x10 -> +0x10) at slot 0x438; `function_uniform` not located yet (no symbol). iOS 26 function numbers (name table 0x1e61f9890): c4p 22, ds8 29, vrd 39, vrb 41, sb3 45, vcm 52.
- **iOS 26: backboardd on Metal, stuck in the Midgard compiler (2026-11-23, boots 26k7j/26k7k):** with `backboardd` in `metal.allow`, QuartzCore opens the T880 through HeroMetal and asks for the first pipeline (`B2L fc: fragment function A2Xghfc`, its main shader, ~75,000 NIR instructions according to ios-b1lte); `hero_prof` (26k7k): the CPU is in `libhakiosair` (`pan_compute_liveness`, `midgard_opt_copy_prop`, `midgard_schedule_program`), nothing draws in 150 s and the watchdog kills backboardd. The second backboardd chose Metal again: `kern.boottime` moves when the time is set (dd2ea7c uses `kern.bootsessionuuid`). On the PC (`gpu/mesa/hero-midcomp.c`, WSL `/root/metal/mesa/build-pan`, release), `fixed_frag_lph_cph` (106,432 NIR instructions, 12,517 blocks, the unspecialised uber shader): more than 15 min with Mesa as is (mir_ra spills one node per round, and each round redoes liveness and a dense interference matrix of ~17,000² words, ~1.1 GB); with 64 spills per round (air-herolte 21) 75 s: NIR 0.7 s, MIR 12.4 s, scheduler 18.8 s, RA 40.7 s in 24 rounds, **but RA fails in the LDST class** (`ERROR: Failed to choose spill node`): the 4 sources of a load/store go to r26/r27 and some AIR instruction asks for more than fits. Also `demote` and `load_point_coord` were not emitted by Midgard (air-herolte 23-24). Mesa shader cache enabled (build-mesa.sh). backboardd returns to OpenGL ES (metal.allow without it) until RA is fixed on the PC.
- **Midgard compiles QuartzCore's uber shaders (2026-11-23, 59bd644, on the PC):** the LDST failure came from scratch memory: the frontend puts every `alloca` in scratch and the shader stores 8-bit flags in bytes 0..83 at constant offsets (336 stores), all with an r26/r27 operand. air-herolte 26 turns them into variables (then SSA): 1221 of 1983 accesses. Also: RA first tries a colouring in program order (25), and only the special classes (LDST, texture) spill in batches (21; work-class batches bring more LDST conflicts and hit the 1000-round limit). `fixed_frag_lph_cph`/`cpf`: ~25 s each on x86, 16 registers, no failure; the 173 QuartzCore functions the frontend accepts compile (the remaining 16 use `air.imageblock`, Apple GPU only). Next boot: Metal with `MESA_SHADER_CACHE_DIR=/private/var/mobile/Library/Caches/herolte-mesa`, `MESA_DISK_CACHE_SINGLE_FILE=1` (gl.env), watchdog 600 s.
- **Boots 26k7m/26k7n (2026-11-23):** the OpenGL ES fallback already works (`kern.bootsessionuuid`), but the phone's A2Xghfc was still in `mir_ra` at 600 s. 26k7n sent it to the log (air-herolte 27, `HERO_DUMP_MODULES=A2Xghfc`; 89,616 bytes, `extract-b2lmod.py` from ios-b1lte): on the PC 30,352 NIR instructions, 3346 blocks, RA failed in the texture class at 105 s. 31b023d: LCRA with per-node lists instead of an n² matrix (28), liveness in reverse-order passes (29), live-node list in the interference (30), special batches of 4 (21): A2Xghfc in 49 s, 16 registers, no failure; the 173 functions still compile. On the phone, each RA round cost ~7 s with the matrix (26k7n, ~10,600 nodes).

- **iOS 16 root built on Linux (2026-12-07, branch `herolte`, SM-G930F `G930FXXU8EVG3`):** 20 GiB HFSX root built locally on Fedora 45 from the iPhone X 16.7.16 IPSW (20H392), without the private repository or macOS: upstream apfs-fuse (LZBITMAP), `herolte-3g.adt`, payload with `sweetfb_gpu=1` (a 600-byte line; the field is 607 and the howto's was 614), four 5.9 GB parts. USERDATA `sda18` with `herolte-flash-root.py` (64 MiB chunks with SHA-256 readback: 188 written, 132 zero), BOOT `sda5` with the loader and the payload. **First boot ~7 min** (the LaunchServices rebuild by `hero-run`/`lsd`; leave it alone), and afterwards lock/unlock, Settings shows **iPhone X, iOS 16.7.16 and 32 GB**, the Home button is detected and **Wi-Fi connects**. Locking is hard work: sometimes it does not lock on the first press, but it locks and unlocks. The BCM4359 blobs in this firmware are in the SYSTEM partition, `/vendor/etc/wifi/bcmdhd_sta.bin_c0` and `nvram_net.txt_c0` (VENDOR does not have them). Reproducible guide: `docs/herolte-linux-howto.md` (commit 88d3bad).

- **Wi-Fi measured on the S7 (2026-12-07, `herolte`, iPhone X 16.7.16):** LAN download from Safari against a server on the PC (same network; PC on 5 GHz Wi-Fi 6, 1.9 Gbit/s PHY, 30 Gbit/s loopback): `testfile.bin` of 200 MB in 143.7 s = **11.7 Mbit/s** (~1.46 MB/s). `ss` saw 94 lost segments and `cwnd` falling to 1, RTT 34 ms. speedtest.net gave 3 Mbit/s with the phone hot. The ceiling is the kernel's Wi-Fi stack (BCM4359, no aggregation/block-ack in sight), not the local network or the PC. It is enough to browse.

- **iSH and test media on the S7 (2026-12-07, `herolte`, iPhone X 16.7.16, Linux root):** `iSH.ipa` (4.2 MB, plain arm64, Alpine) was packed with `herolte-drop.py app=`; package 1796644844 (139 entries, 29,622,344 B) was written and verified on the phone. On boot, the log (`work/logs/boot2.txt`) shows `HEROLTE DROP: package 1796644844: 139 entries written, 0 failed` and `hero-run: app iSH.app: put in /Applications`; but **`LSRegisterURL` returned -1 and `registerApplication` 0** on that boot and `hero-run` removed `lsdb3.gone` so that **the next boot** rebuilds the LaunchServices database. That is: the app is installed even though the icon has not appeared yet; one more clean boot is needed, and it must not be interrupted. The icon lands on the last page or in the App Library; Settings → General → Storage is the reliable check.
- **Test media:** `repo/media/` has three AAC 44.1 kHz stereo tracks (CC0/public domain, transcoded from Wikimedia Commons Ogg files) and four JPEG photos (Unsplash through Lorem Picsum), with `index.html` and licences in `media/README.md`. `tools/serve-test-media.sh` serves them over the LAN to Safari (the reliable way to test the speaker and the display, because Music and Photos do not import loose files). They also go in the drop: package **1796646896**, **34,136,064 B**, written and verified, and they stay in `/private/var/herolte/media/`. They were not copied into DCIM or into `Music.app`'s database; those databases (`Photos.sqlite`, `MediaLibrary.sqlite`) are iOS-specific and do not import by themselves.

## 2026-12-08: media fixes, on-device installer, one-flash ZIP, Wiki

- **Audio "error" in Safari was the server, not the decoder.** All three
  `.m4a` were valid AAC-LC 44.1 kHz stereo (15 s, 30.4 s, 182.3 s), but
  `tools/serve-test-media.sh` used `python3 -m http.server`, whose
  `SimpleHTTPRequestHandler` does not answer `Range`. iOS Safari probes with
  `Range: bytes=0-1`, receives `200`, and shows the player's error state. The
  replacement `tools/serve_media.py` answers `206 Partial Content`, sets
  `audio/mp4`, `audio/mpeg`, `audio/wav` and `image/jpeg`, keeps HTTP/1.1
  alive, refuses directory listings and path traversal. Verified on the PC:
  `curl -sI -H 'Range: bytes=0-1023' .../01-true-feelings.m4a` returns
  `206`, `Content-Range: bytes 0-1023/262799`, `Content-Type: audio/mp4`;
  the WAV returns `200`, the gallery and viewer pages return `200`.
- **Tracks re-encoded to the port's rate.** `HakiosAudio.driver` advertises
  48 kHz; the pack was 44.1 kHz. All tracks are now 48 kHz stereo AAC-LC
  with `-movflags +faststart` (verified `moov` at offset 32, before `mdat`),
  plus MP3 fallbacks, plus a generated 5 s 440 Hz PCM WAV tone
  (`00-speaker-test.wav`) that needs no decoder.
- **Photo crash.** The four JPEGs were progressive 1600x1200/1200x1600.
  They are now baseline (non-progressive) sRGB JPEGs, EXIF stripped, at most
  1400 px on the long side, with 700 px thumbnails in `photos/thumbs/`.
  The gallery links to `viewer.html?p=...` instead of opening the raw `.jpg`
  as an image document, uses the thumbnails with width/height, `loading=lazy`
  and `decoding=async`. Verified on the PC with ImageMagick:
  `Interlace: None` for all eight files; sizes 143-261 KiB for the full
  photos and 46-63 KiB for the thumbnails (before: 0.7-1.2 MiB progressive).
- **On-device IPA installer.** `installer/hero-installer.c` is a root daemon
  on `127.0.0.1:8081`; it reads a multipart upload, unzips with zlib (there is
  no unzip binary on iOS), requires exactly one `Payload/*.app`, checks every
  Mach-O is plain arm64 and not FairPlay-encrypted, copies it to
  `/Applications`, registers with `LSRegisterURL` plus a mobile
  `registerApplication:`, and sets `lsdb3.gone` for a next-boot rebuild if
  registration fails. `installer/hero-autorun.c` starts it and then becomes
  `hero-run`. There is no AMFI bypass: it relies on the port's
  `cs_enforcement_disable=1`, exactly like the drop path. The
  `mesa-ios` workflow builds both through `gpu/eagl/build-eagl.sh`; the
  binaries were not built or run on the phone in this session.
- **One-flash TWRP ZIP.** `tools/build-twrp-zip.py` runs
  `tools/build-drop.py`, checks the gzip stream and the BOOT/drop hashes,
  fills `twrp/update-binary.in`, writes a ZIP64 archive and reads every
  payload member back. The phone script checks the device and partitions,
  remounts `/data` read-only if the ZIP is on internal storage, verifies the
  gzip CRC, writes USERDATA (root), BOOT and the drop zone, reads all three
  back against SHA-256 and reboots to iOS. The builder and its template are
  committed; the generated ZIP is not.
- **PC validation of the ZIP.** A test ZIP was built with
  `--allow-missing-installer` from the local parts, BOOT and mesa artifact:
  the builder reported the expected 20 GiB image and 22,257,680-byte BOOT,
  and re-read every payload member successfully (see the final report for
  the exact sizes). It was not flashed: the phone was unreachable
  (192.168.2.63 did not answer ping and lockdownd 62078 was closed).
- **GitHub Wiki** created through the repository's Wiki remote
  (`ios-herolte.wiki.git`) with Home, Installation, On-Device Installer,
  Test Media, Troubleshooting, Limitations and Building pages plus a sidebar.
- **Not verified on the phone in this session:** audio playback after the
  48 kHz/faststart change, photo opening in Safari after the baseline
  conversion, Safari speed, the installer, and the ZIP flash. These are
  PC-side checks and code paths until a boot log says otherwise.

### 2026-12-08, later: TWRP and device checks found two real bugs

The phone was in TWRP after all (adb `recovery`, TWRP 3.7.0_9-1, `herolte`),
so the phone-side script was run on the device itself with the real TWRP
busybox/toybox, a small gzip payload and `/tmp` files in place of the
partitions. That immediately found two bugs that no PC test could have caught:

1. **TWRP's `gzip` is toybox and has no `-t`.** The pre-write CRC check
   `... | gzip -t` failed with `gzip: Unknown option t` and stopped the flash
   before anything was written. Fixed by decompressing to `/dev/null`
   (`gzip -dc >/dev/null`), which is the portable CRC check; the write below
   checks the same stream again.
2. **TWRP's `/sbin/sh` does 32-bit `$(( ))` arithmetic.** 26,990,346,240 and
   21,474,836,480 wrap modulo 2^32, so the drop-zone block was computed as
   264,191 instead of 6,555,647 (it would have landed inside the iOS root),
   the "USERDATA is at least 24 GiB" test degenerated to `>= 0`, and
   `$((ROOT_SIZE / 1048576))` became 0, which would have read back nothing
   and failed with a bogus checksum error. Fixed by working in 512-byte
   sectors (`blockdev --getsz`, 52,715,520 fits in 32 bits) and by deriving
   `ROOT_MIB`/`ROOT_BLOCKS` with `awk` (double precision, exact here).

After the fixes the unmodified production script ran end to end on the phone
against `/tmp` files: gzip CRC check, 8 MiB root write, readback, BOOT write,
readback, drop write at block **6,555,647** (the production value), readback,
and the simulated reboot. The same script also read a ZIP with 65,546 entries,
which forces a ZIP64 end-of-central-directory record: TWRP's Info-ZIP unzip
accepted it, so the ZIP64 structure the real 5.83 GiB archive uses is
supported by this recovery.

The new drop package (GPU/audio userland plus `hero-installer` and
`hero-autorun`, 33,509,376 bytes) was then written to the real drop zone at
block 6,555,647 and read back: SHA-256
`042c5c928f03f759b87b5c26343b01fda4aeecb236a9cadcc25ffe104ec5a6d1` on both
sides. Root and BOOT were not touched by this step.

Still needed from a device with an external SD card: flashing the complete
5.83 GiB ZIP. It cannot be stored on this phone (no ext4 `/data`, no SD card,
1.8 GiB `/tmp` ramdisk), which is exactly why the ZIP is meant for an SD card
or USB OTG. Booting iOS with the new drop and opening Safari/audio was left
to a normal boot from TWRP.

### 2026-12-08: the first boot after a new drop id can hang on the console

After the drop package above was written, the next boot installed it *during*
launchd startup (the kernel thread from 0241 waits for the read-write remount,
which happens after launchd begins) and the screen stayed on the kernel
console. The ring log showed that the install did finish
(`HEROLTE DROP: package 1796718073: 44 entries written, 0 failed`) and that
`autorun` exec'd `hero-run`, which ran its full extension pass; SpringBoard
and backboardd were up, lockdownd served 62078 and Wi-Fi joined. The 200+
`CRASH mediaserverd ... no EAGLContext given` lines in that log are also in
the older, known-good logs and are not related.

The cause is the order of the package: `autorun` was the first entry, so a
new `hero-autorun` could be executed while `hero-run` (written later) was
still missing, which leaves the display on the console. The next boot with the
same package id skipped the install and came up normally.

Fixes in `tools/build-drop.py` and `installer/hero-autorun.c`:
- `autorun` is written **last**, after `hero-run`, the installer and the
  libraries, so it only becomes active when the package is complete.
- `hero-autorun` retries `exec hero-run` for up to 120 s on `ENOENT`,
  `EACCES` and `ETXTBSY`, and reports the failure on `/dev/console`, instead
  of giving up on the first try.

The lesson for every future drop change: the install boot is racy by design
(the kernel cannot wait for SpringBoard), so never let `autorun` depend on a
file written after it.

### 2026-12-09: the combined media page, the silent installer, and the missing evidence

Device report from the boot above: the test page loaded once and showed the
photo thumbnails, but no track played, tapping a photo did not open it, and
`http://127.0.0.1:8081/` never answered. The iOS side was again unreachable
from the PC (adb exists only in TWRP), so this entry separates what was
measured from what was changed and not yet re-verified.

**Media.** The old `media/index.html` put four `<audio>` elements on the same
page as the gallery and navigated to `viewer.html?p=...` (or the raw `.jpg`)
for a photo. On this port `mediaserverd` crashes (`no EAGLContext given`) on
every boot, so an audio element can take the page down before the photo tap is
handled, and a document navigation plus a 1400 px decode was the other path
that failed. The page now:

- has **no** `<audio>` element; audio lives in `media/audio.html`, one player,
  one track, with the PCM WAV first and `MediaError.code` printed on screen;
- opens a photo in an in-page overlay and loads `photos/thumbs/*.jpg` (700 px),
  the exact size that already renders in the grid; the 1400 px file is only
  requested by the explicit "full size"/zoom action;
- has `media/diag.html`, which reports the user agent, `Range: bytes=0-1`
  fetches for each format, thumbnail and full-size decode, and `canPlayType`
  for `audio/mp4`, `audio/mpeg`, `audio/wav` and `audio/x-wav`. That page is
  the fastest way to tell a missing decoder from a dead audio server.

**Installer.** `hero-autorun` was sending the child's stdout/stderr to
`/dev/null`. dyld writes `Library not loaded: ...` there and the wrapper
`_exit(127)`ed, so a load failure looked exactly like "the page does not
open". It now keeps the child's stderr on `/dev/console`, logs the child pid,
and logs fork/exec errors with `strerror`; `hero-installer` logs its pid, uid
and `/Applications` writability before binding.

One candidate was ruled out: `hero-installer` links `/usr/lib/libz.1.dylib`,
which is **not** a file in the staged root (checked with `7z l work/root.img`),
but the iPhone X `systemos.dmg` dyld shared cache lists
`/usr/lib/libz.1.dylib` (checked by extracting
`System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64.41.dylddata`),
so dyld can resolve it. Do not "fix" the link dependency unless the next ring
log says dyld could not find it.

**Evidence for the next attempt.** `tools/herolte-collect-twrp.py` reads the
kernel ring, `/private/var/herolte/installer.log`, the crash reports under
`/private/var/mobile/Library/Logs/CrashReporter`, and hashes the installed
`autorun`/`hero-run`/`hero-installer` against `work/artifacts/installer/`.
It only reads, over adb in TWRP; no partition is written. The CI build of the
new binaries is `mesa-ios` run 48304838455.

Changes in `hero-installer`/`hero-autorun` and the media pages were validated
on the PC only (HTTP 200/206, JavaScript syntax, `node --check`) and have not
been re-run on the phone. The next boot must be collected before claiming
they work.

## 2026-12-09 (TWRP evidence): the installer listened, no request arrived

Collected the 2026-12-08 boot read-only from TWRP with
`tools/herolte-collect-twrp.py` (`work/logs/twrp-2026-12-09/`, not committed).

- `installer.log` (405 bytes) has five pairs of `installer: started (uid 0,
  port 8081)` / `installer: ready at http://127.0.0.1:8081/`. The installed
  `hero-installer` (89,824 bytes, SHA-256 `a91fa465…03ac332`) contains the
  per-request format string `installer: %s %s` (added in 1ccbf50, before that
  binary was built). The log contains **no** request lines.
- The ring shows `exec hero-installer` after `XPC[81] com.herolte.autorun`
  and no `EXIT hero-installer`; no crash report matches `hero-installer` in
  `crash-ls.txt`. `autorun.out` (86,722 bytes) is `hero-run` output only and
  has no dyld or installer lines.
- `/private/var/preferences/SystemConfiguration/preferences.plist` has no
  HTTP/HTTPS proxy (`Proxies` is only `ExceptionsList` + `FTPPassive`).

So the old diagnosis ("the installer never started") is wrong. The daemon
bound `127.0.0.1:8081` and stayed up; the HTTP request never reached it. dyld,
`libz`, `bind` and a daemon crash are all ruled out. The remaining variable is
on the client side: Safari was not pointed at the address (or did not navigate
there), or loopback is not reachable from the browser process.

Wrote the supervised build as drop package **1796822694** (46 entries,
33,538,048 bytes, read-back SHA-256 verified at block 6,555,647), then rebooted
to iOS:

- `hero-autorun` 70,080 bytes (SHA-256 `451c7cc1…d6087d`) starts a supervisor
  for `hero-installer` 106,528 bytes (SHA-256 `a1171f53…b59099f`); both log to
  `/dev/console`, so the ring now shows every start and the exit status or
  signal.
- `media/diag.html` now also probes `http://127.0.0.1:8081/health` (no-cors,
  5 s timeout) and links the installer URL directly. If the probe succeeds,
  Safari can reach loopback and the previous failure was the address entry; if
  it fails, the request never leaves the browser.

Not yet verified: whether that probe reaches the daemon on this boot.

### 2026-12-09 (device, after drop 1796822694): loopback works, media element does not

Device report and `diag.html` output from the boot with the supervised installer
(photo of the screen, 2026-12-09):

- `GET /health` 200, all five `Range: bytes=0-1` fetches **206** with the right
  `Content-Range` and MIME (`image/jpeg`, `audio/wav`, `audio/mp4`,
  `audio/mpeg`), thumbnail 700x525 and full 1400x1050 decode.
- `installer 127.0.0.1:8081: reached (type=opaque)`, `canPlayType` `maybe` for
  every audio type. **The original installer failure was the client side:**
  loopback works; the daemon was listening all along.
- `audio.html` still reports `error 4: MEDIA_ERR_SRC_NOT_SUPPORTED` for WAV,
  AAC and MP3. `serve_media.log` shows the phone requested each file and got
  `206`, so it is not the network, MIME or Range layer.
- The ring shows the matching crash: `SWEET SURF: mediaserverd create id 4
  1024x768 fmt 0x34323066 ... -> 0x0` (`0` = `kIOReturnSuccess`, so the
  allocation works), followed by four `no EAGLContext given` and
  `CRASH mediaserverd sig 11 pc 0x0 lr 0x19c2d858c`, repeatedly
  (`id 5`, `id 6`, ...). The 1024x768 `420f` surface is the media element's
  video/output surface; WebKit's `<audio>` path creates it even for PCM.
  The earlier note that these crashes are "not related" to audio was wrong:
  they are the prime suspect for code 4.

`audio.html` now also has a **WebAudio** path (`fetch` + `decodeAudioData` +
`AudioBufferSourceNode`, plus a 440 Hz oscillator) that does not create the
media element's video surface. Not yet verified on the device. Also not yet
clarified: what exactly the user saw crash in step 4 (Safari, the installer
page, or the phone), and whether the installer page itself now loads.

### 2026-12-09 (second TWRP collection): installer confirmed working, Safari jetsam-killed

Collected after the device session with drop 1796822694
(`work/logs/twrp-2026-12-09-b/`).

- `installer.log` now has the new daemon line
  `installer: started (pid 87, uid 0, port 8081, log ok, console 4)`, then
  `GET /health` twice (the two `diag.html` runs), `GET /` three times,
  `GET /apps`, and Safari's automatic `favicon.ico` / `apple-touch-icon*.png`
  requests. The ring has
  `hero-autorun: hero-installer started as pid 87 (start 1/20)` and no
  restart. **The installer page loads and the daemon serves it.** The
  2026-12-08 "not reachable" was entirely client-side; the loopback probe and
  these requests settle it.
- The same ring contains **107** `CRASH mediaserverd ... pc 0x0` entries, each
  after a 1024x768 `'420f'` surface and four `no EAGLContext given` lines.
  So every media-element playback attempt kills the media server; this is the
  cause of `MEDIA_ERR_SRC_NOT_SUPPORTED`, not the file, MIME or Range.
- **28** WebKit children exited with `xstat 0x9` (SIGKILL):
  `EXIT com.apple.WebKit.GPU[...] xstat 0x9`,
  `EXIT com.apple.WebKit.WebContent[...] xstat 0x9`. That is why Safari
  stopped loading any page after the audio tests even though the phone still
  answered ping. `JetsamEvent-2026-12-09-052706.ips` (238 processes) lists
  `MobileSafari` pid 479 suspended and `hero-installer` pid 87 alive.
  A restart via TWRP clears it; the WebAudio path added to `audio.html` is the
  next test because it does not create the video surface.

### 2026-12-09: paused at the user's request

Stopped device work here. Device report at the end of the session: about
3 minutes to boot, roughly every second boot hangs at the lock screen, pages
load but taps do not register, and the whole system is slow.

Verified in this session, and safe to rely on later:

- the on-device installer works: daemon pid 87 started once by the supervisor,
  `GET /health`, `GET /`, `GET /apps` and the icon requests are in
  `installer.log`; the page loads;
- the media element fails because `mediaserverd` crashes at `pc 0x0` after a
  1024x768 `'420f'` surface and four `no EAGLContext given` lines (107 crashes
  in that ring), not because of the files, MIME or Range;
- Safari stops loading pages after WebKit's WebContent/GPU children are
  SIGKILLed (28 `xstat 0x9` exits in the same ring, plus a JetsamEvent).

Not verified: the WebAudio path and the 440 Hz tone. They are in `audio.html`
and only need a fresh boot. The lock-screen, tap and boot-time problems are a
separate investigation; nothing in this session addressed them, and no further
device work was done after this entry.
