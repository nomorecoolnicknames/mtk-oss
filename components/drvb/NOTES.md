# SPDX-License-Identifier: Apache-2.0
# NOTES.md: components/drvb — lib/libmtk_drvb.so

## Verdict: REPLACED

Open component `libmtk_drvb` (this directory) replaces the closed
`lib/libmtk_drvb.so`.  The differential test (`tests/run.sh`) passes:
stock blob and open replacement produce identical return values, frame
bytes, emulated file/property traffic and log lines on every case of the
matrix, and an independent Python model of the decoded algorithm
predicts the open library's output on the cases where the expected
status follows from the spec.

Deletion was checked first and rejected: 28 files in the stock tree have
`DT_NEEDED libmtk_drvb.so` (scan: `readelf -d` over `lib/`, `bin/`,
`xbin/`, `etc/`; list in SPEC.md §1).  All 28 are in the Android 11
device tree's `proprietary-files.txt`, so all 28 ship today.
`components/mmclean`'s OMX gate drops the seven `libMtkOmx*.so`; **21
users still ship after that drop** (20 when the open `ccci_mdinit`
replaces the stock one): the audio effect libraries (`liba3m`,
`libamr_wrap`, `libaudiodcrflt`, `libawb_wrap`, `libbessound_hd_mtk`,
`libbessurround_mtk`, `libblisrc`, `libblisrc32`, `libcvsd_mtk`,
`libdngop`, `libmsbc_mtk`, `libmtklimiter`, `libmtkshifter`,
`libtimestretch`, `libtouchfilter`), `libcamalgo.so`,
`libmtksqlite3_android.so`, `libvcodec_utility.so`, `libvcodecdrv.so`
(kept for the closed camera's `libdpframework`), `bin/mobile_log_d`
(disabled service, but the binary ships) and, unless the open mdinit
part is enabled, `bin/ccci_mdinit`.  A library with shipping `DT_NEEDED`
users cannot be deleted, so it is replaced with the same 42 exports.

## What was compared against the blob (dynamic, under run32)

* The full `sec_drv_base_check` matrix: arg0 ∈ {0, 2, 3, 4, 6, 7,
  0x3ffffffc, 0x80000010} × cmd ∈ {0, 1, 0x12345678, 0x0094192c} ×
  three headers × nine emulated worlds (benign, no devinfo node, bad hw
  code, short record count, two other accepted hw codes, platform type 2
  with/without tablet property, disp node present passing/failing),
  including the 260-byte frame captured from a real stock framework
  process and the deep chain that reaches `disp_only_chk` through
  `platform_advchk`.
* The hang branch (arg0&3 == 1, special cmd): both libraries spin
  forever; the test asserts both time out.
* `sec_drv_info_update` (store and ext-input forms, special and plain
  cmd), `get_dev_info_data` (indices 0/3/20/47/48/100 × four worlds),
  `get_hw_code`, `check_platform` (7 values), `platform_extchk`,
  `tablet_sw_chk` (5 worlds), `disp_only_chk` (4 worlds incl. the empty
  read the real kernel produces, AUDIT.md §3), `sample_sp/tb`,
  `camera_disp_chk`, `drvb_ext_input`, `drvb_mf1`, `platform_ddrchk`,
  `dump_babyp`, `get_ul`/`set_ul`, `cal_S`/`cal_A2`, one-shot `sha1`
  (8 lengths incl. block boundaries) and the `hash_*` chain.
* Multi-call state (`tests/seq.c`): stored-hw match and mismatch
  (`[FF]` log + 0x1000), init→advchk chains, two base checks in one
  process (hw cache + init marker: no second devinfo read, property
  re-read), `get_hw_code` cache.
* Export surface: `readelf --dyn-syms` stock vs open — identical set of
  42 symbols.

## What was only read in the disassembly (not executed)

* Status 0x1005 (devinfo `read()` returning < 0): the shim cannot fail
  an emulated read; the mapping is from the disassembly (0x174c).
* Status 0x1010: the conversion to 0 when `a0>>2 != 0` is decoded and
  implemented; no decoded code path produces 0x1010, so it was never
  observed dynamically.
* `cal_P` (0x17cc): not fully decoded; stubbed to return 0.  Stock
  returns 0x0ae2cc1a for all-zero arguments.  No known caller.
* The exact bytes of the stock PLT/obfuscation trampolines (decoded
  far enough to prove `camera_disp_chk` aliases `drvb_mf1`, SPEC.md
  §7.4).

## What is unknown

* The real phone's devinfo entries 3, 20 and 47.  The emulated worlds
  use synthetic values (entry 20 = 0x321, one of the three codes
  `check_platform` accepts).  If the phone's real entry 20 is not one of
  {0x0321, 0x0335, 0x0337}, stock base checks fail on the phone too —
  which would mean the framework ignores the result; either way the open
  library behaves identically to the stock one given the same entries.
* What the caller does with a failed frame comparison (statically
  linked framework code, not reversed).
* The meaning of the 600/1024 `disp_only_chk` bounds (panel width/height
  check, AUDIT.md §3 — the kernel source supports this reading).

## Documented divergences from the stock blob

1. `get_dev_info_data` zero-initialises its read buffer; stock reads
   uninitialised stack, so devinfo records shorter than the entries
   being read yield garbage there and zeros here.  No test scenario
   relies on short reads.
2. NULL frame/out pointers are guarded (stock faults).
3. `cal_P` returns 0 (not fully decoded, no known caller).
4. The stock `sha1` return value is its stack canary (nondeterministic);
   the open one's return value is equally meaningless.  Digest outputs
   are identical.
5. The stock blob uses the exported `ext_hw_code_mut` word as its
   mutex; the open one uses a private `pthread_mutex_t` and exports the
   word for symbol compatibility only.  No other blob reads that word
   (it is written only by the library itself).

## Build

Android 11 device tree: list `drvb` in `MTKOSS_COMPONENTS` (see
`docs/ARCHITECTURE.md`); `component.mk` installs `libmtk_drvb` and marks
`lib/libmtk_drvb.so` replaced.  The module links `liblog` and
`libcutils` only.  Host-side test build uses `armcc` (see README.md).

## Run the tests

```
export MTKOSS_SYSROOT=<root containing the phone system/>
export RUN32=<tools/emu run32>
export ARMCC=<tools/emu armcc>
tests/run.sh /tmp/drvb-test
```

Exits non-zero on any difference.  ~250 cases, a few minutes under
qemu-arm.  The hang cases intentionally burn their 5-second timeouts.

## Risks on the first boot

* **Devinfo values.**  Everything hinges on the phone's real devinfo
  entries matching what the stock blob saw — they are the same node,
  read the same way, so the open library sees exactly what the stock
  one would.  The risk is not a behaviour difference but that the whole
  check (stock included) fails on the real entries; that would be a
  stock behaviour, not a regression.
* **`external_hw_code`.**  If some closed component calls
  `sec_drv_info_update(0, &code, ...)` with a code that differs from
  devinfo entry 20, later base checks fail with `[FF]` — exactly as
  with the stock blob.  The open `ccci_mdinit` does not call
  `sec_drv_info_update` at all (components/ccci dropped the reference).
* **Platform type 2 path.**  If the real entry 3 has bit 0x400000 set,
  `platform_init` registers `disp_only_chk`, and base checks whose
  `a0>>2` has bit 0x20000000 set run the extchk/tablet/disp chain.  On
  this phone `/sys/disp/dbg4` reads empty (AUDIT.md §3), which passes;
  the tablet branch needs property `ro.mtk_hardware_enhance_ver=2`,
  which no build here sets.
* The hang branch (arg0&3 == 1) is faithfully reproduced; no caller
  uses such an arg0 (the captured real call uses 0x3ffffffc).

## How to go back to the blob

Remove `drvb` from `MTKOSS_COMPONENTS` (or clear
`MTKOSS_drvb_REPLACES`) and rebuild: the vendor makefile then installs
the stock `lib/libmtk_drvb.so` from `proprietary-files.txt` again.  No
other component depends on the open one — the replacement is
soname- and symbol-compatible, so either library satisfies every user.
