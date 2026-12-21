// SPDX-License-Identifier: Apache-2.0
//
// CCCI kernel ABI, MediaTek MT6735 family, Linux 4.9 kernel line.
//
// Ported from the 3.18 platform header. Every value below was re-verified
// against the 4.9 kernel source; citations are kernel-relative file:line.
//
// Which driver is built (verified): drivers/misc/mediatek/Makefile:103-107
// descends into eccci1/ when CONFIG_MACH_MT6735M=y and into eccci/
// otherwise; the defconfig sets CONFIG_MACH_MT6735M=y (arch/arm64/configs/m5c_defconfig:343) and
// CONFIG_MTK_ECCCI_DRIVER=y (arch/arm64/configs/m5c_defconfig:1507), so the built driver is
// drivers/misc/mediatek/eccci1/. eccci/ and dual_ccci/ are not compiled
// (CONFIG_MTK_CCCI_EXT is unset, arch/arm64/configs/m5c_defconfig:1505). All citations below are
// to the built driver unless noted.
//
// Driver files cited (4.9 tree):
//   drivers/misc/mediatek/eccci1/ccci_core.h             ioctl numbers, magic
//   drivers/misc/mediatek/include/mt-plat/mtk_ccci_common.h
//                                                          ccci_header, MD_LOAD_TYPE,
//                                                          MD_STATE_FOR_USER, paths
//                                                          (included by eccci1/ccci_core.h:27)
//   drivers/misc/mediatek/eccci1/ccci_support.h          struct ccci_setting
//   drivers/misc/mediatek/eccci1/port_char.c             char-port ioctl entry, TX header
//   drivers/misc/mediatek/eccci1/port_proxy.c            ioctl dispatch, monitor messages
//   drivers/misc/mediatek/eccci1/port_ipc.c              IPC port ioctls
//   drivers/misc/mediatek/eccci1/port_sysmsg.c           battery-info monitor message
//   drivers/misc/mediatek/eccci1/ccci_fsm.c              boot/exception monitor messages
//   drivers/misc/mediatek/eccci1/mt6735/ccci_config.h    CCCI_MTU
//   drivers/misc/mediatek/ccci_util/ccci_util_lib_load_img.c  image names
//
// Layout changes vs 3.18 that this header absorbs:
//   * The ioctl block moved from include/mt-plat/mt_ccci_common.h to
//     eccci1/ccci_core.h; all request numbers are unchanged.
//   * The common header the driver includes is mt-plat/mtk_ccci_common.h
//     (a second copy, mt-plat/mt_ccci_common.h, also exists in the tree;
//     both agree on every value cited here -- see the porting report).
//   * The monitor opcode numbering on the wire is the 3.18 numbering: the
//     built driver translates its internal 4.9 opcodes back to the legacy
//     numbers before queueing them to /dev/ccci_monitor (see
//     enum ccci_md_msg below).
#ifndef MTKOSS_PLATFORM_MT6735_K49_CCCI_ABI_H
#define MTKOSS_PLATFORM_MT6735_K49_CCCI_ABI_H

#include <stdint.h>
#include <sys/ioctl.h>

/* CCCI ioctl requests, drivers/misc/mediatek/eccci1/ccci_core.h:496-585.
 * All numbers identical to 3.18; only the defining header moved.
 * Dispatch: eccci1/port_char.c:273-291 (dev_char_ioctl) ->
 * eccci1/port_proxy.c:1224 (port_proxy_user_ioctl); unhandled commands
 * get -ENOTTY (port_proxy.c:1725-1734). */
