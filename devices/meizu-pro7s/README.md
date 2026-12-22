# Meizu Pro 7s (mt6757) — device values for mtk-oss

Second device of mtk-oss: Meizu Pro 7s (M1792L), MT6757CD (Helio P25),
MediaTek kernel 4.4, LineageOS 20 (Android 13) device tree, stock firmware
Flyme 6.1.3.2G (Android 7.0).

- `TARGET_BOARD_PLATFORM := mt6757` -> family `mt6757`, platform directory
  `platform/mt6757-k4.4` (set `MTKOSS_KERNEL_VERSION := 4.4` in BoardConfig.mk).
- Stock blobs for the differential tests: the read-only stock dump
  (system/ with the 32-bit linker and libc, vendor/ blobs under system/vendor/).
  The LOS20 vendor tree ships a subset of the same blobs; where a file exists in
  both, the two copies were compared (see README bitness table below).

## Stock counterpart bitness (32-bit = testable with tools/emu run32)

| Component | Stock file (stock dump path) | Bitness | In LOS20 vendor tree |
|---|---|---|---|
| lights | system/vendor/lib/hw/lights.mt6757.so | 32-bit | no (open AIDL service in device tree) |
| sensors | system/lib64/hw/sensors.mt6757.so (dump), LOS20 lib64/hw/sensors.mt6757.so | 64-bit only | yes (lib64 only) |
| gps | system/vendor/lib/hw/gps.mt6757.so | 32-bit | yes, byte-identical (lib + lib64) |
| nvram | system/vendor/lib/libnvram.so, bin/nvram_daemon | 32-bit | lib same, daemon differs |
| ccci | system/vendor/bin/gsm0710muxd, gsm0710muxdmd2 | 32-bit | yes, differ from dump |
| connectivity | system/vendor/bin/wmt_loader | 64-bit only | yes (lib64), differs |
| gnss | system/vendor/bin/mnld | 32-bit | yes, differs from dump |
| media | system/vendor/lib/libm4u.so, libbwc.so; the same in lib64 | both | yes, byte-identical (lib + lib64) |
| graphics | system/vendor/lib/hw/gralloc.mt6757.so, lib/libged.so, libion_mtk.so | 32-bit | ged same; gralloc, ion_mtk differ |
| hwc | system/vendor/lib/hw/hwcomposer.mt6757.so | 32-bit | no (open forge_hwc.c in device tree) |
| audio | system/vendor/lib/hw/audio.primary.mt6757.so | 32-bit | no (not in proprietary tree) |
| fgauge | system/vendor/bin/fuelgauged | 32-bit | yes, byte-identical |
| ril | system/vendor/lib/mtk-ril.so | 32-bit | yes, byte-identical |

"differs from dump": the LOS20 tree's copy is not byte-identical to the stock
dump's copy (re-built or patched by the port); the differential tests run
against the stock dump copy, which is what the blob replacement must match.

## Configuration files

Per-component `<component>/<name>.conf` files hold the values that differ from
the platform defaults; each README next to them says where the value comes from.
