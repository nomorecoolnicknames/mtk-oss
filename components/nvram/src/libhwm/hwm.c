// SPDX-License-Identifier: Apache-2.0
/*
 * libhwm: sensor calibration records between NVRAM and the sensor device
 * nodes.  Replacement for the stock /system/lib/libhwm.so.
 *
 * Every function mirrors the stock blob (addresses in SPEC.md): the same
 * printf/__android_log_print pairs with the same format strings and
 * priorities, the same conversions, the same return values, including the
 * stock quirks (alsps_open takes no argument and returns the fd; the
 * gsensor/gyroscope unit mismatches; alsps_read_nvram never writes rec[0]
 * on success but clears four words on a read error).  They are kept
 * deliberately: bin/nvram_daemon was written against them and the
 * differential test compares this library against the blob line by line.
 *
 * The calibration mathematics the blob also exports (do_calibration,
 * checkAccelerometerData, ...) has no caller anywhere in the tree and is
 * not reproduced here; see SPEC.md "Not reproduced".
 */
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <android/log.h>

#include "nvram.h"

#define HWM_TAG "HWMLIB"

/* bionic fortified read, used by the blob so an oversized record aborts
 * instead of overflowing the 12-byte stack buffer. */
extern ssize_t __read_chk(int fd, void* buf, size_t count, size_t buflen);

/* libfile_op.so: backup of the NVRAM records to the raw bin region. */
extern bool FileOp_BackupToBinRegion_All(void);

/* Ioctl numbers, drivers/misc/mediatek/hwmon/include/sensors_io.h. */
#define GSENSOR_IOCTL_SET_CALI 0x400c8506  /* _IOW(0x85, 0x06, struct SENSOR_DATA) */
#define GSENSOR_IOCTL_GET_CALI 0x400c8507  /* _IOW(0x85, 0x07, struct SENSOR_DATA) */
#define GYRO_IOCTL_SET_CALI    0x400c8604  /* _IOW(0x86, 0x04, struct SENSOR_DATA) */
#define GYRO_IOCTL_GET_CALI    0x400c8605  /* _IOW(0x86, 0x05, struct SENSOR_DATA) */
#define ALSPS_IOCTL_GET_CALI   0x80048410  /* _IOR(0x84, 0x10, int) */
#define ALSPS_IOCTL_SET_CALI   0x40048411  /* _IOW(0x84, 0x11, int) */
#define ALSPS_SET_PS_THRESHOLD 0x40048412 /* _IOW(0x84, 0x12, int) */

/* NVRAM record ids, the libcustom_nvram record table. */
#define LID_HWMON_ACC  12
#define LID_HWMON_GYRO 13
#define LID_HWMON_PS   18

/* gravity (m/s^2) and the fixed-point scale of the gsensor record */
#define GRAVITY 9.80665f
#define GSENSOR_FXP_SCALE 0x1p-16f /* 2^-16 */

/* ------------------------------------------------------------------ gsensor */

int gsensor_open(int* fd) {
    if (*fd > 0) return 0;
    *fd = open("/dev/gsensor", O_RDONLY);
    if (*fd >= 0) return 0;
    int e = errno;
    printf("%s: Couldn't find or open file sensor (%s)", "gsensor_open", strerror(e));
    __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: Couldn't find or open file sensor (%s)",
                        "gsensor_open", strerror(e));
    return -e;
}

int gsensor_close(int fd) {
    if (fd > 0) close(fd);
    return 0;
}

int gsensor_read_nvram(void* record) {
    float* out = (float*)record;
    int recSize = 0, recNum = 0;
    F_ID fid = NVM_GetFileDesc(LID_HWMON_ACC, &recSize, &recNum, true);
    int fd = fid.iFileDesc;
    int raw[3] = {0, 0, 0};
    if (fd < 0) {
        printf("%s: nvram open = %d\n", "gsensor_read_nvram", fd);
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: nvram open = %d\n",
                            "gsensor_read_nvram", fd);
        return fd;
    }
    ssize_t n = __read_chk(fd, raw, (size_t)(recSize * recNum), sizeof raw);
    if (n < 0) {
        out[0] = 0.0f;
        out[1] = 0.0f;
        out[2] = 0.0f;
        int e = errno;
        printf("%s: nvram read = %d(%s)\n", "gsensor_read_nvram", e, strerror(e));
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: nvram read = %d(%s)\n",
                            "gsensor_read_nvram", e, strerror(e));
        NVM_CloseFileDesc(fid);
        return 0;
    }
    out[0] = (float)raw[0] * GRAVITY * GSENSOR_FXP_SCALE;
    out[1] = (float)raw[1] * GRAVITY * GSENSOR_FXP_SCALE;
    out[2] = (float)raw[2] * GRAVITY * GSENSOR_FXP_SCALE;
    printf("[RN] %9.4f %9.4f %9.4f => %5d %5d %5d\n", (double)out[0], (double)out[1],
           (double)out[2], raw[0], raw[1], raw[2]);
    __android_log_print(ANDROID_LOG_DEBUG, HWM_TAG, "[RN] %9.4f %9.4f %9.4f => %5d %5d %5d\n",
                        (double)out[0], (double)out[1], (double)out[2], raw[0], raw[1], raw[2]);
    NVM_CloseFileDesc(fid);
    return 0;
}