#define CCCI_IOC_MAGIC 'C'                                           /* ccci_core.h:496 */
#define CCCI_IOC_MD_RESET _IO(CCCI_IOC_MAGIC, 0)                     /* :497 */
#define CCCI_IOC_FORCE_MD_ASSERT _IO(CCCI_IOC_MAGIC, 4)             /* :501 */
#define CCCI_IOC_DO_MD_RST _IO(CCCI_IOC_MAGIC, 6)                    /* :503 */
#define CCCI_IOC_SEND_RUN_TIME_DATA _IO(CCCI_IOC_MAGIC, 7)           /* :504 */
#define CCCI_IOC_GET_MD_INFO _IOR(CCCI_IOC_MAGIC, 8, unsigned int)   /* :505 */
#define CCCI_IOC_SEND_STOP_MD_REQUEST _IO(CCCI_IOC_MAGIC, 10)        /* :507 */
#define CCCI_IOC_SEND_START_MD_REQUEST _IO(CCCI_IOC_MAGIC, 11)       /* :508 */
#define CCCI_IOC_DO_STOP_MD _IO(CCCI_IOC_MAGIC, 12)                  /* :509 */
#define CCCI_IOC_DO_START_MD _IO(CCCI_IOC_MAGIC, 13)                 /* :510 */
#define CCCI_IOC_SIM_SWITCH _IOW(CCCI_IOC_MAGIC, 20, unsigned int)   /* :517 */
#define CCCI_IOC_SEND_BATTERY_INFO _IO(CCCI_IOC_MAGIC, 21)           /* :518 */
#define CCCI_IOC_SIM_SWITCH_TYPE _IOR(CCCI_IOC_MAGIC, 22, unsigned int)  /* :519 */
#define CCCI_IOC_STORE_SIM_MODE _IOW(CCCI_IOC_MAGIC, 23, unsigned int)   /* :520 */
#define CCCI_IOC_RELOAD_MD_TYPE _IO(CCCI_IOC_MAGIC, 25)              /* :522 */
#define CCCI_IOC_SET_MD_IMG_EXIST _IOW(CCCI_IOC_MAGIC, 29, unsigned int) /* :526 */
#define CCCI_IOC_GET_MD_TYPE _IOR(CCCI_IOC_MAGIC, 31, unsigned int)  /* :528 */
/* The kernel copies IMG_POSTFIX_LEN bytes, not sizeof(unsigned int):
 * eccci1/port_proxy.c:1570-1575 copy_to_user(arg, ccci_md_get_post_fix(...),
 * IMG_POSTFIX_LEN), and mtk_ccci_common.h:487 defines that as 16. Same
 * quirk as 3.18. */
#define CCCI_IOC_GET_EXT_MD_POST_FIX _IOR(CCCI_IOC_MAGIC, 34, unsigned int) /* :531 */
#define CCCI_IMG_POSTFIX_LEN 16                                     /* mtk_ccci_common.h:487 */
#define CCCI_IOC_UPDATE_SIM_SLOT_CFG _IOW(CCCI_IOC_MAGIC, 38, unsigned int) /* :535 */
/* Declared _IOW(..., unsigned int) but the kernel copy_to_user()s
 * sizeof(struct ccci_setting) == 12 bytes (eccci1/port_proxy.c:1631-1638,
 * struct at eccci1/ccci_support.h:20-24). Same quirk as 3.18. */
#define CCCI_IOC_GET_CFG_SETTING _IOW(CCCI_IOC_MAGIC, 39, unsigned int)    /* :536 */
#define CCCI_IOC_SET_MD_SBP_CFG _IOW(CCCI_IOC_MAGIC, 40, unsigned int)     /* :538 */
#define CCCI_IOC_GET_MD_SBP_CFG _IOW(CCCI_IOC_MAGIC, 41, unsigned int)     /* :539 */
#define CCCI_IOC_SEND_SIGNAL_TO_USER _IOW(CCCI_IOC_MAGIC, 43, unsigned int) /* :542 */

/* Request nr 47. 3.18: not defined by the kernel header and answered
 * -ENOTTY. 4.9 (built eccci1 driver): the kernel defines nr 47 as
 * CCCI_IOC_SET_BOOT_DATA _IOW('C', 47, unsigned int[16])
 * (eccci1/ccci_core.h:547) and handles it at eccci1/port_proxy.c:1323-1347,
 * copying 64 bytes into a local unsigned int md_boot_data[16]
 * (declared at port_proxy.c:1233). unsigned int[16] and unsigned char[64]
 * encode the same 64-byte write request, so the number is unchanged; only
 * the kernel's behaviour changed (handled, not -ENOTTY). */
