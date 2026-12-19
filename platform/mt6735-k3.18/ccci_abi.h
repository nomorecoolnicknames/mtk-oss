// SPDX-License-Identifier: Apache-2.0
#ifndef MTKOSS_PLATFORM_MT6735_K318_CCCI_ABI_H
#define MTKOSS_PLATFORM_MT6735_K318_CCCI_ABI_H

#include <stdint.h>
#include <sys/ioctl.h>

/* CCCI ioctl requests, drivers/misc/mediatek/include/mt-plat/mt_ccci_common.h:328 */
#define CCCI_IOC_MAGIC 'C'
#define CCCI_IOC_MD_RESET _IO(CCCI_IOC_MAGIC, 0)                            /* :329 */
#define CCCI_IOC_FORCE_MD_ASSERT _IO(CCCI_IOC_MAGIC, 4)                     /* :333 */
#define CCCI_IOC_DO_MD_RST _IO(CCCI_IOC_MAGIC, 6)                           /* :335 */
#define CCCI_IOC_SEND_RUN_TIME_DATA _IO(CCCI_IOC_MAGIC, 7)                  /* :336 */
#define CCCI_IOC_GET_MD_INFO _IOR(CCCI_IOC_MAGIC, 8, unsigned int)          /* :337 */
#define CCCI_IOC_SEND_STOP_MD_REQUEST _IO(CCCI_IOC_MAGIC, 10)               /* :339 */
#define CCCI_IOC_SEND_START_MD_REQUEST _IO(CCCI_IOC_MAGIC, 11)              /* :340 */
#define CCCI_IOC_DO_STOP_MD _IO(CCCI_IOC_MAGIC, 12)                         /* :341 */
#define CCCI_IOC_DO_START_MD _IO(CCCI_IOC_MAGIC, 13)                        /* :342 */
#define CCCI_IOC_SIM_SWITCH _IOW(CCCI_IOC_MAGIC, 20, unsigned int)          /* :349 */
#define CCCI_IOC_SEND_BATTERY_INFO _IO(CCCI_IOC_MAGIC, 21)                  /* :350 */
#define CCCI_IOC_SIM_SWITCH_TYPE _IOR(CCCI_IOC_MAGIC, 22, unsigned int)     /* :351 */
#define CCCI_IOC_STORE_SIM_MODE _IOW(CCCI_IOC_MAGIC, 23, unsigned int)      /* :352 */
#define CCCI_IOC_RELOAD_MD_TYPE _IO(CCCI_IOC_MAGIC, 25)                     /* :354 */
#define CCCI_IOC_SET_MD_IMG_EXIST _IOW(CCCI_IOC_MAGIC, 29, unsigned int)    /* :358 */
#define CCCI_IOC_GET_MD_TYPE _IOR(CCCI_IOC_MAGIC, 31, unsigned int)         /* :360 */
/* The kernel copies IMG_POSTFIX_LEN bytes, not sizeof(unsigned int):
 * port_char.c:771-777 copy_to_user(arg, md->post_fix, IMG_POSTFIX_LEN),
 * and mt_ccci_common.h:780 defines that as 16. */
#define CCCI_IOC_GET_EXT_MD_POST_FIX _IOR(CCCI_IOC_MAGIC, 34, unsigned int) /* :363 */
#define CCCI_IMG_POSTFIX_LEN 16                                            /* :780 */
#define CCCI_IOC_UPDATE_SIM_SLOT_CFG _IOW(CCCI_IOC_MAGIC, 38, unsigned int) /* :367 */
#define CCCI_IOC_GET_CFG_SETTING _IOW(CCCI_IOC_MAGIC, 39, unsigned int)     /* :368 */
#define CCCI_IOC_SET_MD_SBP_CFG _IOW(CCCI_IOC_MAGIC, 40, unsigned int)      /* :370 */
#define CCCI_IOC_GET_MD_SBP_CFG _IOW(CCCI_IOC_MAGIC, 41, unsigned int)      /* :371 */
#define CCCI_IOC_SEND_SIGNAL_TO_USER _IOW(CCCI_IOC_MAGIC, 43, unsigned int) /* :374 */

/* Not defined by the kernel header; port_char.c:914 answers -ENOTTY. */
#define CCCI_IOC_MDLOG_BOOT_DATA _IOW(CCCI_IOC_MAGIC, 47, unsigned char[64])

/* IPC port requests, mt_ccci_common.h:382 */
#define CCCI_IPC_MAGIC 'P'
#define CCCI_IPC_UPDATE_TIME _IO(CCCI_IPC_MAGIC, 4)      /* :388 */
#define CCCI_IPC_WAIT_TIME_UPDATE _IO(CCCI_IPC_MAGIC, 5) /* :389 */
#define CCCI_IPC_UPDATE_TIMEZONE _IO(CCCI_IPC_MAGIC, 6)  /* :390 */

/* struct ccci_header, mt_ccci_common.h:75-83;
 * drivers/misc/mediatek/eccci/port_char.c:192 overwrites
 * channel/seq_num/assert_bit as one 32-bit word. */
