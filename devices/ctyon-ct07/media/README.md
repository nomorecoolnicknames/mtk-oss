# Media values for the Ctyon CT07

This phone is an MT6737T with a MediaTek 3.18 kernel and a 32-bit userspace.
Both stock libraries are 32-bit: `libm4u.so` and `libbwc.so`.

`media.conf` holds the phone's run-time values from
`components/media/CONFIG.md`. Every value on this phone equals the MT6735
platform default in `platform/mt6735-k3.18/media_defaults.h`, so the file only
carries comments; a phone that differs lists only its differing keys.

The `libbwc.so` profile tables (sixteen profile ids with their names, platform
SMI/EMI values and default SMI/EMI values) exist only inside the phone's stock
`system/lib/libbwc.so`. They are not stored here: `tools/media-extract.py`
reads them from `$MTKOSS_SYSROOT` at build/test time, or from the file named in
`BoardConfig.mk` as `MTKOSS_media_STOCK_BWC_LIB`. `libm4u.so` has no
stock-only table; its port ids and ioctl ABI are in the kernel headers under
`platform/mt6735-k3.18/media_m4u.h`.

## Another phone

1. Pull its `system/lib/libm4u.so` and `system/lib/libbwc.so` and point
   `MTKOSS_SYSROOT` at its system tree (or name the stock `libbwc.so` in
   `BoardConfig.mk` as `MTKOSS_media_STOCK_BWC_LIB`). Run
   `tools/media-extract.py --sysroot ... --out-dir ...` and check that the
   generated profile table has its values.
2. Check `BWC_MONITOR::get_smi_bw_state` and
   `BWC_MONITOR::query_hwc_max_pixel` in its stock `libbwc.so` (or observe
   their return values) and write any difference from `0x7e9000` /
   `0xdd7c00` into its `media.conf` as documented in
   `components/media/CONFIG.md`.
3. Check that its kernel is the 3.18 MT6735-family M4U/SMI/EMI driver
   (`drivers/misc/mediatek/m4u/2.0`, `smi`, `emi_bwl`); the device nodes,
   ioctls, structures and sysfs attributes are in
   `platform/mt6735-k3.18/media_m4u.h` and `media_bwc.h` with the kernel
   lines they come from. If its stock libraries were built for another port
   map or ioctl ABI, update the platform headers before building.
4. Copy this directory, edit `media.conf`, and run
   `components/media/tests/run.sh`.
