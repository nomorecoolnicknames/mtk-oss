// SPDX-License-Identifier: Apache-2.0
/* /dev/stpwmt and patch-list ABI, 4.9 kernel.
 * Kernel: drivers/misc/mediatek/connectivity/common/conn_soc/
 * (linux/pri/wmt_dev.c, linux/pri/include/wmt_dev.h, core/include/wmt_lib.h,
 * core/include/wmt_core.h, core/wmt_lib.c, include/wmt_exp.h).
 */
#pragma once

#include <stdint.h>
#include <sys/ioctl.h>

#include "connectivity_detect.h"

/* wmt_dev.c:2338 (class_create "stpwmt"), :2341 (device_create "stpwmt");
 * driver name "mtk_stp_wmt" at wmt_dev.c:101, major 190 at :93.
 * 3.18 cited wmt_dev.c:2347 for the device_create. */
#define CONNECTIVITY_WMT_DEV "/dev/stpwmt"

/* wmt_dev.c:73-89 (WMT_IOC_MAGIC 0xa0 and the request numbers).
 * Requests 4,5,7,12,13,14,15,20,21,22,23,24 are identical to 3.18.
 * Requests 6, 8, 25, 26 are defined in the 4.9 driver but were not listed
 * in the 3.18 header; they are added below. */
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

/* New on k4.9 relative to the 3.18 header (all defined at wmt_dev.c:76-89):
 * WMT_IOCTL_FUNC_ONOFF_CTRL (:76, handled :1918-1931: arg bit 31 set ->
 * mtk_wcn_wmt_func_on(arg & 0xF), else func_off), WMT_IOCTL_LPBK_TEST
 * (:78, handled :1951-2015), WMT_IOCTL_SEND_BGW_DS_CMD (:88, handled
 * :2167-2210), WMT_IOCTL_ADIE_LPBK_TEST (:89, handled :2017-2058). */
#define WMT_IOCTL_FUNC_ONOFF_CTRL _IOW(WMT_IOC_MAGIC, 6, int)
#define WMT_IOCTL_LPBK_TEST _IOWR(WMT_IOC_MAGIC, 8, char*)
#define WMT_IOCTL_SEND_BGW_DS_CMD _IOW(WMT_IOC_MAGIC, 25, char*)
#define WMT_IOCTL_ADIE_LPBK_TEST _IOWR(WMT_IOC_MAGIC, 26, char*)

/* Handler coverage in the 4.9 driver (switch at wmt_dev.c:1869-2215):
 * implemented requests are 4,5,6,7,8,12,13,14,15,22,24,25,26 plus the raw
 * (unencoded) commands 10 and 11 (firmware coredump start/end,
 * wmt_dev.c:2060-2079). WMT_IOCTL_PORT_NAME (20), WMT_IOCTL_WMT_CFG_NAME
 * (21) and WMT_IOCTL_WMT_TELL_CHIPID (23) are DEFINED but have no case in
 * the switch, so they fall through to the default -EINVAL at
 * wmt_dev.c:2211-2214 (the compat handler switch at :2224-2247 forwards
 * 20 and 21 at :2234-2239 into the same default). */

/* Not implemented by the 4.9 driver either: no WMT_IOCTL_GET_APO_FLAG
 * definition exists in wmt_dev.c (the list at :73-89 ends at request 26)
 * and request 28 has no case, so probing it takes the default -EINVAL at
 * wmt_dev.c:2211-2214. Kept because the stock launcher probes it to decide
 * whether the kernel powers the chip on. 3.18: same situation. */
#define WMT_IOCTL_GET_APO_FLAG _IOR(WMT_IOC_MAGIC, 28, int)

/* WMT_IOCTL_GET_CHIP_INFO argument selectors, handled at wmt_dev.c:2081-2091
 * (arg 0 -> WMTCHIN_CHIPID, 1 -> WMTCHIN_HWVER, 2 -> WMTCHIN_FWVER).
 * The ENUM_WMTCHIN_TYPE_T values themselves are at wmt_exp.h:174-179
 * (WMTCHIN_CHIPID=0, WMTCHIN_HWVER=1, WMTCHIN_MAPPINGHWVER=2,
 * WMTCHIN_FWVER=3); note the ioctl argument 2 selects the enum entry
 * WMTCHIN_FWVER whose own value is 3. Identical to 3.18; HWVER added. */
#define WMT_CHIP_INFO_CHIPID 0
#define WMT_CHIP_INFO_HWVER 1
#define WMT_CHIP_INFO_FWVER 2

/* wmt_lib.h:79 (MAX_PATCH_NUM 10), enforced at wmt_dev.c:2104-2110;
 * wmt_lib.h:129-133 (WMT_PATCH_INFO: UINT32 dowloadSeq, UINT8 addRess[4],
 * UINT8 patchName[256] -- 264 bytes, same layout as 3.18); copied from
 * user at wmt_dev.c:2135 and stored at index seq - 1 at :2149. */
#define WMT_MAX_PATCH_NUM 10
struct wmt_patch_info {
    uint32_t seq;
    uint8_t addr[4];
    char name[256];
};

