// SPDX-License-Identifier: Apache-2.0
/*
 * Userspace layout and framework values shared by MT6735/MT6737 phones with
 * MediaTek's Android framework on a 4.9 kernel.  Per-phone values are read
 * with mtkoss_config_load("nvram"); see components/nvram/CONFIG.md.
 *
 * Most values in this header are userspace (fstab / init.rc / framework)
 * constants, not kernel ABI: the kernel source cannot confirm them, and each
 * group below says what would settle it. Kernel-verifiable values carry
 * file:line citations to the 4.9 tree.
 */
#ifndef MTKOSS_NVRAM_PLATFORM_H
#define MTKOSS_NVRAM_PLATFORM_H

/* Mount points in the platform fstab; the stock library finds them by these
 * names in /data/nvram/fstab.<ro.hardware>. Not defined by the kernel:
 * unchanged from the 3.18 header; would be settled by the target image's
 * fstab.<ro.hardware> and init.<ro.hardware>.rc. The kernel side only
 * provides the underlying eMMC block partitions (/dev/block/mmcblk0pN,
 * drivers/mmc/card/block.c:3285). */
#define NVRAM_MNT_POINT "/nvram"
#define NVDATA_MNT_POINT "/nvdata"
#define MISC_MNT_POINT "/misc"
#define PROINFO_MNT_POINT "/proinfo"

/* unknown on k4.9: the 3.18 values came from the dum-char driver, which
 * created one char device per partition name (3.18
 * drivers/misc/mediatek/dum-char/v2/dumchar.c:986-987); drivers/misc/
 * mediatek/dum-char does not exist in this 4.9 tree and no other driver
 * creates /dev/nvram, /dev/misc or /dev/pro_info (drivers/char/nvram.c is
 * the PC/Atari RTC driver, drivers/char/Kconfig:262-264, not enabled here).
 * The values are kept only so existing code still compiles; do not rely on
 * them. On k4.9 NVRAM partitions are reached as eMMC block devices
 * (/dev/block/mmcblk0pN, drivers/mmc/card/block.c:3285; by-name symlinks
 * are created by userspace ueventd, not the kernel). Would be settled by
 * the target image's ueventd.rc/fstab or by a dum-char port. */
#define NVRAM_DEV_NODE "/dev/nvram"
#define MISC_DEV_NODE "/dev/misc"
#define PROINFO_DEV_NODE "/dev/pro_info"

/* MediaTek framework layout under /data/nvram and /nvdata. Not defined by
 * the kernel: unchanged from the 3.18 header; would be settled by the
 * target image's init.<ro.hardware>.rc and the stock libnvram.so behaviour. */
#define NVRAM_DATA_DIR "/data/nvram"
#define NVRAM_DATA_APCFG_DIR NVRAM_DATA_DIR "/APCFG"
#define NVRAM_DATA_APRDEB_DIR NVRAM_DATA_DIR "/APCFG/APRDEB"
#define NVRAM_DATA_APRDCL_DIR NVRAM_DATA_DIR "/APCFG/APRDCL"
#define NVRAM_DATA_FILE_VER NVRAM_DATA_APRDCL_DIR "/FILE_VER"
#define NVRAM_DATA_BT_ADDR NVRAM_DATA_APRDEB_DIR "/BT_Addr"
#define NVRAM_DATA_MD_NVRAM_DIR NVRAM_DATA_DIR "/md/NVRAM"
#define NVRAM_DATA_FSTAB_FORMAT NVRAM_DATA_DIR "/fstab.%s"
#define NVRAM_DATA_ALLMAP NVRAM_DATA_DIR "/AllMap"
#define NVRAM_DATA_ALLFILE NVRAM_DATA_DIR "/AllFile"
#define NVRAM_RESTORE_FLAG_PATH NVRAM_DATA_DIR "/RestoreFlag"

#define NVDATA_APCFG_DIR NVDATA_MNT_POINT "/APCFG"
#define NVDATA_APRDEB_DIR NVDATA_MNT_POINT "/APCFG/APRDEB"
#define NVDATA_APRDCL_DIR NVDATA_MNT_POINT "/APCFG/APRDCL"
#define NVDATA_FILE_VER NVDATA_APRDCL_DIR "/FILE_VER"
#define NVDATA_MEDIA_DIR NVDATA_MNT_POINT "/media"

