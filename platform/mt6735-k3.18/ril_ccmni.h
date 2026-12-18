// SPDX-License-Identifier: Apache-2.0
/*
 * Kernel ABI for the MediaTek CCMNI data interfaces and the socket ioctls the
 * RIL uses to configure them on the 3.18 kernel. Line references are to that
 * kernel tree.
 */
#ifndef MTKOSS_PLATFORM_MT6735_K318_RIL_CCMNI_H
#define MTKOSS_PLATFORM_MT6735_K318_RIL_CCMNI_H

#include <stdint.h>

/*
 * The ECCCI network ports register one netdev per PDP context named
 * "ccmni<N>": drivers/misc/mediatek/eccci/port_net.c:186-188 sets
 * ccmni_num = 8 and name = "ccmni"; drivers/misc/mediatek/eccci/port_cfg.c:8-16
 * lists ccmni0..ccmni7; drivers/misc/mediatek/ccmni/ccmni.c:691 formats
 * "%s%d".
 */
#define RIL_CCMNI_IFNAME_FMT "ccmni%d"
#define RIL_CCMNI_MAX_INTERFACES 8

/* Socket ioctl numbers, include/uapi/linux/sockios.h:36-39,61. */
#define RIL_CCMNI_SIOCGIFFLAGS 0x8913
#define RIL_CCMNI_SIOCSIFFLAGS 0x8914
#define RIL_CCMNI_SIOCSIFADDR 0x8916
#define RIL_CCMNI_SIOCGIFINDEX 0x8933

/* IFF_UP bit, include/uapi/linux/if.h:71. */
#define RIL_CCMNI_IFF_UP 0x0001

/* struct ifreq: include/uapi/linux/if.h:203-226; IFNAMSIZ at :26, the
 * flags/ivalue union member at :216-218. */
#define RIL_CCMNI_IFNAMSIZ 16
#define RIL_CCMNI_IFREQ_SIZE 32
#define RIL_CCMNI_IFREQ_DATA_OFFSET 16

/* struct sockaddr_in: include/uapi/linux/in.h:216-225; sin_family at +0,
 * sin_port at +2, sin_addr at +4, padded to 16 bytes. */
#define RIL_CCMNI_SOCKADDR_IN_SIZE 16
#define RIL_CCMNI_SIN_FAMILY_OFFSET 0
#define RIL_CCMNI_SIN_PORT_OFFSET 2
#define RIL_CCMNI_SIN_ADDR_OFFSET 4

/* struct ifreq as the kernel reads it for the four socket ioctls above. */
struct ril_ccmni_ifreq {
    char name[RIL_CCMNI_IFNAMSIZ];
    union {
        struct {
            uint16_t family;
            uint16_t port;
            uint32_t addr;
            uint8_t zero[8];
        } in;
        int16_t flags;
        int32_t ifindex;
        uint8_t raw[RIL_CCMNI_IFREQ_SIZE - RIL_CCMNI_IFREQ_DATA_OFFSET];
    } u;
};

/* struct in6_ifreq: include/uapi/linux/ipv6.h:29-33. */
struct ril_ccmni_in6_ifreq {
    uint8_t addr[16];
    uint32_t prefixlen;
    int32_t ifindex;
};

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(struct ril_ccmni_ifreq) == RIL_CCMNI_IFREQ_SIZE, "ifreq ABI");
_Static_assert(sizeof(struct ril_ccmni_in6_ifreq) == 24, "in6_ifreq ABI");
#endif

#endif /* MTKOSS_PLATFORM_MT6735_K318_RIL_CCMNI_H */