#define CCCI_IOC_MDLOG_BOOT_DATA _IOW(CCCI_IOC_MAGIC, 47, unsigned char[64])
#define CCCI_IOC_SET_BOOT_DATA CCCI_IOC_MDLOG_BOOT_DATA             /* eccci1/ccci_core.h:547 */

/* Request nr 46, for completeness: the built driver defines it as
 * CCCI_IOC_RESET_AP _IOW('C', 46, unsigned int) (eccci1/ccci_core.h:544),
 * but the handler exists only under CONFIG_MTK_SIM_LOCK_POWER_ON_WRITE_PROTECT
 * (eccci1/port_proxy.c:1640-1649), which this defconfig leaves unset
 * (arch/arm64/configs/m5c_defconfig:1511), so nr 46 answers -ENOTTY here. (The unbuilt eccci/
 * driver reuses nr 46 for CCCI_IOC_SIM_LOCK_RANDOM_PATTERN.) */

/* IPC port requests, drivers/misc/mediatek/eccci1/ccci_core.h:577-585;
 * handled in drivers/misc/mediatek/eccci1/port_ipc.c:144 (UPDATE_TIME),
 * :154 (WAIT_TIME_UPDATE), :160 (UPDATE_TIMEZONE). Numbers identical to
 * 3.18; the defining header moved from mt_ccci_common.h to eccci1/ccci_core.h. */
#define CCCI_IPC_MAGIC 'P'                                           /* :577 */
#define CCCI_IPC_UPDATE_TIME _IO(CCCI_IPC_MAGIC, 4)                  /* :583 */
#define CCCI_IPC_WAIT_TIME_UPDATE _IO(CCCI_IPC_MAGIC, 5)             /* :584 */
#define CCCI_IPC_UPDATE_TIMEZONE _IO(CCCI_IPC_MAGIC, 6)              /* :585 */

/* struct ccci_header, drivers/misc/mediatek/include/mt-plat/mtk_ccci_common.h:80-87.
 * The kernel declares the third word as bitfields
 * (u16 channel:16; u16 seq_num:15; u16 assert_bit:1) without the chan_seq
 * union; the layout is identical to 3.18. On TX the kernel writes the
 * channel bitfield (eccci1/port_char.c:206 and :226, ccci_h->channel =
 * port->tx_ch), which read-modify-writes the whole 32-bit word containing
 * channel/seq_num/assert_bit, same effect as the 3.18 word overwrite. */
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

/* struct ccci_setting, drivers/misc/mediatek/eccci1/ccci_support.h:20-24
 * (the built driver keeps the literal 3.18 struct name and layout: three
 * ints). Returned by CCCI_IOC_GET_CFG_SETTING
 * (eccci1/port_proxy.c:1631-1638, copy_to_user of sizeof(struct
 * ccci_setting)). */
struct ccci_setting {
    int sim_mode;
    int slot1_mode;
    int slot2_mode;
};

/* MD_LOAD_TYPE, drivers/misc/mediatek/include/mt-plat/mtk_ccci_common.h:36-60.
 * Values 0-15 identical to 3.18. 4.9 adds six image types (16-21) and moves
 * MAX_IMG_NUM from modem_ulfwcg to modem_ulfctg (:58-59). */