int gsensor_write_nvram(void* record) {
    float* rec = (float*)record;
    int recSize = 0, recNum = 0;
    F_ID fid = NVM_GetFileDesc(LID_HWMON_ACC, &recSize, &recNum, false);
    int fd = fid.iFileDesc;
    int buf[3] = {0, 0, 0};
    if (fd < 0) {
        printf("%s: nvram open = %d\n", "gsensor_write_nvram", fd);
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: nvram open = %d\n",
                            "gsensor_write_nvram", fd);
        return fd;
    }
    buf[0] = (int)lroundf((rec[0] * 65536.0f) / GRAVITY);
    buf[1] = (int)lroundf((rec[1] * 65536.0f) / GRAVITY);
    buf[2] = (int)lroundf((rec[2] * 65536.0f) / GRAVITY);
    printf("[WN] %9.4f %9.4f %9.4f => %5d %5d %5d\n", (double)rec[0], (double)rec[1],
           (double)rec[2], buf[0], buf[1], buf[2]);
    __android_log_print(ANDROID_LOG_DEBUG, HWM_TAG, "[WN] %9.4f %9.4f %9.4f => %5d %5d %5d\n",
                        (double)rec[0], (double)rec[1], (double)rec[2], buf[0], buf[1], buf[2]);
    ssize_t n = write(fd, buf, (size_t)(recSize * recNum));
    if (n < 0) {
        int e = errno;
        printf("%s: nvram write = %d(%s)\n", "gsensor_write_nvram", e, strerror(e));
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: nvram write = %d(%s)\n",
                            "gsensor_write_nvram", e, strerror(e));
    }
    NVM_CloseFileDesc(fid);
    int r = FileOp_BackupToBinRegion_All();
    sync();
    return (r ^ 1) & 0xff;
}

int gsensor_set_cali(int fd, void* record) {
    float* rec = (float*)record;
    int ints[3];
    ints[0] = (int)lroundf(rec[0] * 1000.0f);
    ints[1] = (int)lroundf(rec[1] * 1000.0f);
    ints[2] = (int)lroundf(rec[2] * 1000.0f);
    printf("[WD] %9.4f %9.4f %9.4f => %5d %5d %5d\n", (double)rec[0], (double)rec[1],
           (double)rec[2], ints[0], ints[1], ints[2]);
    __android_log_print(ANDROID_LOG_DEBUG, HWM_TAG, "[WD] %9.4f %9.4f %9.4f => %5d %5d %5d\n",
                        (double)rec[0], (double)rec[1], (double)rec[2], ints[0], ints[1], ints[2]);
    if (fd < 0) {
        printf("%s: invalid file handle: %d\n", "gsensor_set_cali", fd);
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: invalid file handle: %d\n",
                            "gsensor_set_cali", fd);
        return -EINVAL;
    }
    int ret = ioctl(fd, GSENSOR_IOCTL_SET_CALI, ints);
    if (ret != 0) {
        printf("%s: set_cali err: %d\n", "gsensor_set_cali", ret);
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: set_cali err: %d\n",
                            "gsensor_set_cali", ret);
    }
    return ret;
}

int gsensor_get_cali(int fd, void* record) {
    float* out = (float*)record;
    if (fd < 0) {
        printf("%s: invalid file handle: %d\n", "gsensor_get_cali", fd);
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: invalid file handle: %d\n",
                            "gsensor_get_cali", fd);
        return -EINVAL;
    }
    int ints[3] = {0, 0, 0};
    int ret = ioctl(fd, GSENSOR_IOCTL_GET_CALI, ints);
    if (ret != 0) {
        printf("%s: get_cali err: %d\n", "gsensor_get_cali", ret);
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: get_cali err: %d\n",
                            "gsensor_get_cali", ret);
        return ret;
    }
    out[0] = (float)ints[0] / 1000.0f;
    out[1] = (float)ints[1] / 1000.0f;
    out[2] = (float)ints[2] / 1000.0f;
    printf("[RD] %9.4f %9.4f %9.4f => %5d %5d %5d\n", (double)out[0], (double)out[1],
           (double)out[2], ints[0], ints[1], ints[2]);
    __android_log_print(ANDROID_LOG_DEBUG, HWM_TAG, "[RD] %9.4f %9.4f %9.4f => %5d %5d %5d\n",
                        (double)out[0], (double)out[1], (double)out[2], ints[0], ints[1], ints[2]);
    return ret;
}

