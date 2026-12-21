// SPDX-License-Identifier: Apache-2.0
/*
 * FM chip audio ioctl ABI on MT6735/MT6737 with a 4.9 kernel.
 * Every value cites the kernel file and line it comes from.
 *
 * Driver: drivers/misc/mediatek/fmradio/, built under CONFIG_MTK_FM=y and
 * CONFIG_MTK_FM_SUPPORT=y (arch/arm64/configs/m5c_defconfig:1514-1515) with
 * CONFIG_MTK_FM_CHIP="MT6625_FM" (defconfig:1500), which selects the
 * MT6625_FM branch of drivers/misc/mediatek/fmradio/Makefile (core/*.c plus
 * the mt6627 pub library compiled with -DMT6625_FM).
 */
#ifndef MTKOSS_AUDIO_FM_H
#define MTKOSS_AUDIO_FM_H

#include <stdint.h>
#include <sys/ioctl.h>

/* FM_NAME "fm" (fmradio/inc/fm_main.h:13) creates /dev/fm as a character
 * device (device_create at fmradio/core/fm_module.c:1442) and /proc/fm
 * (FM_PROC_FILE "fm" at fm_module.c:18, proc_create at :1480). */
#define AUDIO_FM_DEVICE "/dev/fm"
#define AUDIO_FM_PROC_PATH "/proc/fm"

/* FM_IOC_MAGIC at fmradio/inc/fm_ioctl.h:7; FM_IOCTL_GET_AUDIO_INFO at
 * fm_ioctl.h:79; the handler copies fm_audio_info_t to user space at
 * fm_module.c:1016-1027. */
#define AUDIO_FM_IOC_MAGIC 0xf5
#define AUDIO_FM_IOCTL_GET_AUDIO_INFO _IOWR(AUDIO_FM_IOC_MAGIC, 48, fm_audio_info_t*)

/* Layout from fmradio/inc/fm_interface.h:71-94; fm_s32 is signed int
 * (fmradio/inc/fm_typedef.h:6). */
typedef int32_t audio_fm_s32;

enum audio_fm_i2s_state {
    AUDIO_FM_I2S_ON = 0,     /* FM_I2S_ON, fm_interface.h:53 */
    AUDIO_FM_I2S_OFF = 1,    /* FM_I2S_OFF, :54 */
    AUDIO_FM_I2S_STATE_ERR = 2, /* FM_I2S_STATE_ERR, :55 */
};

enum audio_fm_i2s_mode {
    AUDIO_FM_I2S_MASTER = 0, /* FM_I2S_MASTER, fm_interface.h:59 */
    AUDIO_FM_I2S_SLAVE = 1,  /* FM_I2S_SLAVE, :60 */
    AUDIO_FM_I2S_MODE_ERR = 2, /* FM_I2S_MODE_ERR, :61 */
};

enum audio_fm_i2s_sample {
    AUDIO_FM_I2S_32K = 0,   /* FM_I2S_32K, fm_interface.h:65 */
    AUDIO_FM_I2S_44K = 1,   /* FM_I2S_44K, :66 */
    AUDIO_FM_I2S_48K = 2,   /* FM_I2S_48K, :67 */
    AUDIO_FM_I2S_SR_ERR = 3, /* FM_I2S_SR_ERR, :68 */
};

typedef struct audio_fm_i2s_info {
    audio_fm_s32 status;   /* fm_interface.h:72 */
    audio_fm_s32 mode;     /* :73 */
    audio_fm_s32 rate;     /* :74 */
} audio_fm_i2s_info_t;

typedef enum {
    AUDIO_FM_AUD_ANALOG = 0, /* FM_AUD_ANALOG, fm_interface.h:78 */
    AUDIO_FM_AUD_I2S = 1,    /* FM_AUD_I2S, :79 */
    AUDIO_FM_AUD_MRGIF = 2,  /* FM_AUD_MRGIF, :80 */
    AUDIO_FM_AUD_ERR = 3,    /* FM_AUD_ERR, :81 */
} audio_fm_audio_path_e;

typedef enum {
    AUDIO_FM_I2S_PAD_CONN = 0, /* FM_I2S_PAD_CONN, fm_interface.h:85 */
    AUDIO_FM_I2S_PAD_IO = 1,   /* FM_I2S_PAD_IO, :86 */
    AUDIO_FM_I2S_PAD_ERR = 2,  /* FM_I2S_PAD_ERR, :87 */
} audio_fm_i2s_pad_sel_e;

typedef struct audio_fm_audio_info {
    audio_fm_audio_path_e aud_path;  /* fm_interface.h:91 */
    audio_fm_i2s_info_t i2s_info;    /* :92 */
    audio_fm_i2s_pad_sel_e i2s_pad;  /* :93 */
} audio_fm_audio_info_t;

#endif /* MTKOSS_AUDIO_FM_H */
