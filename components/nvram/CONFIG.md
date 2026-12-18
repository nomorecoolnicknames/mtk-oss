# NVRAM configuration

Per-phone values are read at run time with `mtkoss_config_load("nvram")` from
`/vendor/etc/mtkoss/nvram.conf` (the file copied from
`devices/<vendor>-<device>/nvram/nvram.conf`).  A missing file or key gives the
platform default from `platform/mt6735-k3.18/nvram_platform.h`, which is the
value the reference MT6735/MT6737 world uses.  Format: `key = value`, `#`
comments, later lines win.

## Runtime keys

| key | type | default | meaning | how to find it on a phone |
|---|---|---|---|---|
| `log_block` | integer | `2` | Block count of the raw `nvram` partition's backup log area returned by `libnvram_platform`'s callback. | `SPEC.md` (libnvram_platform) or the backup map of the phone's `nvram` partition; matches the stock `libnvram_platform.so`. |
| `resv_block` | integer | `2` | Reserved block count in the same backup layout. | Same as `log_block`. |
| `dm_block` | integer | `1` | DM block count in the same backup layout. | Same as `log_block`. |
| `fallback_nvram_node` | string | `/dev/nvram` | Character node for the raw nvram partition when eMMC partitions are not mounted. | Kernel defconfig (`CONFIG_MTK_DUM_CHAR`) and `/dev` or the partition table (`/proc/dumchar_info`). |
| `fallback_misc_node` | string | `/dev/misc` | Character node for the misc partition in the same fallback path. | Same as `fallback_nvram_node`. |
| `fallback_proinfo_node` | string | `/dev/pro_info` | Character node for the proinfo partition in the same fallback path. | Same as `fallback_nvram_node`. |
| `system_gid` | integer | `1000` | Group id of `/data/nvram` expected by `Check_UpdateStatus`. | `stat -c %g /data/nvram` or `getent group system`. |
| `net_bt_stack_gid` | integer | `3008` (`0xbc0`) | Group id of `APCFG/APRDEB/BT_Addr` expected by `Check_UpdateStatus`. | `stat -c %g /data/nvram/APCFG/APRDEB/BT_Addr` or `getent group net_bt_stack`. |

## Phone-world keys used by the tests

The component itself reads these from the Android properties, the boot-mode
sysfs file and `libhwm`; the differential test world reads them from
`nvram.conf` so the same tests can model another phone.

| key | type | default | meaning | how to find it on a phone |
|---|---|---|---|---|
| `hardware` | string | `mt6735` | Value of `ro.hardware`; selects `/data/nvram/fstab.<hardware>`. | `getprop ro.hardware`. |
| `combo_chipid` | string | `0x6582` | Value of `persist.mtk.wcn.combo.chipid`; selects the BT radio default record. | `getprop persist.mtk.wcn.combo.chipid`. |
| `boot_mode` | string | `0` | Content of `/sys/class/BOOT/BOOT/boot/boot_mode`; normal boot is `0`, factory/meta boot is `5`. | `cat /sys/class/BOOT/BOOT/boot/boot_mode` in normal boot. |
| `sensor_nodes` | space-separated strings | `/dev/gsensor /dev/gyroscope /dev/als_ps` | Sensor device nodes the platform's kernel can create; the reference phone's kernel builds only `/dev/gsensor`. | `ls /dev/gsensor /dev/gyroscope /dev/als_ps` or the kernel defconfig (`ct07_go_defconfig` style sensor options). |

## Build-time data extraction

The record table, default records and per-chip BT defaults exist only inside
the phone's stock `libcustom_nvram.so`.  They are generated at build time by
`tools/nvram-extract-defaults.py` and are never committed.  Name the stock file
in `BoardConfig.mk`:

    MTKOSS_nvram_STOCK_LIB := $(LOCAL_PATH)/proprietary/system/lib/libcustom_nvram.so

The script writes `records.c` and `extra_defaults.c` into
`$(TARGET_OUT_INTERMEDIATES)/nvram-generated`.  Tests use the same script from
`$MTKOSS_SYSROOT/system/lib/libcustom_nvram.so`.

`libfile_op.so` and `libhwm.so` have no open replacement; `nvram_daemon` links
them. They are installed as prebuilt modules from the phone's own files in
`MTKOSS_nvram_STOCK_DIR` (BoardConfig.mk), or `$MTKOSS_SYSROOT/system/lib`.
