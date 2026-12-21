// SPDX-License-Identifier: Apache-2.0
//
// CCCI sysfs nodes, MediaTek MT6735 family, Linux 4.9 kernel line.
//
// Ported from the 3.18 platform header; every node re-verified against the
// 4.9 kernel source (citations are kernel-relative file:line).
//
// Driver files cited (4.9 tree):
//   drivers/misc/mediatek/ccci_util/ccci_util_lib_sys.c  /sys/kernel/ccci
//     (ccci_util is built via drivers/misc/mediatek/Makefile:101 with
//     CONFIG_MTK_CCCI_DEVICES=y, arch/arm64/configs/m5c_defconfig:1458; objects at
//     drivers/misc/mediatek/ccci_util/Makefile:41-49)
//   drivers/misc/mediatek/boot/mtk_boot_common.c         BOOT class sysfs
//   drivers/misc/mediatek/include/mt-plat/mt_boot_common.h
//   kernel/power/main.c                                 wake_lock nodes
//   drivers/misc/mediatek/ssw/ssw_single_v2/sim_switch.c (not built here)
//
// Changes vs 3.18 that this header absorbs:
//   * The kcfg_setting keys printed by the kernel changed completely (see
//     CCCI_KCFG_KEY_* below).
//   * The ssw driver exists in the tree but is not built: the parent
//     Makefile only descends into ssw/ when CONFIG_CUSTOM_KERNEL_SSW names
//     a non-empty variant (drivers/misc/mediatek/Makefile:108-112) and the
//     defconfig sets it to "" (arch/arm64/configs/m5c_defconfig:1516), so /sys/mtk_ssw/mode is
//     absent.
#ifndef MTKOSS_PLATFORM_MT6735_K49_CCCI_SYSFS_H
#define MTKOSS_PLATFORM_MT6735_K49_CCCI_SYSFS_H

/* The ccci_util kobject is "ccci" under /sys/kernel
 * (CCCI_KOBJ_NAME at drivers/misc/mediatek/ccci_util/ccci_util_lib_sys.c:22,
 * kobject_init_and_add(..., kernel_kobj, CCCI_KOBJ_NAME) at :439-440).
 * Attributes are registered in ccci_default_attrs[] at :375-387. */
#define CCCI_SYSFS_BOOT "/sys/kernel/ccci/boot"         /* ccci_util_lib_sys.c:151 (CCCI_ATTR(boot)) */
#define CCCI_SYSFS_VERSION "/sys/kernel/ccci/version"   /* :260 (CCCI_ATTR(version)) */
#define CCCI_SYSFS_KCFG "/sys/kernel/ccci/kcfg_setting" /* :372 (CCCI_ATTR(kcfg_setting)) */
#define CCCI_SYSFS_MD_EN "/sys/kernel/ccci/md_en"       /* :203 (CCCI_ATTR(md_en)) */

/* Keys printed by kcfg_setting_show()
 * (drivers/misc/mediatek/ccci_util/ccci_util_lib_sys.c:308-370). The 4.9
 * show routine prints "[modem num]:" (:325), "[modem en]:" (:330),
 * "[MTK_ECCCI_C2K]:1" (only when ccci_get_opt_val("opt_eccci_c2k") > 0,
 * :335-338), "[ccci_drv_ver]:V1/V2" (:341-348), "[md_type_fmt]:enum"
 * (:351-355, under CONFIG_MACH_MT6735M) and "total:" (:357-360). The 3.18
 * keys EVDO_DT_SUPPORT and MTK_LTE_DC_SUPPORT are no longer printed.
 * Note: the version attribute reads the ccci_port_ver default 3
 * (ccci_util_lib_sys.c:249); the only in-tree caller of
 * update_ccci_port_ver() is in the unbuilt dual_ccci driver
 * (dual_ccci/ccci_init.c:33), so the value stays 3 on this kernel. */
/* unknown on k4.9: EVDO_DT_SUPPORT is not printed by the 4.9
 * kcfg_setting_show (ccci_util_lib_sys.c:308-370); would be settled by the
 * 4.9 libccci_util query_kcfg_setting contract of the target phone. */
#define CCCI_KCFG_KEY_EVDO_DT "EVDO_DT_SUPPORT"
/* unknown on k4.9: MTK_LTE_DC_SUPPORT is not printed by the 4.9
 * kcfg_setting_show (ccci_util_lib_sys.c:308-370); would be settled by the
 * 4.9 libccci_util query_kcfg_setting contract of the target phone. */
#define CCCI_KCFG_KEY_LTE_DC "MTK_LTE_DC_SUPPORT"
/* 3.18: "MTK_ECCI_C2K"; 4.9 prints "[MTK_ECCCI_C2K]:1"
 * (ccci_util_lib_sys.c:337), and only when the runtime feature opt
 * "opt_eccci_c2k" is > 0 (:335). Note the doubled C in the 4.9 key. */
#define CCCI_KCFG_KEY_ECCI_C2K "MTK_ECCCI_C2K"

/* ssw_sysfs_init() in drivers/misc/mediatek/ssw/ssw_single_v2/sim_switch.c
 * would add a "mtk_ssw" kobject with a "mode" attribute (:69-71, :88-101),
 * but the driver is not built: drivers/misc/mediatek/Makefile:108-112 only
 * descends into ssw/ for a non-empty CONFIG_CUSTOM_KERNEL_SSW, and the
 * defconfig sets it to "" (arch/arm64/configs/m5c_defconfig:1516).
 * unknown on k4.9: /sys/mtk_ssw/mode does not exist on this kernel config;
 * would be settled by a kernel config that names an ssw variant, e.g.
 * CONFIG_CUSTOM_KERNEL_SSW="ssw_single_v2". */
#define CCCI_SYSFS_SSW_MODE "/sys/mtk_ssw/mode"

/* Boot class device "BOOT" (BOOT_DEV_NAME, mt_boot_common.h:35) with the
 * "boot" kobject (BOOT_SYSFS, mt_boot_common.h:36; kobject_init_and_add at
 * drivers/misc/mediatek/boot/mtk_boot_common.c:261-262) under the "BOOT"
 * device (device_create at :253-254, class_create at :246), attribute
 * "boot_mode" (BOOT_SYSFS_ATTR, mt_boot_common.h:37; boot_attr at
 * mtk_boot_common.c:191), printed as "%d\n" (mtk_boot_common.c:170).
 * The same kobject also carries a "md" attribute (mtk_boot_common.c:198,
 * boot_attrs[] at :200-203) that triggers a modem boot on write
 * (:173-181); it has no 3.18 counterpart and no name in the 3.18 header. */
#define CCCI_SYSFS_BOOT_MODE "/sys/class/BOOT/BOOT/boot/boot_mode"
/* META_BOOT is 1 (mt_boot_common.h:20), printed as "%d\n"
 * (mtk_boot_common.c:170). */
#define CCCI_BOOT_MODE_META_CHAR '1'

/* PM wake-lock attributes, kernel/power/main.c:511 (wake_lock) and :528
 * (wake_unlock) via power_attr(); attribute group at :609-610. */
#define CCCI_SYSFS_WAKE_LOCK "/sys/power/wake_lock"
#define CCCI_SYSFS_WAKE_UNLOCK "/sys/power/wake_unlock"

#endif