/* ---------------------------------------------------------------- gyroscope */

int gyroscope_open(int* fd) {
    if (*fd > 0) return 0;
    *fd = open("/dev/gyroscope", O_RDONLY);
    if (*fd >= 0) return 0;
    int e = errno;
    printf("%s: Couldn't find or open file sensor (%s)", "gyroscope_open", strerror(e));
    __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: Couldn't find or open file sensor (%s)",
                        "gyroscope_open", strerror(e));
    return -e;
}

int gyroscope_close(int fd) {
    if (fd >= 0) close(fd);
    return 0;
}

int gyroscope_read_nvram(void* record) {
    float* out = (float*)record;
    int recSize = 0, recNum = 0;
    F_ID fid = NVM_GetFileDesc(LID_HWMON_GYRO, &recSize, &recNum, true);
    int fd = fid.iFileDesc;
    int raw[3] = {0, 0, 0};
    if (fd < 0) {
        printf("%s: nvram open = %d\n", "gyroscope_read_nvram", fd);
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: nvram open = %d\n",
                            "gyroscope_read_nvram", fd);
        return fd;
    }
    ssize_t n = __read_chk(fd, raw, (size_t)(recSize * recNum), sizeof raw);
    if (n < 0) {
        out[0] = 0.0f;
        out[1] = 0.0f;
        out[2] = 0.0f;
        int e = errno;
        printf("%s: nvram read = %d(%s)\n", "gyroscope_read_nvram", e, strerror(e));
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: nvram read = %d(%s)\n",
                            "gyroscope_read_nvram", e, strerror(e));
        NVM_CloseFileDesc(fid);
        return 0;
    }
    /* Integer division first, then the convert: the blob truncates. */
    out[0] = (float)(raw[0] / 1000);
    out[1] = (float)(raw[1] / 1000);
    out[2] = (float)(raw[2] / 1000);
    printf("[RN] %9.4f %9.4f %9.4f => %5d %5d %5d\n", (double)out[0], (double)out[1],
           (double)out[2], raw[0], raw[1], raw[2]);
    __android_log_print(ANDROID_LOG_DEBUG, HWM_TAG, "[RN] %9.4f %9.4f %9.4f => %5d %5d %5d\n",
                        (double)out[0], (double)out[1], (double)out[2], raw[0], raw[1], raw[2]);
    NVM_CloseFileDesc(fid);
    return 0;
}

int gyroscope_write_nvram(void* record) {
    float* rec = (float*)record;
    int recSize = 0, recNum = 0;
    F_ID fid = NVM_GetFileDesc(LID_HWMON_GYRO, &recSize, &recNum, false);
    int fd = fid.iFileDesc;
    int buf[3] = {0, 0, 0};
    if (fd < 0) {
        printf("%s: nvram open = %d\n", "gyroscope_write_nvram", fd);
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: nvram open = %d\n",
                            "gyroscope_write_nvram", fd);
        return fd;
    }
    buf[0] = (int)lroundf(rec[0] * 1000.0f);
    buf[1] = (int)lroundf(rec[1] * 1000.0f);
    buf[2] = (int)lroundf(rec[2] * 1000.0f);
    printf("[WN] %9.4f %9.4f %9.4f => %5d %5d %5d\n", (double)rec[0], (double)rec[1],
           (double)rec[2], buf[0], buf[1], buf[2]);
    __android_log_print(ANDROID_LOG_DEBUG, HWM_TAG, "[WN] %9.4f %9.4f %9.4f => %5d %5d %5d\n",
                        (double)rec[0], (double)rec[1], (double)rec[2], buf[0], buf[1], buf[2]);
    ssize_t n = write(fd, buf, (size_t)(recSize * recNum));
    if (n < 0) {
        int e = errno;
        printf("%s: nvram write = %d(%s)\n", "gyroscope_write_nvram", e, strerror(e));
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: nvram write = %d(%s)\n",
                            "gyroscope_write_nvram", e, strerror(e));
    }
    NVM_CloseFileDesc(fid);
    int r = FileOp_BackupToBinRegion_All();
    sync();
    return (r ^ 1) & 0xff;
}