enum ccci_md_load_type {
    CCCI_MD_TYPE_INVALID = 0,    /* md_type_invalid, :37 */
    CCCI_MD_IMG_2G = 1,         /* modem_2g, :38 */
    CCCI_MD_IMG_3G,             /* :39 */
    CCCI_MD_IMG_WG,             /* :40 */
    CCCI_MD_IMG_TG,             /* :41 */
    CCCI_MD_IMG_LWG,            /* :42 */
    CCCI_MD_IMG_LTG,            /* :43 */
    CCCI_MD_IMG_SGLTE,          /* :44 */
    CCCI_MD_IMG_ULTG,           /* :45 */
    CCCI_MD_IMG_ULWG,           /* :46 */
    CCCI_MD_IMG_ULWTG,          /* :47 */
    CCCI_MD_IMG_ULWCG,          /* :48 */
    CCCI_MD_IMG_ULWCTG,         /* :49 */
    CCCI_MD_IMG_ULTTG,          /* :50 */
    CCCI_MD_IMG_ULFWG,          /* :51 */
    CCCI_MD_IMG_ULFWCG,         /* :52 */
    /* Added in 4.9 (:53-58); no 3.18 counterpart. */
    CCCI_MD_IMG_ULCTG,          /* modem_ulctg, :53 */
    CCCI_MD_IMG_ULTCTG,         /* modem_ultctg, :54 */
    CCCI_MD_IMG_ULTWG,          /* modem_ultwg, :55 */
    CCCI_MD_IMG_ULTWCG,         /* modem_ultwcg, :56 */
    CCCI_MD_IMG_ULFTG,          /* modem_ulftg, :57 */
    CCCI_MD_IMG_ULFCTG,         /* modem_ulfctg, :58 */
    /* 3.18: CCCI_MD_IMG_ULFWCG (15); 4.9: MAX_IMG_NUM = modem_ulfctg (:59). */
    CCCI_MAX_IMG_NUM = CCCI_MD_IMG_ULFCTG,
};

/* Firmware image names, drivers/misc/mediatek/ccci_util/ccci_util_lib_load_img.c
 * (built via ccci_util/Makefile:41-49; the file includes mtk_ccci_common.h
 * at its :42). Primary image name is "modem_%s.img" with the MD postfix
 * (:953-954); the universal-bin scan format below is tried per image type
 * (:994-996). */
#define CCCI_FW_IMAGE_FORMAT "modem_%d_%s_n.img"   /* ccci_util_lib_load_img.c:995 */
/* Image-type names from the kernel table type_str[], ccci_util_lib_load_img.c:58-80.
 * The 3.18 table stopped at "sglte"; 4.9 lists all 21 types. */
#define CCCI_FW_IMAGE_TYPE_TABLE(X) \
    X(CCCI_MD_IMG_2G, "2g")         /* :59 */     \
    X(CCCI_MD_IMG_3G, "3g")         /* :60 */     \
    X(CCCI_MD_IMG_WG, "wg")         /* :61 */     \
    X(CCCI_MD_IMG_TG, "tg")         /* :62 */     \
    X(CCCI_MD_IMG_LWG, "lwg")       /* :63 */     \
    X(CCCI_MD_IMG_LTG, "ltg")       /* :64 */     \
    X(CCCI_MD_IMG_SGLTE, "sglte")   /* :65 */     \
    X(CCCI_MD_IMG_ULTG, "ultg")     /* :66 */     \
    X(CCCI_MD_IMG_ULWG, "ulwg")     /* :67 */     \
    X(CCCI_MD_IMG_ULWTG, "ulwtg")   /* :68 */     \
    X(CCCI_MD_IMG_ULWCG, "ulwcg")   /* :69 */     \
    X(CCCI_MD_IMG_ULWCTG, "ulwctg") /* :70 */     \
    X(CCCI_MD_IMG_ULTTG, "ulttg")   /* :71 */     \
    X(CCCI_MD_IMG_ULFWG, "ulfwg")   /* :72 */     \
    X(CCCI_MD_IMG_ULFWCG, "ulfwcg") /* :73 */     \
    X(CCCI_MD_IMG_ULCTG, "ulctg")   /* :74 */     \
    X(CCCI_MD_IMG_ULTCTG, "ultctg") /* :75 */     \
    X(CCCI_MD_IMG_ULTWG, "ultwg")   /* :76 */     \
    X(CCCI_MD_IMG_ULTWCG, "ultwcg") /* :77 */     \
    X(CCCI_MD_IMG_ULFTG, "ulftg")   /* :78 */     \
    X(CCCI_MD_IMG_ULFCTG, "ulfctg") /* :79 */
#define CCCI_FW_IMAGE_CIP_DIR "/custom/etc/firmware/" /* mtk_ccci_common.h:71 (CONFIG_MODEM_FIRMWARE_CIP_PATH) */
#define CCCI_FW_IMAGE_DIR "/etc/firmware/"            /* mtk_ccci_common.h:70 (CONFIG_MODEM_FIRMWARE_PATH) */

