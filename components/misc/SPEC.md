# SPEC — misc: the checks behind each delete verdict

A file earns a place in `MTKOSS_misc_REPLACES` (removed from the image) only
if **nothing else in the image references it**.  Four checks, all static, all
re-runnable by `tests/run.sh` against a copy of the phone's system tree
(`$MTKOSS_SYSROOT/system`) and, optionally, the device's rc files
(`$MTKOSS_RC_DIR`):

1. **No `NEEDED` entry.**  `readelf -d` on every ELF file in the tree; no
   file other than the candidate itself may list `NEEDED [<basename>]`.  This
   is the load-time reference: without it the dynamic linker never maps the
   library.
2. **No dlopen string.**  For libraries: `grep -rl <basename>` over the tree;
   no file outside the delete list may contain the name (a dlopen caller
   would have to carry the string; references *between* two deleted files,
   like `libradio.so` <-> `libradioservice.so`, disappear with both).
   Executables are exec'd, not dlopen'd, so for them this check is
   meaningless (a three-letter name matches half the tree) and the rc scan
   below covers the automatic start paths.  Known false positives are named
   in NOTES.md (an *import* of `libc2kutils` by `librpc` says nothing about
   who loads `librpc`; the Android 9 `libfs_mgr.so` string
   `/system/bin/resize_ext4` belongs to a library that ships on A11 only
   under a name nothing loads).
3. **No rc service that starts.**  If `$MTKOSS_RC_DIR` is set, no `*.rc` file
   may auto-start the name: a `service` block with a boot class
   (`early_hal`/`hal`/`core`/`main`/`late_start`/`charger`) and no `disabled`,
   a `start <name>` trigger, or a `ctl.start`.  A block with no class line
   falls into class `default`, which AOSP 11 init never `class_start`s, so it
   is inert (the `bwrite` block is exactly this) — the check reports it as
   inert, not as a failure.  A started service whose binary is missing makes
   init log one exec failure (oneshot) or restart-loop (plain service) — see
   `components/stubs/REMOVED.md` "How a service starts".
4. **No framework user.**  For the libraries, no jar/apk dex string and no
   AOSP 11 framework reference (checked by hand for `libradio`/`libradioservice`:
   AOSP 11 `RadioManager` binds the broadcastradio HAL, the FMRadio app opens
   `/dev/fm` directly; for `libterservice`: no dex string for
   `com.mediatek.telephony.TerService` anywhere).

Files that fail check 3 or have a live check-1 user are **conditional**
deletes: NOTES.md documents the precondition (an rc block dropped, another
component enabled) and they stay out of `REPLACES` until it holds.

## What would falsify a verdict

- A `NEEDED` entry or dlopen string appearing in any file that ships on
  Android 11 → the file moves out of `REPLACES` (tests/run.sh fails).
- An rc block starting a deleted binary → init logs exec failures (or loops);
  the rc block must be dropped in the same change.
