# libaed.so, libmrdump.so and libperfservicenative.so — specification

Blobs under study: three 32-bit ARM libraries from the reference phone's
`system/lib/`:

- `libaed.so` (74976 bytes, 183 exported global symbols, DT_NEEDED
  `libcutils.so libselinux.so libmrdump.so liblog.so libz.so libstdc++.so
  libm.so libc.so libdl.so`)
- `libmrdump.so` (17916 bytes, 8 exported global symbols, DT_NEEDED
  `liblog.so libc++.so libdl.so libc.so`)
- `libperfservicenative.so` (26160 bytes, 33 exported global symbols,
  DT_NEEDED `liblog.so libnativehelper.so libdl.so libbinder.so`)

Line references are to the MediaTek 3.18 kernel tree; the kernel ABI paths and
constants are in `platform/mt6735-k3.18/stubs_kernel.h`. Addresses are virtual
addresses in the stock library's `.text` unless noted.

The component replaces only the three libraries. No daemon is built here.
`REMOVED.md` is the evidence list of stock services a port can drop; the
daemon names and init lines there also explain why the five dead programs
tested by `tests/run.sh` need no replacement.

## 1. What the callers import

The symbol set a caller needs exists only in the phone's binaries, so
`tools/stubs-extract.py` computes it from the phone's own system tree at test
time: it intersects each stock library's exported `dynsym` with the `UND`
symbols of every 32-bit ELF under `system/{lib,lib/hw,lib/egl,bin,xbin}`,
skipping the `__aeabi_*`, `__gnu_*` and `__cxa_*` toolchain symbols. The
generated `stubs_symbols.h` stays under the test output directory and is never
committed.

On the reference image the imported sets are:

| library | imported symbols | callers |
|---|---|---|
| `libaed.so` | 12 | table below |
| `libmrdump.so` | 2 (`mrdump_status_get`, `mrdump_status_clear`) | `lib/libaed.so` only |
| `libperfservicenative.so` | 9 | `hwcomposer`, `libcamalgo`, `libgas` |

`libaed.so` callers:

| caller | symbols |
|---|---|
| `bin/ccci_mdinit` | `aee_system_exception` |
| `bin/mobile_log_d`, `bin/volte_imcb` | `aee_system_warning` |
| `bin/rtt` | `aee_get_mode`, `aee_load_is_customer_built`, `rtt_dump_backtrace`, `rtt_dump_all_backtrace`, `rtt_dump_all_backtrace_by_name` |
| `lib/hw/audio.primary.mt6737t.so` | `aee_system_exception`, `aee_system_warning` |
| `lib/libMtkOmxVdecEx.so` | `aee_system_warning` |
| `lib/libcam.camnode.so`, `lib/libcam.device1.so`, `lib/libcam.hal3a.v3.so`, `lib/libfeatureio.so` | `aee_system_exception` |
| `lib/mtk-ril.so` | `aee_modem_warning`, `aee_system_exception` |
| `lib/libmediatek_exceptionlog.so` | `aee_aed_raise_exception`, `aee_exception_running`, `aee_exception_running_64`, `aee_system_report_JNI` |

Five libraries (`libcam.camadapter.so`, `libcam.metadata.so`,
`libcam_utils.so`, `libcamdrv.so`, `libimageio.so`) list `libaed.so` in
`DT_NEEDED` without importing a symbol from it, so the stub must still exist
for the linker.

The `libperfservicenative.so` callers and symbols are:

| caller | symbols |
|---|---|
| `lib/hw/hwcomposer.mt6737t.so` | `PerfServiceNative_userEnable`, `userDisable`, `userRegBigLittle`, `userRegScnConfig`, `userUnreg`, `notifyDisplayType` |
| `lib/libcamalgo.so` | `userEnable`, `userDisable`, `userRegScn`, `userRegScnConfig`, `userUnregScn` |
| `lib/libgas.so` | `getPackName`, `notifyDisplayType` |