/* Monitor-channel opcodes as seen on the wire by readers of
 * /dev/ccci_monitor.
 *
 * The built 4.9 driver (eccci1) internally uses a new, smaller opcode set,
 * CCCI_MD_MSG in drivers/misc/mediatek/eccci1/ccci_core.h:793-805
 * (FORCE_STOP_REQUEST=0xFAF50001 .. RANDOM_PATTERN=0xFAF5000A). Before any
 * message is queued to the monitor char dev, port_proxy_send_msg_to_user()
 * translates it back to the legacy 3.18 numbering via
 * port_proxy_legacy_msg() (drivers/misc/mediatek/eccci1/port_proxy.c:625-647
 * and :662-672); messages with no legacy number (RANDOM_PATTERN) are
 * dropped. BOOT_UP/BOOT_READY are queued directly in the legacy numbering
 * (eccci1/ccci_fsm.c:250 and :259). The legacy numbering itself is defined
 * at eccci1/port_proxy.c:605-623 (LEGACY_MSG_*) and matches
 * drivers/misc/mediatek/dual_ccci/include/ccci_md.h:158-174 in this tree.
 *
 * Consequently every value below is IDENTICAL to 3.18 -- the wire protocol
 * did not change. What changed is which opcodes the driver actually emits:
 * RESET_RETRY, BOOT_TIMEOUT, POWER_ON_REQUEST, POWER_OFF_REQUEST and NOTIFY
 * have no send path anywhere in eccci1 (verified by grep over all
 * port_proxy_send_msg_to_user / port_proxy_send_legacy_msg_to_user call
 * sites); the other twelve are emitted (citations per entry).
 *
 * Kernel name note: 0xFAF5000D is called POWER_DOWN_REQUEST in the kernel
 * (eccci1/port_proxy.c:618, dual_ccci/include/ccci_md.h:170); the 3.18
 * name POWER_OFF_REQUEST is kept here. */