- For the still-closed files: a caller appearing for an entry point listed as
  unused (e.g. something importing `*_write_nvram`, which would make
  libhwm's `FileOp_BackupToBinRegion_All` call live).

## bin/sn — what the blob actually does

Round 1 recorded sn as "writes the phone's own serial number to iSerial".
The disassembly and a instrumented run say otherwise: **sn copies up to 20
bytes from an SD-card file named `opensesame` into the USB gadget's iSerial
attribute and then toggles the gadget off/on so the host re-enumerates.**  It
never reads a property, NVRAM or any other serial source (its only imports
are access, fopen, fread, ferror, open, write, close, fclose, sleep, strncpy,
strlen, memset and the xlog printer; there is no property_get).

Behavior (addresses in the stock `bin/sn`, Thumb; confirmed by running the
blob under `run32` with `tests/sn_sandbox.c`, see `tests/run_sn.sh`):

1. **Retry loop** (main 0x964; counter increment 0xa88, `sleep(10)` 0xa8a-0xa8c,
   compare 0xa90, back-edge 0xa92 to 0x99c).  Up to 60 attempts, 10 s apart
   (~10 minutes), logging `Retry %d` (0x9b6, record 0x4d74) each time.
2. **Read source** — helper 0xc08 (`access(path, R_OK)` 0xc0a-0xc0e, then
   `fopen(path, "r")` 0xc14-0xc1a; failures log `Fail to access err=%x` /
   `Fail to open err=%x`, records 0x4da8/0x4dc0 and 0x4d98/0x4db4) tried in
   order on (calls at 0x9c0, 0x9ca, 0x9d4):
   - `/sdcard/opensesame` (string 0x2667)
   - `/storage/sdcard0/opensesame` (0x267a)
   - `/storage/sdcard1/opensesame` (0x2696)
   If none opens: log `Check all possible paths` (0x9e0, record 0x4d80) and
   retry.
3. **Read** — `fread(buf, 1, 20, f)` (0x9ec-0x9f4).  On `ferror`, 0 bytes, or
   more than 20 (defensive; fread caps at 20): log `err=%x: fread fail ret=%x`
   (0xa0a-0xa16, record 0x4dc8) and retry.  Otherwise `buf[n] = 0` (0xa1e-0xa26).
4. **Write target** — `open("/sys/class/android_usb/android0/iSerial", O_RDWR)`
   (0xa2a-0xa2c, string 0x26b2; no access() call before it, no log on
   failure — retry silently).  Then `strncpy(dst, buf, 21)` (0xa36-0xa3c),
   `dst[20] = 0` (0xa40), `write(fd, dst, strlen(dst))` (0xa44-0xa52).  On a
   return <= 0: log `Fail to write %s ret=%x` (0xa5a-0xa60, record 0x4d8c) and
   retry.  (A NUL first byte makes strlen 0; the zero-length sysfs write
   returns 0 without calling the store, fs/sysfs/file.c:112-113, so this
   path retries too.)
5. **Re-enumeration** — on write success: `fclose`, `close`, then toggle_cmode
   (call at 0xa74, function 0xca4), then return 0.
   toggle_cmode opens for writing (helper 0xc58: `access(path, W_OK)`,
   `open(path, O_WRONLY)`; failures logged with records 0x4dbc/0x4db0) first
   `/sys/devices/platform/mt_usb/cmode` (0xca4-0xcaa, string 0x261a), then
   `/sys/class/udc/musb-hdrc/device/cmode` (0xcb4-0xcb8, string 0x263d); both
   are the same attribute of the `mt_usb` platform device (kernel:
   `drivers/misc/mediatek/usb20/mt6735/usb20.c:136,809,1359`).  If neither
   opens: log `Check all possible sys paths` (record 0x4dd4), return 0.
   Otherwise: log `write 0` (record 0x4de0), `write(fd, "0", 1)` (0xcda-0xce2,
   string 0x2663); on success `sleep(2)` (0xcf2-0xcf4), `write(fd, "1", 1)`
   (0xcf8-0xd00, string 0x2665), log `write 1` (record 0x4d5c); failures log
   `Fail to write 0/1 ret=%x` (records 0x4d50/0x4d68); close, return.

Kernel semantics of the two sysfs attributes are cited in AUDIT.md.  In short:
writing `0` (CABLE_MODE_CHRG_ONLY) disconnects the gadget, writing `1`
(CABLE_MODE_NORMAL) reconnects it, so the host re-enumerates and reads the
new iSerial; the iSerial store keeps only the first whitespace-delimited
token (`sscanf "%s"`, `drivers/usb/gadget/android.c:2303-2315`).

**Who creates `/sdcard/opensesame`?**  Nothing in any tree we have: the
string appears only inside `bin/sn` itself (system tree, vendor tree, device
trees, and the stock boot ramdisk — `tests/run_sn.sh` re-checks the system
tree).  Whether the owner's SD card carries such a file is **unknown** (no
phone attached); if it does, its content — not the phone's serial — is what
hosts see over USB while sn runs.

**The phone's own serial** reaches iSerial without sn: the stock Android 6
ramdisk `init.mt6735.usb.rc:5` and the Android 11 device tree
`init.mt6735.usb.rc:11` both carry
`write /sys/class/android_usb/android0/iSerial ${ro.serialno}` in `on boot`;
`ro.serialno` comes from the bootloader's `androidboot.serialno`
(`system/core/init/property_service.cpp:1010`).  The kernel default, if
nothing is ever written, is the constant `"0123456789ABCDEF"`
(`drivers/usb/gadget/android.c:2478`).  `rc/init.mtkoss.sn.rc` in this
component is that write line as a shippable fragment.