/* wmt_dev.h:20-23 (STP_UART_FULL 0x01, STP_UART_MAND 0x02, STP_BTIF_FULL
 * 0x03, STP_SDIO 0x04 -- STP_UART_MAND was not listed in the 3.18 header)
 * and wmt_core.h:93-98 (WMT_FM_I2C 1, WMT_FM_COMM 2).
 * wmt_lib.c:394-428 (wmt_lib_set_hif) decodes the low nibble as the STP
 * interface (:399), bits 4..7 as the FM strap (:418) and bits 8..31 as the
 * UART baud for STP_UART_FULL (:402). Identical to 3.18. */
#define STP_UART_FULL 0x01
#define STP_UART_MAND 0x02
#define STP_BTIF_FULL 0x03
#define STP_SDIO 0x04
#define WMT_FM_I2C 1
#define WMT_FM_COMM 2
#define WMT_HIF_FM_SHIFT 4

/* wmt_dev.c:98 (WMT_DBG_PROCNAME "driver/wmt_dbg", proc_create at :1294,
 * mode 0664) and :133 (WMT_AEE_PROCNAME "driver/wmt_aee", proc_create at
 * :1381); both guarded by CFG_WMT_DBG_SUPPORT / CFG_WMT_PROC_FOR_AEE,
 * wmt_dev.h:25-26. Identical to 3.18 (3.18 cited wmt_dev.c:97,1293 and
 * :132,1380). */
#define CONNECTIVITY_PROC_WMT_DBG "/proc/driver/wmt_dbg"
#define CONNECTIVITY_PROC_WMT_AEE "/proc/driver/wmt_aee"

/* unknown on k4.9: the 3.18 path /proc/wmt_tm/wmt_tm no longer exists.
 * The 4.9 wmt thermal zone (drivers/misc/mediatek/thermal/common/
 * thermal_zones/mtk_ts_wmt.c, built under CONFIG_THERMAL with
 * CONFIG_MTK_COMBO_WIFI, thermal_zones/Makefile:54) registers
 * /proc/wmt_tm/tx_thro and /proc/wmt_tm/tx_thro_limit
 * (mtk_ts_wmt.c:1702-1709) and moves the control entries to
 * /proc/driver/thermal/: tzwmt (:1717), clwmt_pid (:1723), clwmt_val
 * (:1729), clwmt_wfdstat (:1735), wifi_in_soc (:1741). The 3.18 value is
 * kept only so existing code compiles -- the stock loader's chown of this
 * path fails on 4.9 and is ignored (components/connectivity/SPEC.md
 * section 5). Would be settled by checking which node the userspace
 * thermal manager opens on the 4.9 line. */
#define CONNECTIVITY_PROC_WMT_TM "/proc/wmt_tm/wmt_tm"

/* Default firmware folder when the launcher is started without -p (stock
 * 6620_launcher, components/connectivity/SPEC.md section 15). Userspace
 * default, not kernel source on either line; carried over unchanged.
 * A device can override it at run time with the patch_folder
 * configuration key (components/connectivity/CONFIG.md). */
#define CONNECTIVITY_DEFAULT_PATCH_FOLDER "/etc/firmware"

/* Chip-id aliases the launcher applies before choosing the SOC flow (stock
 * 6620_launcher, SPEC.md section 11). Userspace launcher table; the raw
 * ids are the SOC revision ids the kernel reports (see
 * connectivity_detect.h). Carried over unchanged from 3.18. */
static const struct connectivity_chip_alias connectivity_launcher_aliases[]
        __attribute__((unused)) = {
                {0x0321, CONNECTIVITY_CHIP_FAMILY_6735},
                {0x0335, CONNECTIVITY_CHIP_FAMILY_6735},
                {0x0337, CONNECTIVITY_CHIP_FAMILY_6735},
                {0x0326, CONNECTIVITY_CHIP_FAMILY_6755},
};

/* Chip ids that run the SOC flow in the launcher (stock 6620_launcher,
 * SPEC.md section 11). Userspace table; kernel anchors for the family ids:
 * common_drv_init.c:95-105 (do_soc_common_drv_init cases) and wmt_core.c:783-795
 * (chipid -> wmt_ic_ops_soc switch, which lists the raw revision ids
 * 0x0279/0x0326/0x0321/0x0335/0x0337 alongside 0x6572/0x6582/0x6592/0x8127/
 * 0x6571/0x6752/0x8163/0x6580). Carried over unchanged from 3.18. */
static const uint32_t connectivity_launcher_soc_ids[] __attribute__((unused)) = {
        0x6572, 0x6582, 0x6592, 0x8127, 0x6571, 0x6752, 0x6735,
        0x0321, 0x0335, 0x0337, 0x8163, 0x6580, 0x6755, 0x6797,
};

/* Firmware patch prefix for each supported chip id (stock 6620_launcher
 * patch search, SPEC.md section 15). Userspace table, not kernel source on
 * either line; carried over unchanged from 3.18. */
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
