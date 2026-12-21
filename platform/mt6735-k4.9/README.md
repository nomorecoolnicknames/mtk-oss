# platform/mt6735-k4.9 — MT6735 family on the vendor 4.9 kernel line

The kernel ABI of the MT6735/MT6737 family as shipped on MediaTek's 4.9 vendor
kernel (Linux 4.9.188 here). The reference phone for this line is the Meizu M5c
(MT6737M); every value in these headers cites its kernel source line, and the
kernel tree the citations refer to is the phone's own (the tests take it from
`MTKOSS_KERNEL_SRC`).

What this kernel line changes relative to `platform/mt6735-k3.18`:

- The build config (`arch/arm64/configs/m5c_defconfig`) selects
  `CONFIG_MTK_PLATFORM="mt6735"`, so per-chip driver directories use their
  mt6735 variant (`drivers/misc/mediatek/video/mt6735/`, `eccci/mt6735/`,
  `sound/soc/mediatek/mt6735/`).
- The legacy sensor stack is still built (`CONFIG_MTK_SENSOR_SUPPORT=y`,
  `CONFIG_MTK_SENSORS_1_0` is not), but the accelerometer is the mc3410
  (`CONFIG_MTK_MC3410_NEW=y`) instead of the mir3da, and the magnetometer is
  the akm09912.
- CCCI is the eccci driver (`CONFIG_MTK_ECCCI_DRIVER=y`) with the char port
  under `drivers/misc/mediatek/eccci/port/`.
- GPS moved under the connectivity driver: `drivers/misc/mediatek/connectivity/gps/`.
- ION lives at `drivers/staging/android/ion/`; M4U at
  `drivers/misc/mediatek/m4u/` (the 4.9 pipeline driver).
- The display driver is `drivers/misc/mediatek/video/mt6735/videox/`
  (`primary_display.c`, `mtk_disp_mgr.c`).
- There is no `dum-char` driver on this line; see `nvram_kernel.h` for what
  the NVRAM stack uses instead.

Headers present (each cites the 4.9 kernel source per value):

| Header | Component | Status |
|---|---|---|
| `sensors_kernel.h` | sensors | see file |
| `nvram_kernel.h`, `nvram_platform.h` | nvram | see file |
| `ccci_*.h` | ccci | see files |
| `connectivity*.h` | connectivity | see files |
| `gps_*.h` | gps | see files |
| `media_*.h` | media | see files |
| `graphics_*.h` | graphics | see files |
| `hwc*.h` | hwc | see files |
| `audio_*.h` | audio | see files |

Headers of `platform/mt6735-k3.18` without a 4.9 counterpart yet are listed in
the project `NOTES.md`; a component that includes one does not build for this
platform until its header is ported.
