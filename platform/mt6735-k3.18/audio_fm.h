// SPDX-License-Identifier: Apache-2.0
/*
 * FM chip audio ioctl ABI on MT6735/MT6737 with a 3.18 kernel.
 * Every value cites the kernel file and line it comes from.
 */
#ifndef MTKOSS_AUDIO_FM_H
#define MTKOSS_AUDIO_FM_H

#include <stdint.h>
#include <sys/ioctl.h>

/* FM_NAME "fm" creates /dev/fm as a character device (fm_module.c:1442) and
 * /proc/fm (FM_PROC_FILE at :18, proc_create at :1480). */
#define AUDIO_FM_DEVICE "/dev/fm"
#define AUDIO_FM_PROC_PATH "/proc/fm"

/* FM_IOC_MAGIC at fm_ioctl.h:7; FM_IOCTL_GET_AUDIO_INFO at fm_ioctl.h:79;
 * the handler copies fm_audio_info_t to user space at fm_module.c:1016-1024. */
#define AUDIO_FM_IOC_MAGIC 0xf5
#define AUDIO_FM_IOCTL_GET_AUDIO_INFO _IOWR(AUDIO_FM_IOC_MAGIC, 48, fm_audio_info_t*)

/* Layout from fm_interface.h:71-94; fm_s32 is int32_t (fm_typedef.h:6). */
typedef int32_t audio_fm_s32;

enum audio_fm_i2s_state {
    AUDIO_FM_I2S_ON = 0,
    AUDIO_FM_I2S_OFF = 1,
    AUDIO_FM_I2S_STATE_ERR = 2,
};

enum audio_fm_i2s_mode {
    AUDIO_FM_I2S_MASTER = 0,
    AUDIO_FM_I2S_SLAVE = 1,
    AUDIO_FM_I2S_MODE_ERR = 2,
};

enum audio_fm_i2s_sample {
    AUDIO_FM_I2S_32K = 0,
    AUDIO_FM_I2S_44K = 1,
    AUDIO_FM_I2S_48K = 2,
    AUDIO_FM_I2S_SR_ERR = 3,
};

typedef struct audio_fm_i2s_info {
    audio_fm_s32 status;
    audio_fm_s32 mode;
    audio_fm_s32 rate;
} audio_fm_i2s_info_t;

typedef enum {
    AUDIO_FM_AUD_ANALOG = 0,
    AUDIO_FM_AUD_I2S = 1,
    AUDIO_FM_AUD_MRGIF = 2,
    AUDIO_FM_AUD_ERR = 3,
} audio_fm_audio_path_e;

typedef enum {
    AUDIO_FM_I2S_PAD_CONN = 0,
    AUDIO_FM_I2S_PAD_IO = 1,
    AUDIO_FM_I2S_PAD_ERR = 2,
} audio_fm_i2s_pad_sel_e;

typedef struct audio_fm_audio_info {
    audio_fm_audio_path_e aud_path;
    audio_fm_i2s_info_t i2s_info;
    audio_fm_i2s_pad_sel_e i2s_pad;
} audio_fm_audio_info_t;

#endif /* MTKOSS_AUDIO_FM_H */