struct ccci_header {
    uint32_t data[2];
    union {
        struct {
            uint16_t channel;
            uint16_t seq_num : 15;
            uint16_t assert_bit : 1;
        };
        uint32_t chan_seq;
    };
    uint32_t reserved;
} __attribute__((packed));

/* struct ccci_setting, drivers/misc/mediatek/eccci/ccci_support.h:7-11 */
struct ccci_setting {
    int sim_mode;
    int slot1_mode;
    int slot2_mode;
};

/* MD_LOAD_TYPE and MAX_IMG_NUM, mt_ccci_common.h:36-54 */
enum ccci_md_load_type {
    CCCI_MD_TYPE_INVALID = 0,
    CCCI_MD_IMG_2G = 1,
    CCCI_MD_IMG_3G,
    CCCI_MD_IMG_WG,
    CCCI_MD_IMG_TG,
    CCCI_MD_IMG_LWG,
    CCCI_MD_IMG_LTG,
    CCCI_MD_IMG_SGLTE,
    CCCI_MD_IMG_ULTG,
    CCCI_MD_IMG_ULWG,
    CCCI_MD_IMG_ULWTG,
    CCCI_MD_IMG_ULWCG,
    CCCI_MD_IMG_ULWCTG,
    CCCI_MD_IMG_ULTTG,
    CCCI_MD_IMG_ULFWG,
    CCCI_MD_IMG_ULFWCG,
    CCCI_MAX_IMG_NUM = CCCI_MD_IMG_ULFWCG,
};

/* Firmware image type names, drivers/misc/mediatek/ccci_util/ccci_util_lib_load_img.c:44-53;
 * scan path format, ccci_util_lib_load_img.c:923 and port_char.c:729. */
#define CCCI_FW_IMAGE_FORMAT "modem_%d_%s_n.img"
/* Image-type names from the kernel table, ccci_util_lib_load_img.c:44-53. */
#define CCCI_FW_IMAGE_TYPE_TABLE(X) \
    X(CCCI_MD_IMG_2G, "2g")         \
    X(CCCI_MD_IMG_3G, "3g")         \
    X(CCCI_MD_IMG_WG, "wg")         \
    X(CCCI_MD_IMG_TG, "tg")         \
    X(CCCI_MD_IMG_LWG, "lwg")       \
    X(CCCI_MD_IMG_LTG, "ltg")       \
    X(CCCI_MD_IMG_SGLTE, "sglte")
#define CCCI_FW_IMAGE_CIP_DIR "/custom/etc/firmware/" /* mt_ccci_common.h:65 */
#define CCCI_FW_IMAGE_DIR "/etc/firmware/"            /* mt_ccci_common.h:64 */

/* CCCI_MD_MSG, drivers/misc/mediatek/include/mt-plat/mt_ccci_common.h:623-641 */
enum ccci_md_msg {
    CCCI_MD_MSG_BOOT_READY = 0xFAF50001,
    CCCI_MD_MSG_BOOT_UP = 0xFAF50002,
    CCCI_MD_MSG_EXCEPTION = 0xFAF50003,
    CCCI_MD_MSG_RESET = 0xFAF50004,
    CCCI_MD_MSG_RESET_RETRY = 0xFAF50005,
    CCCI_MD_MSG_READY_TO_RESET = 0xFAF50006,
    CCCI_MD_MSG_BOOT_TIMEOUT = 0xFAF50007,
    CCCI_MD_MSG_STOP_MD_REQUEST = 0xFAF50008,
    CCCI_MD_MSG_START_MD_REQUEST = 0xFAF50009,
    CCCI_MD_MSG_ENTER_FLIGHT_MODE = 0xFAF5000A,
    CCCI_MD_MSG_LEAVE_FLIGHT_MODE = 0xFAF5000B,
    CCCI_MD_MSG_POWER_ON_REQUEST = 0xFAF5000C,
    CCCI_MD_MSG_POWER_OFF_REQUEST = 0xFAF5000D,
    CCCI_MD_MSG_SEND_BATTERY_INFO = 0xFAF5000E,
    CCCI_MD_MSG_NOTIFY = 0xFAF5000F,
    CCCI_MD_MSG_STORE_NVRAM_MD_TYPE = 0xFAF50010,
    CCCI_MD_MSG_CFG_UPDATE = 0xFAF50011,
};

/* Monitor header values, drivers/misc/mediatek/eccci/ccci_core.h:18 and
 * mt_ccci_common.h:591. */
#define CCCI_MAGIC_NUM 0xFFFFFFFFu
#define CCCI_MONITOR_CH_ID 0xF0000000u

/* md_state, mt_ccci_common.h:645-650 */
enum ccci_md_state {
    MD_STATE_INVALID = 0,
    MD_STATE_BOOTING = 1,
    MD_STATE_READY = 2,
    MD_STATE_EXCEPTION = 3,
};

/* CCCI_MTU, drivers/misc/mediatek/eccci/mt6735/ccci_config.h:78. */
#define CCCI_MTU 3472

#endif
