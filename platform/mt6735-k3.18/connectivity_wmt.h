// SPDX-License-Identifier: Apache-2.0
/* /dev/stpwmt and patch-list ABI.  Kernel: drivers/misc/mediatek/connectivity/common/conn_soc/ */
#pragma once

#include <stdint.h>
#include <sys/ioctl.h>

#include "connectivity_detect.h"

/* linux/pri/wmt_dev.c:2347 (device_create "stpwmt") */
#define CONNECTIVITY_WMT_DEV "/dev/stpwmt"

/* linux/pri/wmt_dev.c:72-88 (WMT_IOC_MAGIC 0xa0 and the request numbers) */
#define WMT_IOC_MAGIC 0xa0
#define WMT_IOCTL_SET_PATCH_NAME _IOW(WMT_IOC_MAGIC, 4, char*)
#define WMT_IOCTL_SET_STP_MODE _IOW(WMT_IOC_MAGIC, 5, int)
#define WMT_IOCTL_LPBK_POWER_CTRL _IOW(WMT_IOC_MAGIC, 7, int)
#define WMT_IOCTL_GET_CHIP_INFO _IOR(WMT_IOC_MAGIC, 12, int)
#define WMT_IOCTL_SET_LAUNCHER_KILL _IOW(WMT_IOC_MAGIC, 13, int)
#define WMT_IOCTL_SET_PATCH_NUM _IOW(WMT_IOC_MAGIC, 14, int)
#define WMT_IOCTL_SET_PATCH_INFO _IOW(WMT_IOC_MAGIC, 15, char*)
#define WMT_IOCTL_PORT_NAME _IOWR(WMT_IOC_MAGIC, 20, char*)
#define WMT_IOCTL_WMT_CFG_NAME _IOWR(WMT_IOC_MAGIC, 21, char*)
#define WMT_IOCTL_WMT_QUERY_CHIPID _IOR(WMT_IOC_MAGIC, 22, int)
#define WMT_IOCTL_WMT_TELL_CHIPID _IOW(WMT_IOC_MAGIC, 23, int)
#define WMT_IOCTL_WMT_COREDUMP_CTRL _IOW(WMT_IOC_MAGIC, 24, int)

/* Not implemented by the 3.18 driver (wmt_dev.c:72-88 ends at request 26; an
 * unknown request takes default -EINVAL at wmt_dev.c:2217-2224).  Kept because
 * the stock launcher probes it to decide whether the kernel powers the chip on. */
#define WMT_IOCTL_GET_APO_FLAG _IOR(WMT_IOC_MAGIC, 28, int)

/* include/wmt_exp.h:174-178 and wmt_dev.c:2087-2097 (WMT_IOCTL_GET_CHIP_INFO
 * argument: 0 = WMTCHIN_CHIPID, 2 = WMTCHIN_FWVER). */
#define WMT_CHIP_INFO_CHIPID 0
#define WMT_CHIP_INFO_FWVER 2

/* core/include/wmt_lib.h:79 (MAX_PATCH_NUM), :129-133 (WMT_PATCH_INFO);
 * copied to/from user at wmt_dev.c:2141 and stored at index seq - 1 at :2155. */
#define WMT_MAX_PATCH_NUM 10
struct wmt_patch_info {
    uint32_t seq;
    uint8_t addr[4];
    char name[256];
};

/* linux/pri/include/wmt_dev.h:20-23 (STP_UART_FULL, STP_BTIF_FULL, STP_SDIO)
 * and core/include/wmt_core.h:93-96 (WMT_FM_I2C, WMT_FM_COMM).  wmt_lib.c:395-428
 * decodes the low nibble as the STP interface and bits 4..7 as the FM strap. */
#define STP_UART_FULL 0x01
#define STP_BTIF_FULL 0x03
#define STP_SDIO 0x04
#define WMT_FM_I2C 1
#define WMT_FM_COMM 2
#define WMT_HIF_FM_SHIFT 4

/* linux/pri/wmt_dev.c:97,1293 and :132,1380 (CFG_WMT_DBG_SUPPORT and
 * CFG_WMT_PROC_FOR_AEE); the thermal manager creates /proc/wmt_tm at
 * drivers/misc/mediatek/thermal/common/thermal_zones/mtk_ts_wmt.c:1667. */
#define CONNECTIVITY_PROC_WMT_DBG "/proc/driver/wmt_dbg"
#define CONNECTIVITY_PROC_WMT_AEE "/proc/driver/wmt_aee"
#define CONNECTIVITY_PROC_WMT_TM "/proc/wmt_tm/wmt_tm"

/* Default firmware folder when the launcher is started without -p (stock
 * 6620_launcher .rodata "/etc/firmware", SPEC.md section 15).  A device can
 * override it at run time with the patch_folder configuration key (CONFIG.md). */
#define CONNECTIVITY_DEFAULT_PATCH_FOLDER "/etc/firmware"

/* Chip-id aliases the launcher applies before choosing the SOC flow (stock
 * 6620_launcher 0x128a-0x13a0, SPEC.md section 11). */
static const struct connectivity_chip_alias connectivity_launcher_aliases[]
        __attribute__((unused)) = {
                {0x0321, CONNECTIVITY_CHIP_FAMILY_6735},
                {0x0335, CONNECTIVITY_CHIP_FAMILY_6735},
                {0x0337, CONNECTIVITY_CHIP_FAMILY_6735},
                {0x0326, CONNECTIVITY_CHIP_FAMILY_6755},
};

/* Chip ids that run the SOC flow in the launcher (stock 6620_launcher
 * 0x12a0-0x130a, SPEC.md section 11). */
static const uint32_t connectivity_launcher_soc_ids[] __attribute__((unused)) = {
        0x6572, 0x6582, 0x6592, 0x8127, 0x6571, 0x6752, 0x6735,
        0x0321, 0x0335, 0x0337, 0x8163, 0x6580, 0x6755, 0x6797,
};

/* Firmware patch prefix for each supported chip id (stock 6620_launcher
 * patch search, SPEC.md section 15). */
struct connectivity_patch_prefix {
    uint32_t chip_id;
    const char* prefix;
};
static const struct connectivity_patch_prefix connectivity_patch_prefixes[]
        __attribute__((unused)) = {
                {0x6572, "ROMv1_patch"},    {0x6582, "ROMv1_patch"},    {0x6592, "ROMv1_patch"},
                {0x8127, "ROMv2_patch"},    {0x6571, "ROMv2_patch"},    {0x0321, "ROMv2_lm_patch"},
                {0x0335, "ROMv2_lm_patch"}, {0x0337, "ROMv2_lm_patch"}, {0x0326, "ROMv2_lm_patch"},
                {0x6735, "ROMv2_lm_patch"}, {0x6752, "ROMv2_lm_patch"}, {0x6755, "ROMv2_lm_patch"},
                {0x6580, "ROMv2_lm_patch"}, {0x8163, "ROMv2_lm_patch"}, {0x6797, "ROMv3_patch"},
};