int gyroscope_set_cali(int fd, void* record) {
    float* rec = (float*)record;
    int ints[3];
    /* No scale factor: the blob rounds the float as it is. */
    ints[0] = (int)lroundf(rec[0]);
    ints[1] = (int)lroundf(rec[1]);
    ints[2] = (int)lroundf(rec[2]);
    printf("[WD] %9.4f %9.4f %9.4f => %5d %5d %5d\n", (double)rec[0], (double)rec[1],
           (double)rec[2], ints[0], ints[1], ints[2]);
    __android_log_print(ANDROID_LOG_DEBUG, HWM_TAG, "[WD] %9.4f %9.4f %9.4f => %5d %5d %5d\n",
                        (double)rec[0], (double)rec[1], (double)rec[2], ints[0], ints[1], ints[2]);
    if (fd < 0) {
        printf("%s: invalid file handle: %d\n", "gyroscope_set_cali", fd);
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: invalid file handle: %d\n",
                            "gyroscope_set_cali", fd);
        return -EINVAL;
    }
    int ret = ioctl(fd, GYRO_IOCTL_SET_CALI, ints);
    if (ret != 0) {
        printf("%s: set_cali err: %d\n", "gyroscope_set_cali", ret);
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: set_cali err: %d\n",
                            "gyroscope_set_cali", ret);
    }
    return ret;
}

int gyroscope_get_cali(int fd, void* record) {
    float* out = (float*)record;
    if (fd < 0) {
        printf("%s: invalid file handle: %d\n", "gyroscope_get_cali", fd);
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: invalid file handle: %d\n",
                            "gyroscope_get_cali", fd);
        return -EINVAL;
    }
    int ints[3] = {0, 0, 0};
    int ret = ioctl(fd, GYRO_IOCTL_GET_CALI, ints);
    if (ret != 0) {
        printf("%s: get_cali err: %d\n", "gyroscope_get_cali", ret);
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: get_cali err: %d\n",
                            "gyroscope_get_cali", ret);
        return ret;
    }
    /* No scale factor, unlike gsensor_get_cali. */
    out[0] = (float)ints[0];
    out[1] = (float)ints[1];
    out[2] = (float)ints[2];
    printf("[RD] %9.4f %9.4f %9.4f => %5d %5d %5d\n", (double)out[0], (double)out[1],
           (double)out[2], ints[0], ints[1], ints[2]);
    __android_log_print(ANDROID_LOG_DEBUG, HWM_TAG, "[RD] %9.4f %9.4f %9.4f => %5d %5d %5d\n",
                        (double)out[0], (double)out[1], (double)out[2], ints[0], ints[1], ints[2]);
    return ret;
}

/* -------------------------------------------------------------------- alsps */

/* Stock signature: no argument, returns the fd (or -1).  The daemon calls it
 * as if it wrote through a pointer; that defect is kept on purpose. */
int alsps_open(void) {
    int fd = open("/dev/als_ps", O_RDONLY);
    if (fd >= 0) return fd;
    int e = errno;
    printf("%s: Couldn't open als_ps (%s)", "alsps_open", strerror(e));
    __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: Couldn't open als_ps (%s)", "alsps_open",
                        strerror(e));
    return -1;
}

int alsps_close(int fd) {
    if (fd >= 0) {
        close(fd);
        return 0;
    }
    printf("%s: %s() %d\n", "alsps_close", "alsps_close", fd);
    __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: %s() %d\n", "alsps_close", "alsps_close",
                        fd);
    return -1;
}

int alsps_read_nvram(void* record) {
    int* rec = (int*)record;
    int recSize = 0, recNum = 0;
    F_ID fid = NVM_GetFileDesc(LID_HWMON_PS, &recSize, &recNum, true);
    int fd = fid.iFileDesc;
    int buf[3] = {0, 0, 0};
    if (fd < 0) {
        printf("%s: nvram open = %d\n", "alsps_read_nvram", fd);
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: nvram open = %d\n",
                            "alsps_read_nvram", fd);
        return fd;
    }
    ssize_t n = __read_chk(fd, buf, (size_t)(recSize * recNum), sizeof buf);
    if (n < 0) {
        /* Four words, not three: the blob clears rec[0..3] here. */
        rec[0] = 0;
        rec[1] = 0;
        rec[2] = 0;
        rec[3] = 0;
        int e = errno;
        printf("%s: nvram read = %d(%s)\n", "alsps_read_nvram", e, strerror(e));
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: nvram read = %d(%s)\n",
                            "alsps_read_nvram", e, strerror(e));
        NVM_CloseFileDesc(fid);
        return 0;
    }
    printf("nvram read: %d, %d, %d \n", buf[0], buf[1], buf[2]);
    __android_log_print(ANDROID_LOG_DEBUG, HWM_TAG, "nvram read: %d, %d, %d \n", buf[0], buf[1],
                        buf[2]);
    /* rec[0] is never written on the success path. */
    rec[1] = buf[0];
    rec[2] = buf[1];
    rec[3] = buf[2];
    NVM_CloseFileDesc(fid);
    return 0;
}