enum ccci_md_msg {
    CCCI_MD_MSG_BOOT_READY = 0xFAF50001,       /* eccci1/port_proxy.c:606; sent at eccci1/ccci_fsm.c:259 (HS2 handshake) */
    CCCI_MD_MSG_BOOT_UP = 0xFAF50002,          /* :607; sent at eccci1/ccci_fsm.c:250 (HS1 handshake) */
    CCCI_MD_MSG_EXCEPTION = 0xFAF50003,        /* :608; sent at eccci1/ccci_fsm.c:97 (internal EXCEPTION translated at port_proxy.c:638-639) */
    CCCI_MD_MSG_RESET = 0xFAF50004,            /* :609; sent at eccci1/port_proxy.c:693 via port_proxy_legacy_reset_request (:687-696), reached from the CCCI_IOC_MD_RESET handler (:1281-1297); internal RESET_REQUEST translated at :636-637 */
    CCCI_MD_MSG_RESET_RETRY = 0xFAF50005,      /* :610; numbering confirmed, but no send path exists in eccci1 */
    CCCI_MD_MSG_READY_TO_RESET = 0xFAF50006,   /* :611; sent at eccci1/port_proxy.c:683 via port_proxy_legacy_ready_to_reset (:675-685) once the modem is gated */
    CCCI_MD_MSG_BOOT_TIMEOUT = 0xFAF50007,     /* :612; numbering confirmed, but no send path exists in eccci1 */
    CCCI_MD_MSG_STOP_MD_REQUEST = 0xFAF50008,  /* :613; sent at eccci1/port_proxy.c:1356 (CCCI_IOC_SEND_STOP_MD_REQUEST handler :1348) and eccci1/ccci_core.c:409 (ID_STOP_MD); internal FORCE_STOP_REQUEST translated at :628-629 */
    CCCI_MD_MSG_START_MD_REQUEST = 0xFAF50009, /* :614; sent at eccci1/port_proxy.c:1377 (handler :1369) and eccci1/ccci_core.c:413 (ID_START_MD); internal FORCE_START_REQUEST translated at :632-633 */
    CCCI_MD_MSG_ENTER_FLIGHT_MODE = 0xFAF5000A,/* :615; sent at eccci1/port_proxy.c:1404 and :1417 (deep-flight handlers :1400, :1413) and eccci1/ccci_core.c:422 (ID_ENTER_FLIGHT_MODE); internal FLIGHT_STOP_REQUEST translated at :630-631 */
    CCCI_MD_MSG_LEAVE_FLIGHT_MODE = 0xFAF5000B,/* :616; sent at eccci1/port_proxy.c:1411 and :1430 (handlers :1406, :1425) and eccci1/ccci_core.c:427 (ID_LEAVE_FLIGHT_MODE); internal FLIGHT_START_REQUEST translated at :634-635 */
    CCCI_MD_MSG_POWER_ON_REQUEST = 0xFAF5000C, /* :617; numbering confirmed, but no send path exists in eccci1 (CCCI_IOC_POWER_ON_MD is marked abandoned, eccci1/ccci_core.h:513) */
    CCCI_MD_MSG_POWER_OFF_REQUEST = 0xFAF5000D,/* :618 (kernel name LEGACY_MSG_POWER_DOWN_REQUEST); numbering confirmed, but no send path exists in eccci1 (CCCI_IOC_POWER_OFF_MD abandoned, eccci1/ccci_core.h:514) */
    CCCI_MD_MSG_SEND_BATTERY_INFO = 0xFAF5000E,/* :619; sent at eccci1/port_sysmsg.c:122 when the MD requests battery info on the system channel; internal SEND_BATTERY_INFO translated at :640-641 */
    CCCI_MD_MSG_NOTIFY = 0xFAF5000F,           /* :620; numbering confirmed, but no send path exists in eccci1 */
    CCCI_MD_MSG_STORE_NVRAM_MD_TYPE = 0xFAF50010, /* :621; sent at eccci1/port_proxy.c:1543 (CCCI_IOC_STORE_MD_TYPE handler :1534); internal STORE_NVRAM_MD_TYPE translated at :642-643 */
    CCCI_MD_MSG_CFG_UPDATE = 0xFAF50011,       /* :622; sent at eccci1/port_proxy.c:1612 (CCCI_IOC_UPDATE_SIM_SLOT_CFG handler :1595) and eccci1/ccci_support.c:39 (ccci_store_sim_switch_mode); internal CFG_UPDATE translated at :644-645 */
};

/* Monitor packet layout on the wire: the kernel builds a ccci_header with
 * data[0]=CCCI_MAGIC_NUM, data[1]=msg, channel=CCCI_MONITOR_CH,
 * reserved=arg (eccci1/port_proxy.c:717-723, port_proxy_send_monitor_msg),
 * and the char-port receive path overwrites the channel word with
 * CCCI_MONITOR_CH_ID for monitor-channel messages
 * (eccci1/port_proxy.c:179-181 in port_adjust_skb, applied to every char
 * port via port_char.c:402 and port_proxy.c:205). Readers therefore see
 * data[0]=0xFFFFFFFF, data[1]=opcode, word2=0xF0000000, reserved=arg. */
#define CCCI_MAGIC_NUM 0xFFFFFFFFu      /* eccci1/ccci_core.h:32 */
#define CCCI_MONITOR_CH_ID 0xF0000000u  /* eccci1/ccci_core.h:754 */

/* md_state, drivers/misc/mediatek/include/mt-plat/mtk_ccci_common.h:326-331
 * (MD_STATE_FOR_USER). Values identical to 3.18. */
enum ccci_md_state {
    MD_STATE_INVALID = 0,
    MD_STATE_BOOTING = 1,
    MD_STATE_READY = 2,
    MD_STATE_EXCEPTION = 3,
};

/* CCCI_MTU, drivers/misc/mediatek/eccci1/mt6735/ccci_config.h:107:
 * (3584-128) = 3456. 3.18: 3472. The 4.9 value is used; eccci1/ccci_bm.h:28
 * sizes the 4K skb pool as CCCI_MTU+128. */
#define CCCI_MTU 3456

#endif
