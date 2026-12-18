// SPDX-License-Identifier: Apache-2.0
#ifndef MTKOSS_PLATFORM_MT6735_K318_CCCI_SYSFS_H
#define MTKOSS_PLATFORM_MT6735_K318_CCCI_SYSFS_H

/* The ccci_util kobject is "ccci" under /sys/kernel,
 * drivers/misc/mediatek/ccci_util/ccci_util_lib_sys.c:8,618. */
#define CCCI_SYSFS_BOOT "/sys/kernel/ccci/boot"         /* ccci_util_lib_sys.c:128,560-568 */
#define CCCI_SYSFS_VERSION "/sys/kernel/ccci/version"   /* ccci_util_lib_sys.c:150-161,560-568 */
#define CCCI_SYSFS_KCFG "/sys/kernel/ccci/kcfg_setting" /* ccci_util_lib_sys.c:503-557,560-568 */
#define CCCI_SYSFS_MD_EN "/sys/kernel/ccci/md_en"       /* ccci_util_lib_sys.c:131-147,560-568 */

/* Kconfig keys printed by kcfg_setting_show(),
 * drivers/misc/mediatek/ccci_util/ccci_util_lib_sys.c:530-547. */
#define CCCI_KCFG_KEY_EVDO_DT "EVDO_DT_SUPPORT"
#define CCCI_KCFG_KEY_LTE_DC "MTK_LTE_DC_SUPPORT"
#define CCCI_KCFG_KEY_ECCI_C2K "MTK_ECCI_C2K"

/* ssw_sysfs_init() adds "mtk_ssw" under the kernel kobject with a "mode"
 * attribute, drivers/misc/mediatek/ssw/ssw_single_v2/sim_switch.c:76-111. */
#define CCCI_SYSFS_SSW_MODE "/sys/mtk_ssw/mode"

/* boot class device "BOOT" and attribute "boot_mode",
 * drivers/misc/mediatek/include/mt-plat/mt_boot_common.h:22-24,
 * drivers/misc/mediatek/boot/mt_boot_common.c:126-128,205. */
#define CCCI_SYSFS_BOOT_MODE "/sys/class/BOOT/BOOT/boot/boot_mode"
/* META_BOOT is 1 (mt_boot_common.h:7), printed as "%d\n" (mt_boot_common.c:128). */
#define CCCI_BOOT_MODE_META_CHAR '1'

/* PM wake-lock attributes, kernel/power/main.c:536,553,641-642. */
#define CCCI_SYSFS_WAKE_LOCK "/sys/power/wake_lock"
#define CCCI_SYSFS_WAKE_UNLOCK "/sys/power/wake_unlock"

#endif