int alsps_write_nvram(void* record) {
    int* rec = (int*)record;
    int recSize = 0, recNum = 0;
    F_ID fid = NVM_GetFileDesc(LID_HWMON_PS, &recSize, &recNum, false);
    int fd = fid.iFileDesc;
    int buf[3] = {0, 0, 0};
    if (fd < 0) {
        printf("%s: nvram open = %d\n", "alsps_write_nvram", fd);
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: nvram open = %d\n",
                            "alsps_write_nvram", fd);
        return fd;
    }
    buf[0] = rec[1];
    buf[1] = rec[2];
    buf[2] = rec[3];
    printf("nvram write: %d, %d, %d \n", buf[0], buf[1], buf[2]);
    __android_log_print(ANDROID_LOG_DEBUG, HWM_TAG, "nvram write: %d, %d, %d \n", buf[0], buf[1],
                        buf[2]);
    ssize_t n = write(fd, buf, (size_t)(recSize * recNum));
    if (n < 0) {
        int e = errno;
        printf("%s: nvram write = %d(%s)\n", "alsps_write_nvram", e, strerror(e));
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: nvram write = %d(%s)\n",
                            "alsps_write_nvram", e, strerror(e));
        /* Stock quirk, unlike the gsensor/gyroscope writers: the write error
         * returns the write() result directly, without NVM_CloseFileDesc,
         * FileOp_BackupToBinRegion_All or sync (blob 0x49dc-0x4a22). */
        return (int)n;
    }
    NVM_CloseFileDesc(fid);
    int r = FileOp_BackupToBinRegion_All();
    sync();
    return (r ^ 1) & 0xff;
}

int alsps_set_cali(int fd, void* record) {
    int* rec = (int*)record;
    int v = rec[1];
    if (fd < 0) {
        printf("%s: invalid file handle: %d\n", "alsps_set_cali", fd);
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: invalid file handle: %d\n",
                            "alsps_set_cali", fd);
        return -EINVAL;
    }
    int ret = ioctl(fd, ALSPS_IOCTL_SET_CALI, &v);
    if (ret != 0) {
        printf("%s: set_cali err: %d\n", "alsps_set_cali", ret);
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: set_cali err: %d\n", "alsps_set_cali",
                            ret);
    }
    return ret;
}

int alsps_get_cali(int fd, void* record) {
    int* rec = (int*)record;
    if (fd < 0) {
        printf("%s: invalid file handle: %d\n", "alsps_get_cali", fd);
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: invalid file handle: %d\n",
                            "alsps_get_cali", fd);
        return -EINVAL;
    }
    int v = 0;
    int ret = ioctl(fd, ALSPS_IOCTL_GET_CALI, &v);
    if (ret != 0) {
        printf("%s: get_cali err: %d\n", "alsps_get_cali", ret);
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: get_cali err: %d\n", "alsps_get_cali",
                            ret);
        return ret;
    }
    rec[1] = v;
    return ret;
}

int alsps_set_threshold(int fd, void* record) {
    int* rec = (int*)record;
    int thr[2];
    thr[0] = rec[2];
    thr[1] = rec[3];
    if (rec[2] == 0 || rec[3] == 0) {
        puts("threshold won't set");
        __android_log_print(ANDROID_LOG_DEBUG, HWM_TAG, "threshold won't set\n");
        return 0;
    }
    if (fd < 0) {
        printf("%s: invalid file handle: %d\n", "alsps_set_threshold", fd);
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: invalid file handle: %d\n",
                            "alsps_set_threshold", fd);
        return -EINVAL;
    }
    int ret = ioctl(fd, ALSPS_SET_PS_THRESHOLD, thr);
    if (ret != 0) {
        int e = errno;
        printf("%s: set err: %d %d (%s)\n", "alsps_set_threshold", fd, ret, strerror(e));
        __android_log_print(ANDROID_LOG_ERROR, HWM_TAG, "%s: set err: %d %d (%s)\n",
                            "alsps_set_threshold", fd, ret, strerror(e));
    }
    return ret;
}