That is 9 distinct imported symbols. The stub also exports
`PerfServiceNative_userReg`, which no file in the reference image imports; it
keeps the 10-symbol exported set of the original stream specification.

Corrections against the earlier stream notes, re-checked from the image:
`ccci_mdinit` imports only `aee_system_exception` (not `aee_system_warning`),
the `libgas` `getPackName` reference is an `R_ARM_JUMP_SLOT` PLT call
(`getPackName@plt` at 0x4d74, Thumb `blx` sites at 0x6642 and 0x670a), not a
GOT-based call, and `PerfServiceNative_userReg` has no importer.

## 2. `libaed.so` — Android Exception Dump

### 2.1 Stock behaviour

`aee_system_warning` (0x3eb5, 42 bytes), `aee_system_exception` (0x3edf, 42
bytes) and `aee_modem_warning` are variadic forwarders:
`(char *module, char *file, int line, char *fmt, ...)`. They push `r3`, load
the first vararg and tail-call the internal report routine at 0x3a9c with a
class value (2 for warning, 1 for exception). The report path only reaches AED
files and debuggerd pipes (`/proc/aed/...`, `/dev/aed0`, `/dev/pmsg0`); none of
that dump path is implemented by this replacement.

`aee_get_mode` (0x50a9) reads the property `persist.mtk.aee.mode` (default
`"0"`, literal at 0x0f731) and maps it; the measured answer for the default is
**4**. `aee_load_is_customer_built` (0x4f79) answers **1** on the reference
build. `aee_exception_running` (0xa0c1) and `aee_exception_running_64`
(0xa211) answer **-1** (the debuggerd pipe and AED state are absent). The
three `rtt_dump_*` functions return 0 in the probe; their r0 is dead at every
call site in `bin/rtt`.

`aee_exception_running` and `_64` taking `-1` is also the safe branch for
`libmediatek_exceptionlog.so`: its five call sites test `r0 < 0` and skip the
reader loop that would read the uninitialised stack buffers they passed in.

### 2.2 Replacement and configuration

`libaed/aed.c` exports exactly the 12 imported symbols and nothing else. The
report entry points are variadic `void` functions that write one line to
stderr and return; `aee_system_report_JNI` and `aee_aed_raise_exception` log
one line; `rtt_dump_*` log one line and return 0; `aee_exception_running` and
`_64` return -1.

`aee_get_mode()` returns the `aee_mode` key from `stubs.conf` (default
`STUBS_DEFAULT_AEE_MODE` = 4); `aee_load_is_customer_built()` returns the
`aee_customer_built` key (default `STUBS_DEFAULT_AEE_CUSTOMER_BUILT` = 1).
Both keys, their defaults and how to find them on another phone are in
`CONFIG.md`; the defaults reproduce the reference phone's measured values
with a missing or empty configuration file.

### 2.3 Unknowns

* The exact prototypes are not in any header; the shapes above come from the
  disassembly. Extra arguments are ignored by the ARM calling convention.
* What `aee_get_mode` does with a `persist.mtk.aee.mode` value other than the
  default. 4 is the only value observed; `aee_mode` in `stubs.conf` lets a
  phone supply the stock result.
* Whether any init script on a phone sets `persist.mtk.aee.mode`; the
  reference phone leaves it unset, and `getprop persist.mtk.aee.mode` settles
  it on another phone.
* The report text and dump path were read, not compared: a half-written crash
  report is worse than none.

## 3. `libmrdump.so` — MRDUMP status client

### 3.1 Stock behaviour and kernel side

Only `libaed.so` imports `mrdump_status_get` (0xd91, 544 bytes) and
`mrdump_status_clear` (0xc59, 312 bytes). The stock library's strings point at
`/sys/module/mrdump/version`, the MRDUMP signature `MRDUMP04`, and the expdb
block device paths
(`/dev/block/platform/mtk-msdc.0/11230000.msdc0/by-name/expdb` and the
`MSDC0` spelling).

