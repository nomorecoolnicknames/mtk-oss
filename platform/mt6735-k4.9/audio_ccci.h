// SPDX-License-Identifier: Apache-2.0
/*
 * CCCI speech-port ABI on MT6735/MT6737 with a 4.9 kernel.
 * Every value cites the kernel file and line it comes from.
 *
 * Built driver stack: drivers/misc/mediatek/eccci1/ — drivers/misc/mediatek/
 * Makefile:103-107 builds eccci1/ (not eccci/) when CONFIG_MACH_MT6735M=y
 * (arch/arm64/configs/m5c_defconfig:343), under CONFIG_MTK_ECCCI_DRIVER=y
 * (defconfig:1507).  The speech port is MD1's ccci_aud.
 */
#ifndef MTKOSS_AUDIO_CCCI_H
#define MTKOSS_AUDIO_CCCI_H

#include <stdint.h>
#include <sys/ioctl.h>

/* Character ports created by the ECCCI driver: "ccci_aud" at
 * eccci1/port_cfg.c:45 (MD1 table, minor 1, flags 4 = PORT_F_USER_HEADER,
 * eccci1/port_proxy.h:21).  Every char port gets a /dev node named after
 * port->name via ccci_register_dev_node() (eccci1/port_char.c:399,
 * eccci1/ccci_core.c:464-473, class "ccci_node" at eccci1/ccci_core.c:292). */
#define AUDIO_CCCI_NODE_PREFIX "/dev/ccci"
#define AUDIO_CCCI_AUD_DEV "/dev/ccci_aud"
/* The MD2 port table entry "ccci2_aud" exists at eccci1/port_cfg.c:125 but
 * only under CONFIG_MTK_ENABLE_MD2 (eccci1/port_cfg.c:112), which is not set
 * in this kernel config, so the node is not created on this build. */
#define AUDIO_CCCI_AUD_DEV_2 "/dev/ccci2_aud"
/* The MD3 (C2K) port table entry "ccci3_aud" exists at
 * eccci1/port_cfg.c:173 but only under CONFIG_MTK_ECCCI_C2K
 * (eccci1/port_cfg.c:160), which is not set
 * (arch/arm64/configs/m5c_defconfig:1510), so the node is not created on
 * this build. */
#define AUDIO_CCCI_AUD_DEV_3 "/dev/ccci3_aud"

/* ccci_util exposes /sys/kernel/ccci/version: CCCI_KOBJ_NAME "ccci" at
 * ccci_util/ccci_util_lib_sys.c:22, the 0644 "version" attribute at :260
 * (show function :250-253), the kobject added under kernel_kobj at :439-441,
 * initialised from ccci_util/ccci_util_lib_main.c:45.  ccci_util is built
 * under CONFIG_MTK_CCCI_DEVICES=y (defconfig:1458).
 * The attribute reads ccci_port_ver, default 3 (ccci_util_lib_sys.c:249); an
 * in-tree comment at :235-248 documents that the vendor 4.9 BSP shipped the
 * default as 6 and that stock userspace gates on versions 3 and 5, which
 * this tree reports as 3. */
#define AUDIO_CCCI_VERSION_PATH "/sys/kernel/ccci/version"
#define AUDIO_CCCI_PORT_VERSION_DEFAULT 3
#define AUDIO_CCCI_PORT_VERSION_ECCCI_3 3
#define AUDIO_CCCI_PORT_VERSION_ECCCI_5 5

/* CCCI_IOC_GET_MD_STATE _IOR('C', 1, unsigned int): magic at
 * eccci1/ccci_core.h:496, command at :498; handler at
 * eccci1/port_proxy.c:1254-1262 returns the MD state for user via
 * put_user(). */
#define AUDIO_CCCI_IOC_GET_MD_STATE _IOR('C', 1, unsigned int)
/* enum MD_STATE_FOR_USER at include/mt-plat/mtk_ccci_common.h:326-331:
 * MD_STATE_READY = 2 (:329).  (eccci1 includes mtk_ccci_common.h, not
 * mt_ccci_common.h.) */
#define AUDIO_CCCI_MD_STATE_READY 2

/* 3456 bytes, CCCI_MTU = 3584 - 128 at eccci1/mt6735/ccci_config.h:107.
 * ccci_aud carries PORT_F_USER_HEADER, so the write path rejects counts
 * larger than CCCI_MTU + sizeof(struct ccci_header)
 * (eccci1/port_char.c:184-188); ports without the flag are clamped to
 * CCCI_MTU (:195). */
#define AUDIO_CCCI_MTU 3456

/* The speech port runs on CCCI_PCM_TX: enum CCCI_CH at
 * eccci1/ccci_core.h:595-596 (CCCI_PCM_RX = 4, CCCI_PCM_TX = 5); the port
 * table entry pairs CCCI_PCM_TX/CCCI_PCM_RX at eccci1/port_cfg.c:45. */
#define AUDIO_CCCI_CHANNEL_PCM_TX 5

/* struct ccci_header, include/mt-plat/mtk_ccci_common.h:80-86: u32 data[2],
 * u16 channel:16, u16 seq_num:15, u16 assert_bit:1, u32 reserved; 16 bytes,
 * packed.  A plain uint16_t holds the channel and the seq/assert bits,
 * zero in both forms. */
struct audio_ccci_header {
    uint32_t data[2];
    uint16_t channel;
    uint16_t seq_assert;
    uint32_t reserved;
} __attribute__((packed));

#endif /* MTKOSS_AUDIO_CCCI_H */
