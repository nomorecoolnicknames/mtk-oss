// SPDX-License-Identifier: Apache-2.0
/*
 * Userspace layout and framework values shared by MT6735/MT6737 phones with
 * MediaTek's Android framework on a 3.18 kernel.  Per-phone values are read
 * with mtkoss_config_load("nvram"); see components/nvram/CONFIG.md.
 */
#ifndef MTKOSS_NVRAM_PLATFORM_H
#define MTKOSS_NVRAM_PLATFORM_H

/* Mount points in the platform fstab; the stock library finds them by these
 * names in /data/nvram/fstab.<ro.hardware>.  MediaTek MT6735 fstab:
 * /dev/block/mmcblk0p18 /nvdata (fstab.mt6735:18),
 * /dev/block/mmcblk0p2 /nvram (fstab.mt6735:26),
 * /dev/block/mmcblk0p1 /proinfo (fstab.mt6735:27),
 * /dev/block/mmcblk0p6 /misc (fstab.mt6735:29). */
#define NVRAM_MNT_POINT "/nvram"
#define NVDATA_MNT_POINT "/nvdata"
#define MISC_MNT_POINT "/misc"
#define PROINFO_MNT_POINT "/proinfo"

/* Character devices created by the dumchar driver when CONFIG_MTK_DUM_CHAR is
 * on: drivers/misc/mediatek/dum-char/Kconfig:1-2, Makefile:170,
 * dum-char/v2/dumchar.c:986-987 creates one device per partition name and
 * partition_define.h:13-27 names NVRAM, PRO_INFO and MISC.  Used only when the
 * eMMC partitions are not mounted; the 3.18 defconfig leaves the driver off
 * (arch/arm64/configs/ct07_go_defconfig has no CONFIG_MTK_DUM_CHAR). */
#define NVRAM_DEV_NODE "/dev/nvram"
#define MISC_DEV_NODE "/dev/misc"
#define PROINFO_DEV_NODE "/dev/pro_info"

/* MediaTek framework layout: init.mt6735.rc:110 links /data/nvram to /nvdata
 * and :111 creates /nvdata/media; the stock libraries use the same APCFG
 * subdirectories under both names. */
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

/* Android ownership constants: AID_SYSTEM is 1000
 * (system/core/libcutils/include/private/android_filesystem_config.h:55);
 * the reference framework's net_bt_stack group is 0xbc0 (3008) on the stock
 * 6.0 image (SPEC.md, nvram on Check_UpdateStatus). */
#define NVRAM_GID_SYSTEM 1000
#define NVRAM_GID_NET_BT_STACK 0xbc0

/* Defaults of libnvram_platform.so's callback (SPEC.md, libnvram_platform.so:
 * log_block 2, resv_block 2, DM_block 1).  They are the same on the MT6735
 * stock images seen so far; a phone may override them in nvram.conf. */
#define NVRAM_PLATFORM_DEFAULT_LOG_BLOCK 2
#define NVRAM_PLATFORM_DEFAULT_RESV_BLOCK 2
#define NVRAM_PLATFORM_DEFAULT_DM_BLOCK 1

/* Android/MediaTek framework property names read by the NVRAM stack. */
#define NVRAM_PROP_HARDWARE "ro.hardware"
#define NVRAM_PROP_COMBO_CHIPID "persist.mtk.wcn.combo.chipid"
#define NVRAM_PROP_WIFI_5G "ro.wlan.mtk.wifi.5g"
#define NVRAM_PROP_NVRAM_INIT "service.nvram_init"
#define NVRAM_PROP_CRYPTO_STATE "ro.crypto.state"
#define NVRAM_PROP_VOLD_DECRYPT "vold.decrypt"

/* Platform defaults for the per-phone keys in components/nvram/CONFIG.md. */
#define NVRAM_DEFAULT_HARDWARE "mt6735"
#define NVRAM_DEFAULT_COMBO_CHIPID "0x6582"
#define NVRAM_DEFAULT_BOOT_MODE "0"
#define NVRAM_DEFAULT_SENSOR_NODES "/dev/gsensor /dev/gyroscope /dev/als_ps"

#endif /* MTKOSS_NVRAM_PLATFORM_H */
