// SPDX-License-Identifier: Apache-2.0
/*
 * Kernel ABI used by the NVRAM stack on MT6735/MT6737 with a 4.9 kernel.
 * Every value cites the kernel file and line it comes from.
 *
 * Driver files cited (4.9 tree):
 *   include/uapi/mtd/mtd-abi.h, drivers/mtd/mtdchar.c
 *   drivers/misc/mediatek/auxadc/mtk_auxadc.c
 *   drivers/misc/mediatek/boot/mtk_boot_common.c
 *   drivers/misc/mediatek/include/mt-plat/mtk_boot_common.h
 *   drivers/misc/mediatek/accelerometer/mc3410-new/mc3410.c
 *   drivers/misc/mediatek/hwmon/include/sensors_io.h
 *   drivers/char/nvram.c, drivers/char/Kconfig
 *   drivers/mmc/card/block.c
 *
 * Note: the 3.18 dum-char driver (drivers/misc/mediatek/dum-char/) does not
 * exist in this 4.9 tree, and no other driver creates /dev/nvram, /dev/misc
 * or /dev/pro_info character devices or emulates MTD geometry for the eMMC
 * partitions (drivers/char/nvram.c is the PC/Atari RTC NVRAM driver, which
 * depends on ATARI || X86 || RTC_DRV_CMOS || GENERIC_NVRAM --
 * drivers/char/Kconfig:262-264 -- none of which this config sets). NVRAM
 * storage is reached through the eMMC block partitions
 * (drivers/mmc/card/block.c:3285, CONFIG_MMC_BLOCK=y at
 * arch/arm64/configs/m5c_defconfig:3108).
 */
#ifndef MTKOSS_NVRAM_KERNEL_H
#define MTKOSS_NVRAM_KERNEL_H

#include <errno.h>
#include <stdint.h>
#include <sys/ioctl.h>

/* MTD user ABI, include/uapi/mtd/mtd-abi.h:25-28, 126-134. Layout identical
 * to 3.18. Caveat: CONFIG_MTD=y (arch/arm64/configs/m5c_defconfig:1097) but
 * no MTD chip driver is enabled (CONFIG_MTD_NAND not set at defconfig:1161,
 * no CFI/SPI-NOR), so no /dev/mtd* node exists; MEMGETINFO/MEMERASE are only
 * implemented by the generic drivers/mtd/mtdchar.c. */
struct erase_info_user {
    uint32_t start;
    uint32_t length;
};

struct mtd_info_user {
    uint8_t type;
    uint32_t flags;
    uint32_t size;
    uint32_t erasesize;
    uint32_t writesize;
    uint32_t oobsize;
    uint64_t padding;
};

/* include/uapi/mtd/mtd-abi.h:97, 102. */
#define NVRAM_MTD_TYPE_NANDFLASH 4
#define NVRAM_MTD_FLAG_WRITEABLE 0x400

/* include/uapi/mtd/mtd-abi.h:157, 159. */
#define MEMGETINFO _IOR('M', 1, struct mtd_info_user)
#define MEMERASE _IOW('M', 2, struct erase_info_user)

/* unknown on k4.9: the 3.18 values came from the dum-char driver's MEMGETINFO
 * emulation (3.18 drivers/misc/mediatek/dum-char/v2/dumchar.c:617-664), and
 * drivers/misc/mediatek/dum-char does not exist in this 4.9 tree; no driver
 * here reports an MTD geometry for the NVRAM partitions (CONFIG_MTD_NAND is
 * not set, arch/arm64/configs/m5c_defconfig:1161). The 3.18 values are kept
 * below only so existing code still compiles; do not rely on them. Would be
 * settled by the eMMC partition geometry read from the block device
 * (BLKSSZGET/BLKGETSIZE64 on /dev/block/mmcblk0pN, node naming at
 * drivers/mmc/card/block.c:3285) or by a dum-char port. */
#define NVRAM_MTD_ERASE_SIZE (128 * 1024) /* 3.18 dum-char value, unverified on k4.9 */
#define NVRAM_MTD_WRITE_SIZE 512          /* 3.18 dum-char value, unverified on k4.9 */
#define NVRAM_MTD_OOB_SIZE 0              /* 3.18 dum-char value, unverified on k4.9 */
#define NVRAM_MTD_ERASE_WRITTEN 512       /* 3.18 dum-char value, unverified on k4.9 */

/* AUXADC calibration driver, drivers/misc/mediatek/auxadc/mtk_auxadc.c
 * (renamed from 3.18 mt_auxadc.c): :155 device name "mtk-adc-cali",
 * :158-160 ioctl numbers, :1746-1762 device created in mt_auxadc_probe
 * (:1735) via alloc_chrdev_region/cdev_add/class_create/device_create --
 * a plain char device, not a misc device as on 3.18; :573-639 handler
 * copies 36/36/4 bytes (:589,:604,:613) and returns 0 (:639).
 * New on k4.9: ADC_CHANNEL_READ _IOW('k', 4, int) at :161. */
#define NVRAM_AUXADC_DEVICE "/dev/mtk-adc-cali"
#define NVRAM_AUXADC_IOC_SET_SLOP _IOW('k', 1, int)
#define NVRAM_AUXADC_IOC_SET_OFFSET _IOW('k', 2, int)
#define NVRAM_AUXADC_IOC_SET_CAL _IOW('k', 3, int)
#define NVRAM_AUXADC_SLOP_BYTES 36
#define NVRAM_AUXADC_OFFSET_BYTES 36
#define NVRAM_AUXADC_CAL_BYTES 4
/* mtk_auxadc.c:593-595 maps a slope of 0 or 1 to 1000. */
#define NVRAM_AUXADC_SLOPE_DEFAULT 1000

