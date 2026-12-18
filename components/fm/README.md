# FM replacement (`libfmcust.so` and `libfmjni.so`)

Open replacements for the closed 32-bit FM user-space libraries of the
MediaTek MT6735/MT6737 phones:

- `libfmcust.so` (`src/fm_cust.c`) replaces the customer configuration
  library the FMRadio JNI `dlopen`s: one entry point, `CUST_get_cfg`, filling
  the 44-byte `CUST_cfg_ds` from the phone's run-time `fm.conf` and the
  stock property/chip table.
- `libfmjni.so` (`src/fm_core.cpp`, `src/common.cpp`, `src/fm_jni.cpp`)
  replaces the JNI library loaded by the FMRadio app
  (`com.android.fmradio.FmNative`): the 16 native methods, `/dev/fm` ioctl
  marshalling, and software seek/scan/RDS policy.

`SPEC.md` has the merged description: interfaces, structure layouts, kernel
source references, the emulated `/dev/fm` test-world audit, deliberate
differences and open questions.  Kernel ABI values live in
`platform/mt6735-k3.18/fm_kernel.h` and platform defaults in
`platform/mt6735-k3.18/fm_defaults.h`; phone values are in
`devices/ctyon-ct07/fm/` and documented in `CONFIG.md`.  The stock
`libfmcust.so` property table and de-sense channel table are generated from
the phone's own binary by `tools/fm-extract.py`; no vendor table is
committed.

## Why this component ships `libfmjni.so`

The Android 11 tree already has an open JNI under
`packages/apps/FMRadio/jni/fmr`, and it is close to the stock blob, but two
observable differences remain: its `powerUp` multiplies MHz by 10 instead of
100 (the kernel and `CUST_cfg_ds.low_band = 8750` are in 10 kHz units, so
power-up fails unless the app-side patch is applied), and its
`COM_active_af` sends an uninitialised `fm_tune_parm.err` byte.  This
source matches the stock blob on the full `/dev/fm` trace and fixes both.
Two modules named `libfmjni` cannot coexist in one tree, so `Android.mk` and
`component.mk` build and install this one only when
`packages/apps/FMRadio/jni/fmr/Android.mk` is absent.  In a tree that has the
app JNI, the app keeps its own copy and needs the two fixes above as a patch
to `packages/apps/FMRadio`.

## Enable

Add `fm` to the device's `MTKOSS_COMPONENTS` and include the common make
file:

```make
MTKOSS_PLATFORM   := mt6737t
MTKOSS_COMPONENTS += fm
MTKOSS_CONFIG     := $(LOCAL_PATH)/mtkoss   # optional; or MTKOSS_DEVICE
include hardware/mtk-oss/mtk-oss.mk
```

`component.mk` installs `libfmcust` and `libfmjni` as `/system/lib` (32-bit)
and lists `lib/libfmcust.so` and `lib/libfmjni.so` under
`MTKOSS_fm_REPLACES`.  Remove those two blobs from the proprietary files
list.  Put only per-phone overrides in `$(MTKOSS_CONFIG)/fm/fm.conf` (see
`CONFIG.md`).  In `BoardConfig.mk` name the stock customer library for the
build-time table extractor, or keep `MTKOSS_SYSROOT` pointing at the phone's
system tree:

```make
MTKOSS_fm_STOCK_LIB := $(LOCAL_PATH)/proprietary/system/lib/libfmcust.so
```

The app-side device-tree patches (internal antenna, frequency units,
power-up on launch) still belong to the device tree.  FM audio routing is
not done by these libraries; the request for the audio HAL is in
`AUDIO.md`.

## Test

```sh
export MTKOSS_TREE=... MTKOSS_SYSROOT=... MTKOSS_PLATFORM=mt6737t
source tools/emu/env.sh
components/fm/tests/run.sh /tmp/fm-test
```

`tests/run.sh <outdir>` builds everything first (generated stock tables, both
replacement libraries with and without `fm.conf`, the emulated `/dev/fm`
shim, the drivers and the ABI probe), then runs the stock `libfmcust.so` /
`libfmjni.so` and the replacements on the same inputs.  It checks the
emulated kernel's answers against the kernel source and the phone's
`mt6627_fm_cust.cfg`, checks every property table row and unknown/unset
values (with and without configuration), checks that `fm.conf` keys override
the defaults, and exits non-zero on any difference in return values, returned
data or the `/dev/fm` syscall trace.  The kernel FM source defaults to
`$MTKOSS_KERNEL_SRC/drivers/misc/mediatek/fmradio`
and can be overridden with `KERNEL_FM_SRC`.

## Known limits and unknowns

- No phone run is claimed: the tests compare stock and replacement under an
  emulated `/dev/fm`, and the kernel source and phone config are checked, but
  RF, RDS content and chip firmware behaviour are models (`SPEC.md` §7).
- Only one `/dev/fm` open per scenario is exercised; `lseek`,
  `FM_IOCTL_STOP_SCAN`, hardware scan, FM transmit and chip register detail
  are not implemented or tested because the stock `libfmjni`/`libfmcust`
  never use them.
- Whether the MT6625L reports DSP ROM v1 (the only non-empty patch/coeff
  pair in the phone tree), whether power-up completes on real hardware, and
  the exact analog-FM mixer path remain to be confirmed on a booted phone.
- `libfmjni` does not route audio; FM playback/capture needs the audio
  component change described in `AUDIO.md`.
