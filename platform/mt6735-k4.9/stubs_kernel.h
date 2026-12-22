// SPDX-License-Identifier: Apache-2.0
#ifndef MTKOSS_STUBS_KERNEL_H
#define MTKOSS_STUBS_KERNEL_H

/*
 * Kernel ABI and platform defaults for the stub libraries on MT6735/MT6737
 * with the 4.9 kernel. Line references are to that kernel tree:
 *   drivers/misc/mediatek/aee/aed/aed-main.c
 *   drivers/misc/mediatek/aee/aed/aed.h
 *   drivers/misc/mediatek/aee/common/reboot-reason.c
 *   drivers/misc/mediatek/aee/mrdump/mrdump_full.c
 *   drivers/misc/mediatek/include/mt-plat/mrdump.h
 *   drivers/misc/mediatek/aee/ipanic/ipanic.h
 *   drivers/misc/mediatek/aee/Kconfig
 *   drivers/misc/mediatek/boot/mtk_boot_common.c
 *   drivers/misc/mediatek/include/mt-plat/mtk_boot_common.h
 *   drivers/misc/mediatek/base/power/spm_v1/mt_spm.c
 *   drivers/power/supply/mediatek/battery_common.c
 *   drivers/android/binder.c
 *   fs/proc/base.c, fs/proc/inode.c, fs/kernfs/file.c, include/linux/poll.h
 */

/* AED creates these two misc devices in aed_init() and the misc core puts them
 * at /dev/<name> (aed-main.c:2620-2624,2661 and :2628-2632,2667). */
#define STUBS_AED_DEV_EE "/dev/aed0"
#define STUBS_AED_DEV_KE "/dev/aed1"

/* /proc/aed is created by proc_mkdir() (aed-main.c:2554). The current
 * exception coredump entry is created with mode 0400 at :2570; its name is
 * aed-main.c:163 and the creator macro is aed.h:217-220.  The reboot reason
 * entry is created 0444 (reboot-reason.c:40,87-90). */
#define STUBS_AED_PROC_DIR "/proc/aed"
#define STUBS_AED_PROC_EE_COREDUMP STUBS_AED_PROC_DIR "/current-ee-coredump"
#define STUBS_AED_PROC_REBOOT_REASON STUBS_AED_PROC_DIR "/reboot-reason"

/* The stock libaed reads persist.mtk.aee.mode (default "0") and maps it to a
 * mode; 4 is the measured result for the default.  The mapping of other
 * values is not known, so the stub takes the resulting value from stubs.conf
 * (CONFIG.md) with these defaults. */
#define STUBS_AEE_MODE_PROPERTY "persist.mtk.aee.mode"
#define STUBS_DEFAULT_AEE_MODE 4
#define STUBS_DEFAULT_AEE_CUSTOMER_BUILT 1

/* MRDUMP: its sysfs group is created under /sys/module/mrdump
 * (mrdump_full.c:400-402); the version attribute is mode 0600 and prints
 * MRDUMP_GO_DUMP and a newline (mrdump_full.c:378-385; mrdump.h:40, MRDUMP04 on
 * 3.18).  Built only with CONFIG_MTK_AEE_MRDUMP, which the Meizu M5c kernel
 * leaves unset. */
#define STUBS_MRDUMP_MODULE_NAME "mrdump"
#define STUBS_MRDUMP_SYSFS_DIR "/sys/module/mrdump"
#define STUBS_MRDUMP_VERSION_ATTR STUBS_MRDUMP_SYSFS_DIR "/version"
#define STUBS_MRDUMP_PARAM_LBAOOO_ATTR STUBS_MRDUMP_SYSFS_DIR "/parameters/lbaooo"
#define STUBS_MRDUMP_PARAM_FSTYPE_ATTR STUBS_MRDUMP_SYSFS_DIR "/parameters/fstype"
#define STUBS_MRDUMP_PARAM_ENABLE_ATTR STUBS_MRDUMP_SYSFS_DIR "/parameters/enable"
#define STUBS_MRDUMP_PARAM_DEVICE_ATTR STUBS_MRDUMP_SYSFS_DIR "/parameters/device"
#define STUBS_MRDUMP_GO_DUMP "MRDUMP08"

/* The expdb partition label (ipanic.h:23) and its path when the GPT scheme is
 * enabled (ipanic.h:24-28).  The reference board exposes the by-name link
 * under both spellings of the msdc0 device (vz6737t_35g_a_m0.dts:20-27);
 * the stock libmrdump probes both paths. */
#define STUBS_MRDUMP_EXPDB_LABEL "expdb"
#define STUBS_MRDUMP_EXPDB_PATH "/dev/block/platform/mtk-msdc.0/by-name/expdb"
#define STUBS_MRDUMP_EXPDB_PATH_MSDC0 "/dev/block/platform/mtk-msdc.0/11230000.msdc0/by-name/expdb"
#define STUBS_MRDUMP_EXPDB_PATH_MSDC0_UPPER \
    "/dev/block/platform/mtk-msdc.0/11230000.MSDC0/by-name/expdb"

/* Boot mode class/device/attribute names (mtk_boot_common.h:33-35); the
 * attribute is 0644, shows get_boot_mode() with a newline and its store
 * returns the written count (mtk_boot_common.c:170,180,191,247-253).
 * NORMAL_BOOT is 0 (mtk_boot_common.h:18-19). */
#define STUBS_BOOT_MODE_ATTR "/sys/class/BOOT/BOOT/boot/boot_mode"
#define STUBS_BOOT_MODE_NORMAL 0
#define STUBS_DEFAULT_BOOT_MODE_TEXT "0"

/* Binder devices are created from CONFIG_ANDROID_BINDER_DEVICES ("binder,
 * hwbinder,vndbinder" in the M5c defconfig; binder.c:200-201,6988-6993).  The PerfService binder name is a framework service,
 * and getPackName follows /proc/<pid>/cmdline (fs/proc/base.c:202). */
#define STUBS_BINDER_DEVICE "/dev/binder"
#define STUBS_BINDER_DEVICE_NAME "binder"
#define STUBS_PERF_SERVICE_NAME "PerfService"
#define STUBS_PROC_CMDLINE_FMT "/proc/%d/cmdline"

/* Kernel surfaces of the dead daemons listed in REMOVED.md: BatteryNotify is a
 * 0664 device attribute of the mt-battery platform device
 * (battery_common.c:4593,4800,4964); /dev/spm is the SPM detect
 * character device whose read returns 0 unconditionally
 * (spm_v1/mt_spm.c:149-150,1021-1027). */
#define STUBS_BATTERY_NOTIFY_ATTR "/sys/devices/platform/mt-battery/BatteryNotify"
#define STUBS_SPM_DEV "/dev/spm"

/* Defaults of the VFS for nodes without a handler of their own: poll reports
 * DEFAULT_POLLMASK, ioctl returns -ENOTTY (fs/proc/inode.c, fs/kernfs/file.c,
 * include/linux/poll.h). */
#define STUBS_DEFAULT_POLLMASK_TEXT "POLLIN"

#endif /* MTKOSS_STUBS_KERNEL_H */