/* Boot mode sysfs node. drivers/misc/mediatek/include/mt-plat/
 * mtk_boot_common.h:33-35 names the class ("BOOT"), kobject ("boot") and
 * attribute ("boot_mode"); drivers/misc/mediatek/boot/mtk_boot_common.c:
 * :247,:253-254 creates class/device, :261-262 adds the kobject, giving
 * /sys/class/BOOT/BOOT/boot/boot_mode; :170 prints the mode as "%d\n",
 * :191 creates the attribute 0644. mtk_boot_common.h:19,24 gives
 * NORMAL_BOOT=0 and ADVMETA_BOOT=5. Built with CONFIG_MTK_BOOT=y
 * (arch/arm64/configs/m5c_defconfig:1588). 3.18 cited mt_boot_common.h /
 * mt_boot_common.c at their old paths; the header moved to
 * drivers/misc/mediatek/include/mt-plat/ and the driver to
 * drivers/misc/mediatek/boot/. New on k4.9: a second attribute "md" (0660)
 * at mtk_boot_common.c:198 for modem boot triggering. */
#define NVRAM_BOOT_MODE_PATH "/sys/class/BOOT/BOOT/boot/boot_mode"
#define NVRAM_BOOT_MODE_NORMAL '0'
#define NVRAM_BOOT_MODE_ADVMETA '5'

/* mc3410-new accelerometer, the only sensor chip driver this config builds
 * for the accelerometer (CONFIG_MTK_MC3410_NEW=y,
 * arch/arm64/configs/m5c_defconfig:1450; the 3.18 mir3da driver is absent
 * from the tree). mc3410.c:3257-3261 registers misc device /dev/gsensor
 * (misc_register at :3542); the common factory layer deliberately does not
 * register its own "gsensor" node because the chip driver sets
 * is_use_common_factory = false (mc3410.c:3547, checked at
 * drivers/misc/mediatek/accelerometer/accel_factory.c:234).
 * Ioctl numbers from drivers/misc/mediatek/hwmon/include/sensors_io.h:29-38
 * (identical to 3.18); handled by mc3xxx_ioctl at mc3410.c:2814-2953, which
 * returns -ENOIOCTLCMD for unknown commands (mc3410.c:3101-3104).
 * New on k4.9: mCube extension ioctls 0x09-0x13 (sensors_io.h, handled at
 * mc3410.c:2955-3097). */
#define NVRAM_GSENSOR_DEVICE "/dev/gsensor"
#define NVRAM_GSENSOR_IOC_INIT _IO(0x85, 0x01)
#define NVRAM_GSENSOR_IOC_READ_CHIPINFO _IOR(0x85, 0x02, int)
#define NVRAM_GSENSOR_IOC_READ_SENSORDATA _IOR(0x85, 0x03, int)
#define NVRAM_GSENSOR_IOC_READ_OFFSET _IOR(0x85, 0x04, struct nvram_gsensor_vector3d)
#define NVRAM_GSENSOR_IOC_READ_GAIN _IOR(0x85, 0x05, struct nvram_gsensor_vector3d)
#define NVRAM_GSENSOR_IOC_READ_RAW_DATA _IOR(0x85, 0x06, int)
#define NVRAM_GSENSOR_IOC_SET_CALI _IOW(0x85, 0x06, struct nvram_sensor_data)
#define NVRAM_GSENSOR_IOC_GET_CALI _IOW(0x85, 0x07, struct nvram_sensor_data)
#define NVRAM_GSENSOR_IOC_CLR_CALI _IO(0x85, 0x08)
/* unknown on k4.9: 3.18 defined this as _IO(0x85, 0x15) from
 * mir3da_cust.c; the mir3da driver does not exist in this 4.9 tree and
 * mc3410-new's ioctl switch has no 0x15 case (it falls to the default
 * -ENOIOCTLCMD at mc3410.c:3101-3104). Would be settled by a mir3da driver
 * port or by confirming the userspace calibration apk never issues it on
 * this platform. Kept at the 3.18 value so existing code still compiles. */
#define NVRAM_GSENSOR_IOC_MIR3DA_CALIBRATION _IO(0x85, 0x15)

/* Layouts match struct GSENSOR_VECTOR3D (sensors_io.h:16-20) and
 * struct SENSOR_DATA (sensors_io.h:22-26). */
struct nvram_gsensor_vector3d {
    uint16_t x;
    uint16_t y;
    uint16_t z;
};

struct nvram_sensor_data {
    int32_t x;
    int32_t y;
    int32_t z;
};

/* Behavior model for the emulated kernel in tests/hwm_sandbox.c: mc3410-new
 * accumulates SET_CALI into its software calibration (mc3410.c:2914-2916)
 * and GET_CALI returns that accumulated value (mc3410.c:2943-2945, storage
 * zeroed at :1391); a NULL argument pointer gives -EINVAL. Unknown commands
 * get -ENOIOCTLCMD (mc3410.c:3101-3104), which the vfs layer reports to
 * userspace as ENOTTY (fs/ioctl.c:44-45). */
#define NVRAM_GSENSOR_MODEL_MC3410 1
#define NVRAM_GSENSOR_IOC_UNKNOWN_ERRNO ENOTTY
#define NVRAM_GSENSOR_IOC_UNKNOWN_ERRNAME "ENOTTY"

#endif /* MTKOSS_NVRAM_KERNEL_H */