The kernel module is built only with `CONFIG_MTK_AEE_MRDUMP`
(`drivers/misc/mediatek/aee/mrdump/Makefile:1-2`), a bool that defaults to
`n` (`drivers/misc/mediatek/aee/Kconfig:40-42`). The reference defconfig sets
`CONFIG_MTK_AEE_FEATURE=y` (`arch/arm64/configs/ct07_go_defconfig:277`) but
leaves `CONFIG_MTK_AEE_MRDUMP` unset, so the `mrdump` module and its sysfs
group do not exist on the reference phone. The sysfs attributes, module
parameters and expdb path are still recorded with their kernel lines in
`platform/mt6735-k3.18/stubs_kernel.h` for phones that build the module.

The stock `mrdump_status_get()` crashes the probe process under the emulator
(`SIGSEGV`, `SEGV_ACCERR`) before it returns, with or without a fixture; the
cause was not established. It may be the missing kernel side (a NULL from an
internal open of the absent `mrdump` interface is plausible). No return value
was compared for this library.

### 3.2 Replacement

`libmrdump/mrdump.c` exports both symbols and answers 0 (no dump recorded) for
`mrdump_status_get` and 0 (cleared) for `mrdump_status_clear`. It opens no
device, reads no sysfs attribute, and does not touch the expdb partition. The
symbols are exported so a stock `libaed.so` could still be dropped in beside
the stub.

## 4. `libperfservicenative.so` — PerfService client

### 4.1 Stock behaviour

Each status entry point builds two `android::Parcel`s and transacts on the
binder service named `PerfService`; for example
`PerfServiceNative_userEnable` at 0x2045 logs
`PerfServiceNative_userEnable:%d` and issues the transaction. The service
lives in MediaTek's framework patch, which is not in the LineageOS 18.1 image
(and `libperfservicenative.so` itself is dropped by the device's low-level
notes); on a stock Android 11 image the binder lookup fails and every
transaction returns an error.

`PerfServiceNative_getPackName` (0x283d) is not a status call: it calls
`PerfServiceNative_getLastBoostPid`, formats `/proc/<pid>/cmdline` and `fopen`s
it, filling a caller buffer with the package name of the last boosted process.
Both `libgas.so` call sites (`0x6642` and `0x670a`) pass its return value as a
`char const*` to `android::String16::String16(char const*)`, which `strlen`s
it at `lib/libutils.so` 0xb444. Returning -1 or NULL would fault at
0xffffffff; the earlier stream note's -1 return was a real caller crash.

