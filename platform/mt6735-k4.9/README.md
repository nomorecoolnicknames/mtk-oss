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
| `sensors_kernel.h` | sensors | replaced: differential suite passes against the M5c stock HAL |
| `nvram_kernel.h`, `nvram_platform.h` | nvram | replaced: differential suite passes against the M5c stock libraries and daemon |
| `ccci_*.h` | ccci | replaced: all seven suites pass against the M5c stock files (`muxreport` and `md_ctrl` as 64-bit programs, the rest 32-bit). Two documented differences: the Android 7 `ccci_mdinit` exits when the NVRAM never gets ready and ours boots the modem, and ours probes the modem image types the 4.9 kernel added (`components/ccci/SPEC.md` section 7 of ccci_mdinit). Not run on the phone |
| `connectivity*.h` | connectivity | replaced: loader and launcher differential tests pass against the M5c ELF64 stock under `run64` (28/28 cases); Bluetooth side passes 32-bit; SOC chip id 0x0335 (MT6735M) |
| `gps_*.h` | gps | kernel driver matches the header (suite kernel audit passes on the M5c tree); differential suite passes against the phone's own stock HAL (Flyme blob, same build family as the CT07 one — SPEC.md §10); the lineage-20 target builds a different-generation RPC module from the MTK gps_hal source drop in that slot — porting to it is mapped in SPEC.md §10, not done; mnld generation choice on the target unknown |
| `media_*.h` | media | replaced, 32-bit libraries only: the differential suite passes against the M5c stock files. The stock `libbwc.so` sends the scenario numbers and the 28-byte MMDVFS command of the 3.18 kernel; ours converts both for 4.9 (`components/media/SPEC.md` part 8). The 64-bit `libm4u.so` and `libbwc.so` of the phone are not covered |
| `graphics_*.h` | graphics | replaced: full differential suite passes against the M5c stock (ION contract 49 cases, libion_mtk API, all gralloc scenarios, ged/gpu_aux, memtrack with and without conf, ui_ext); header declares the 32-bit userspace struct view (evidence in `components/graphics/M5C-ION-FINDINGS.md`); emulator citations and policies platform-driven; deliberate differences in `components/graphics/SPEC.md` §10 |
| `hwc*.h` | hwc | not ported, proven: the M5c userspace is 64-bit and its stock composer (ELF64) speaks the 3.18 display ABI, which this kernel serves only partially — SET_OUTPUT_BUFFER (207/72) and INSERT_SESSION_BUFFERS (219/16) match no case label and return -1, and the shim-served present fence comes back with swapped fd/index members; the 32-bit blob's pixel path is unserved entirely (-ENOTTY, no vfs fallback to the native handler). No differential test can pass for any ABI view the kernel serves; the target builds the device tree's open `forge_hwc.c` (native 4.9 ABI) instead. Component still compiles against these headers; `tests/run.sh` on the M5c runs the ABI-gap proof (`components/hwc/SPEC.md` §14) |
| `audio_*.h` | audio | not ported: the headers are here, the device test world (mixer paths, kernel configuration) is missing |
| - | lights | not replaced: the M5c stock HAL is another implementation (`components/lights/SPEC.md` §13) |
| `fgauge_kernel.h` | fgauge | replaced: suite passes against the M5c stock pair; the kernel has gauge version 10 and computes the charge itself, so the daemon has nothing to do |
| `fm_*.h` | fm | replaced: suite passes against the M5c stock libraries; the FM driver interface is the same as on 3.18 |
| `stubs_kernel.h` | stubs | replaced: `libaed` returns the same values as the M5c stock one; `libmrdump` and `libperfservicenative` are compared by symbol set only, as on the CT07 |
| - | thermal | not ported: the M5c has only `thermal_manager`, and unlike on the CT07 it has a policy file to load (`/system/etc/.tp/thermal.conf`) |
| `gnss_releases.h` | gnss | replaced: every frame the daemon sends equals that of the Android 7 `mnld` + `libmnl.so` for the chip ids 0x0321, 0x0335 (this phone) and 0x0337; the phone's factory `libmnl.so` is the same file as the CT07's and is tested there for the same ids. Not run on the phone. The receive decoders are compared with the Android 6 library only |

An empty file under `devices/meizu-m5c/` means that nothing is set for the phone, not that the
component was tested on it; this table says what was.

A component that includes a header missing here does not build for this platform until the header
is ported.