/* Android ownership constants. Not defined by the kernel: AID_SYSTEM 1000
 * comes from the userspace android_filesystem_config.h; the net_bt_stack
 * group is a framework/userspace value. Unchanged from the 3.18 header;
 * would be settled by the target image's filesystem config. */
#define NVRAM_GID_SYSTEM 1000
#define NVRAM_GID_NET_BT_STACK 0xbc0

/* Defaults of libnvram_platform.so's callback (log_block 2, resv_block 2,
 * DM_block 1). Not defined by the kernel: they live in the proprietary
 * userspace library. Unchanged from the 3.18 header; would be settled by
 * inspecting the target image's libnvram_platform.so. */
#define NVRAM_PLATFORM_DEFAULT_LOG_BLOCK 2
#define NVRAM_PLATFORM_DEFAULT_RESV_BLOCK 2
#define NVRAM_PLATFORM_DEFAULT_DM_BLOCK 1

/* Android/MediaTek framework property names read by the NVRAM stack. Not
 * defined by the kernel; unchanged from the 3.18 header. */
#define NVRAM_PROP_HARDWARE "ro.hardware"
#define NVRAM_PROP_COMBO_CHIPID "persist.mtk.wcn.combo.chipid"
#define NVRAM_PROP_WIFI_5G "ro.wlan.mtk.wifi.5g"
#define NVRAM_PROP_NVRAM_INIT "service.nvram_init"
#define NVRAM_PROP_CRYPTO_STATE "ro.crypto.state"
#define NVRAM_PROP_VOLD_DECRYPT "vold.decrypt"

/* Platform defaults for the per-phone keys in components/nvram/CONFIG.md. */

/* Matches CONFIG_MTK_PLATFORM="mt6735"
 * (arch/arm64/configs/m5c_defconfig:1284). ro.hardware itself is set by
 * userspace init from the fstab/hardware name. */
#define NVRAM_DEFAULT_HARDWARE "mt6735"

/* unknown on k4.9: the 3.18 default "0x6582" does not match this kernel
 * config, which builds the consys 6735 combo chip
 * (CONFIG_MTK_COMBO_CHIP_CONSYS_6735=y,
 * arch/arm64/configs/m5c_defconfig:1481; CONFIG_MTK_COMBO_BT/GPS/WIFI=y at
 * :1485-1488). The chip id is reported by userspace
 * (persist.mtk.wcn.combo.chipid), not by a fixed kernel constant. Kept at
 * the 3.18 value so existing code still compiles; would be settled by
 * reading the property on the running image. */
#define NVRAM_DEFAULT_COMBO_CHIPID "0x6582"

/* Matches NORMAL_BOOT = 0 (drivers/misc/mediatek/include/mt-plat/
 * mtk_boot_common.h:19), printed by /sys/class/BOOT/BOOT/boot/boot_mode
 * (drivers/misc/mediatek/boot/mtk_boot_common.c:170). */
#define NVRAM_DEFAULT_BOOT_MODE "0"

/* 3.18: "/dev/gsensor /dev/gyroscope /dev/als_ps"; 4.9: "/dev/gsensor
 * /dev/als_ps". /dev/gsensor is registered by the mc3410-new driver
 * (drivers/misc/mediatek/accelerometer/mc3410-new/mc3410.c:3257-3261,
 * misc_register at :3542; CONFIG_MTK_MC3410_NEW=y, defconfig:1450) and
 * /dev/als_ps by the stk3x1x driver
 * (drivers/misc/mediatek/alsps/stk3x1x/stk3x1x.c:4865-4868, misc_register
 * at :5600; CONFIG_MTK_STK3X1X=y, defconfig:1452). /dev/gyroscope has no
 * driver on k4.9: CONFIG_CUSTOM_KERNEL_GYROSCOPE is not set
 * (defconfig:1404) and drivers/misc/mediatek/gyroscope/ contains no chip
 * driver sources. */
#define NVRAM_DEFAULT_SENSOR_NODES "/dev/gsensor /dev/als_ps"

#endif /* MTKOSS_NVRAM_PLATFORM_H */