The stock library aborts the probe process in the sandbox ("Binder driver
could not be opened") because `/dev/binder` is not modelled; on the reference
phone the kernel creates binder devices
(`arch/arm64/configs/ct07_go_defconfig:421-422`,
`drivers/staging/android/binder.c:5843-5851,5921-5922`), so that abort is a
sandbox limitation, not a phone answer. The stock function return values were
therefore not compared.

### 4.2 Replacement

`perfservicenative/perfservicenative.c` returns 0 from
`userEnable`, `userDisable`, `userReg`, `userUnreg`, `userRegScn`,
`userUnregScn`, `userRegScnConfig`, `userRegBigLittle` and
`notifyDisplayType`. Zero is the safe value for the callers: two `libcamalgo`
sites store the value as a scenario handle and compare it with -1
(`0xffe2c`, `0x100c44`), and `hwcomposer` at `0x19a60` treats -1 as "not
registered"; 0 keeps them on their ordinary path, and it is never dereferenced.

`PerfServiceNative_getPackName` returns a pointer to a static empty string and
writes through no pointer argument. Its prototype (including whether it takes
a pid) is inferred, and a guessed length written to a guessed pointer is how a
stub corrupts a caller. Returning `""` matches "no service" and lets `libgas`
take its unknown-package path without faulting.

## 5. Kernel interface and emulated kernel answers

The component sources hard-code no kernel path: the ABI values below live in
`platform/mt6735-k3.18/stubs_kernel.h` with their kernel file and line, the
test fixtures are rendered from that header, and the per-phone nodes are in
`devices/ctyon-ct07/stubs/`.

The emulator answers the kernel-boundary calls in the fixture and
`tests/run.sh` checks each answer against the kernel:

| answer | emulator | kernel evidence | test |
|---|---|---|---|
| `open("/sys/module/mrdump/version")` | `-1/ENOENT` | the module is built only for `CONFIG_MTK_AEE_MRDUMP`, default `n` (`aee/Kconfig:40-42`, `aee/mrdump/Makefile:1-2`), unset in `ct07_go_defconfig:277`; an absent sysfs node gives ENOENT | `answers` probe + `fixtures/phone.tmpl` |
| `open("/proc/aed/reboot-reason", O_RDWR)` | `-1/EACCES` | the entry is created 0444 (`aee/common/reboot-reason.c:22,64-67`), so a non-owner writer gets EACCES | `answers` probe |
| `open("/proc/aed/reboot-reason", O_RDONLY)` | fd | same entry is readable | `answers` probe |
| `open/read/write("/sys/class/BOOT/BOOT/boot/boot_mode")` | fd, text `0`, count | attribute mode 0644 (`boot/mt_boot_common.c:144`), show prints `get_boot_mode()` (`:126-128`; `NORMAL_BOOT` = 0, `mt_boot_common.h:5-6`), store returns the written count (`:131-134`) | `answers` probe |
| `write()` to a text attribute | count | sysfs write returns the store result (`fs/sysfs/file.c:106-115`); proc write returns the handler result (`fs/proc/inode.c:217-229`) | `answers` probe |
| `access(path, F_OK/W_OK)` | `ENOENT` / `EACCES` / 0 | same permissions as open; absent path ENOENT | `answers` probe |
| `ioctl(fd, unmodelled)` on text file | `-1/ENOTTY` | kernfs sysfs file has no ioctl handler (`fs/kernfs/file.c:894-902`; `vfs_ioctl` defaults to `-ENOTTY`, `fs/ioctl.c:35-48`); proc starts at `-ENOTTY` (`fs/proc/inode.c:245-256`) | `answers` probe |
| `poll()` on a text attribute | `POLLIN` (full mask `POLLIN\|POLLOUT\|POLLRDNORM\|POLLWRNORM`) | kernfs returns `DEFAULT_POLLMASK` (`fs/kernfs/file.c:793`, `include/linux/poll.h:24`); proc starts at `DEFAULT_POLLMASK` (`fs/proc/inode.c:231-243`) | `answers` probe |
| `read("/dev/aed0")` | `-1/EAGAIN` | not modelled: the AED misc device read blocks; no test relies on this answer | `answers` probe prints `UNMODELLED` |
| `open("/dev/binder")` | not modelled | the kernel creates binder devices (`binder.c:144,5843-5851,5921-5922`, `ct07_go_defconfig:421-422`); binder IPC is not modelled, so stock `libperfservicenative` is compared on its symbol set only | `tests/run.sh` note |

No test treats the emulated `chr` read or any ioctl data as a kernel
property; a case that needs one must add it to the emulator and the table
first.

## 6. Deliberate differences

Each difference from the stock library is intentional and has a reason.
Everything else in the contract above is matched.

* **`libaed` writes no crash report or debuggerd dump.** The stock report path
  formats an exception report and hands it to the AED driver/debuggerd; the
  replacement writes one line to stderr and returns. Reason: safety — a
  half-written crash report is worse than none, and the dump cannot be
  validated without the phone's dump path.
* **`libaed` log destination and text differ.** The stock uses Android
  logging/AED paths; the stub uses `fprintf(stderr)` for one line per ignored
  call. Log text is not compared by the differential test. Reason: the stub
  is a no-op notice and touches no log or device node.
* **`libaed` getters are configurable.** `aee_mode` and
  `aee_customer_built` come from `stubs.conf` with the measured defaults
  (4 and 1); without an override they equal the stock values. Reason: the
  stock mode depends on a runtime property whose other mappings are unknown,
  so a phone can supply the stock result without changing source.
* **`libmrdump` reads no volume or sysfs and reports no dump.** The stock
  reads `/sys/module/mrdump/version` and the expdb partition to report and
  clear a previous panic dump; the stub returns 0 and opens nothing. Reason:
  data integrity/safety — a dump image is never half-copied or cleared by an
  unverified client.
* **`libperfservicenative` speaks no binder.** The stock transacts with the
  absent `PerfService` and reads `/proc/<pid>/cmdline` in `getPackName`; the
  stub returns 0 and a static empty string, never writes through a pointer
  argument, and touches no binder device or proc file. Reason: there is no
  PerfService service in the image, all hints are inert, and the `getPackName`
  return type makes a non-string value a caller fault.
* **No identity, telephony or emergency-call behaviour.** No IMEI, MAC,
  serial-number or identity data is read or changed; nothing dials, sends
  messages or touches emergency calls.
* **`libmrdump` and `libperfservicenative` symbol sets are the only
  differential claim.** The stock libraries cannot be exercised in the
  sandbox (crash without the dump interface / abort without binder); the test
  states this instead of claiming a value comparison.

## 7. Build-time generated data and tests

`tools/stubs-extract.py` scans the user's own `$MTKOSS_SYSROOT/system` and
emits `stubs_symbols.h` with the imported symbol set for each of the three
libraries. No symbol table, vendor byte, stock-run log or trace is stored in
this repository.

`tests/run.sh <outdir>` builds everything, then:

* checks the emulator's own answers against the kernel ABI (section 5):
  missing sysfs attribute ENOENT, read-only entry EACCES on write, read/write
  on the boot-mode attribute, access, unmodelled ioctl ENOTTY, text poll and
  the unmodelled `chr` read;
* runs `libaed` from the stock library and from the stub (and the
  no-configuration build) over the same virtual device tree and diffs the
  `SYM`/`CALL`/`RET` lines — the four getters return 4, 1, -1, -1 on both
  sides and every imported symbol is present; it also checks that
  `stubs.conf` overrides the defaults;
* runs the two `libmrdump` symbols and all imported
  `libperfservicenative` entry points on the stub, checks 0 returns, and
  compares the symbol set with the stock library where the stock library can
  be loaded; for the two stock libraries that crash in the sandbox the test
  compares the symbol set and prints the reason;
* checks `getPackName` through `strlen`, as `libgas` uses it;
* checks that the stub libraries make no kernel call;
* runs the five dead daemons (`batterywarning`, `spm_loader`, `ged_srv`,
  `gas_srv`, `pq`) and checks that none writes or issues an ioctl to the
  kernel; `batterywarning` only opens `BatteryNotify` read-only and
  `spm_loader` only reads `/dev/spm`.

The test exits non-zero on any difference.

## 8. Unknowns

* Prototypes of every stubbed function (headers are closed). The stub takes
  no arguments for the PerfService functions and variadic arguments for the
  libaed reporters; extra arguments are ignored by the ARM calling convention.
* What `libaed`'s `persist.mtk.aee.mode` property holds on a phone and what
  the stock returns for values other than the unset default (measured 4).
* What the stock `libmrdump` returns on the phone: it crashes the probe
  process in the sandbox and its kernel interface is absent on the reference
  defconfig.
* What the stock `libperfservicenative` returns on a phone when `PerfService`
  is missing, and the full prototype of `getPackName`; the stock aborts in the
  sandbox without `/dev/binder`. Its return type is settled (a
  `char const*`, from the two `libgas` call sites).
* Whether indirect calls through a runtime-built table could reach the stub
  symbols; no such table was found in the importers.
* The batterywarning read path on a *valid* `BatteryNotify` value was not
  observed (the emulated open succeeds but the program closes without a
  modelled read); its receiver is not in the image.
* A signal or binder transaction during the stock libraries' report/proxy
  paths is not exercised.
