// SPDX-License-Identifier: Apache-2.0
/*
 * Kernel ABI used by the NVRAM stack on MT6735/MT6737 with a 3.18 kernel.
 * Every value cites the kernel file and line it comes from.
 */
#ifndef MTKOSS_NVRAM_KERNEL_H
#define MTKOSS_NVRAM_KERNEL_H

#include <errno.h>
#include <stdint.h>
#include <sys/ioctl.h>

/* MTD user ABI, include/uapi/mtd/mtd-abi.h:25-28, 126-134. */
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

/* drivers/misc/mediatek/dum-char/v2/dumchar.c:617-627: MEMGETINFO fills these
 * fields; :628-664: MEMERASE 0xFF-fills the range and returns the written
 * byte count, 512 for a non-empty erase (dumchar.c:634, :698). */
#define NVRAM_MTD_ERASE_SIZE (128 * 1024)
#define NVRAM_MTD_WRITE_SIZE 512
#define NVRAM_MTD_OOB_SIZE 0
#define NVRAM_MTD_ERASE_WRITTEN 512

/* AUXADC calibration driver, drivers/misc/mediatek/auxadc/mt_auxadc.c:
 * :144 device name, :147-149 ioctl numbers, :1706-1709 device created at
 * /dev/mtk-adc-cali, :544-616 handler copies 36/36/4 bytes and returns 0. */
#define NVRAM_AUXADC_DEVICE "/dev/mtk-adc-cali"
#define NVRAM_AUXADC_IOC_SET_SLOP _IOW('k', 1, int)
#define NVRAM_AUXADC_IOC_SET_OFFSET _IOW('k', 2, int)
#define NVRAM_AUXADC_IOC_SET_CAL _IOW('k', 3, int)
#define NVRAM_AUXADC_SLOP_BYTES 36
#define NVRAM_AUXADC_OFFSET_BYTES 36
#define NVRAM_AUXADC_CAL_BYTES 4
/* mt_auxadc.c:562-564 maps a slope of 0 or 1 to 1000. */
#define NVRAM_AUXADC_SLOPE_DEFAULT 1000

/* Boot mode sysfs node. mt_boot_common.h:22-24 names the class, kobject and
 * attribute; mt_boot_common.c:192-205 creates
 * /sys/class/BOOT/BOOT/boot/boot_mode, :126-128 prints the mode as "%d\n",
 * :144 creates it 0644. mt_boot_common.h:6,11 gives NORMAL_BOOT=0 and
 * ADVMETA_BOOT=5. */
#define NVRAM_BOOT_MODE_PATH "/sys/class/BOOT/BOOT/boot/boot_mode"
#define NVRAM_BOOT_MODE_NORMAL '0'
#define NVRAM_BOOT_MODE_ADVMETA '5'

/* Mir3da accelerometer, the only sensor node this SoC config builds:
 * arch/arm64/configs/ct07_go_defconfig:225-226 enables accelerometer/mir3da,
 * :227,:229 leave ALSPS and gyroscope off.
 * mir3da_cust.c:81,818,1547 registers misc device /dev/gsensor.
 * sensors_io.h:29-38 and mir3da_cust.h:48 define the ioctl numbers;
 * mir3da_cust.c:608-809 returns 0 for them and -EINVAL otherwise. */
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
#define NVRAM_GSENSOR_IOC_MIR3DA_CALIBRATION _IO(0x85, 0x15)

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

/* Behavior model for the emulated kernel in tests/hwm_sandbox.c: mir3da
 * answers SET_CALI/GET_CALI from its calibration storage and returns
 * -EINVAL for commands it does not know (mir3da_cust.c:804-805). */
#define NVRAM_GSENSOR_MODEL_MIR3DA 1
#define NVRAM_GSENSOR_IOC_UNKNOWN_ERRNO EINVAL
#define NVRAM_GSENSOR_IOC_UNKNOWN_ERRNAME "EINVAL"

#endif /* MTKOSS_NVRAM_KERNEL_H */
