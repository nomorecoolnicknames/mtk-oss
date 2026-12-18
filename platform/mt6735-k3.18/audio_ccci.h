// SPDX-License-Identifier: Apache-2.0
/*
 * CCCI speech-port ABI on MT6735/MT6737 with a 3.18 kernel.
 * Every value cites the kernel file and line it comes from.
 */
#ifndef MTKOSS_AUDIO_CCCI_H
#define MTKOSS_AUDIO_CCCI_H

#include <stdint.h>
#include <sys/ioctl.h>

/* Character ports created by the ECCCI driver: port_cfg.c:19 (ccci_aud),
 * :70 (ccci2_aud), :113 (ccci3_aud).  The speech port is MD1's ccci_aud. */
#define AUDIO_CCCI_NODE_PREFIX "/dev/ccci"
#define AUDIO_CCCI_AUD_DEV "/dev/ccci_aud"
#define AUDIO_CCCI_AUD_DEV_2 "/dev/ccci2_aud"
#define AUDIO_CCCI_AUD_DEV_3 "/dev/ccci3_aud"

/* ccci_util exposes /sys/kernel/ccci/version: CCCI_KOBJ_NAME at
 * ccci_util_lib_sys.c:8, ccci_util_lib_sys.c:150-153 prints ccci_port_ver
 * (3), :161 creates the 0644 attribute, :618 adds the kobject under
 * kernel_kobj; ccci_util_lib_main.c:34-44 initialises it. */
#define AUDIO_CCCI_VERSION_PATH "/sys/kernel/ccci/version"
#define AUDIO_CCCI_PORT_VERSION_DEFAULT 3
#define AUDIO_CCCI_PORT_VERSION_ECCCI_3 3
#define AUDIO_CCCI_PORT_VERSION_ECCCI_5 5

/* md_ccci_common.h:328-330: #define CCCI_IOC_GET_MD_STATE _IOR('C', 1,
 * unsigned int), handler at port_char.c:537-561 returns md->boot_stage. */
#define AUDIO_CCCI_IOC_GET_MD_STATE _IOR('C', 1, unsigned int)
/* md_ccci_common.h:648: MD_STATE_READY = 2. */
#define AUDIO_CCCI_MD_STATE_READY 2

/* 3456 bytes, ccci_config.h:78 (CCCI_MTU = 3584 - 128); the port rejects
 * larger writes at port_char.c:416-419. */
#define AUDIO_CCCI_MTU 3456

/* The speech port runs on CCCI_PCM_TX: md_ccci_common.h:492. */
#define AUDIO_CCCI_CHANNEL_PCM_TX 5

/* struct ccci_header, mt_ccci_common.h:75-85: u32 data[2], channel:16,
 * seq_num:15, assert_bit:1, u32 reserved; 16 bytes, packed.  A plain
 * uint16_t holds the channel and the seq/assert bits, zero in both forms. */
struct audio_ccci_header {
    uint32_t data[2];
    uint16_t channel;
    uint16_t seq_assert;
    uint32_t reserved;
} __attribute__((packed));

#endif /* MTKOSS_AUDIO_CCCI_H */
