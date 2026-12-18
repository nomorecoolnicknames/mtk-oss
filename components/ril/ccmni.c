// SPDX-License-Identifier: Apache-2.0
/*
 * Bring the MTK CCMNI data interface up the way the stock RIL does: set
 * IFF_UP and the IPv4/IPv6 addresses with socket ioctls on the netdev the
 * CCMNI driver created for the activated PDP context.  SPEC.md §9 lists the
 * commands and ioctls; the kernel ABI is in platform/mt6735-k3.18/ril_ccmni.h.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include "ccmni.h"
#include "ril_kernel.h"

int ccmni_name(int cid, char* buf, size_t len) {
    if (!buf || len == 0) return -1;
    snprintf(buf, len, RIL_CCMNI_IFNAME_FMT, cid);
    return 0;
}

static int set_up_flag(const char* ifname, int up) {
    struct ril_ccmni_ifreq ifr;
    int fd;

    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    memset(&ifr, 0, sizeof(ifr));
    snprintf(ifr.name, sizeof(ifr.name), "%s", ifname);
    if (ioctl(fd, RIL_CCMNI_SIOCGIFFLAGS, &ifr) < 0) {
        close(fd);
        return -1;
    }
    if (up)
        ifr.u.flags = (int16_t)(ifr.u.flags | RIL_CCMNI_IFF_UP);
    else
        ifr.u.flags = (int16_t)(ifr.u.flags & ~RIL_CCMNI_IFF_UP);
    if (ioctl(fd, RIL_CCMNI_SIOCSIFFLAGS, &ifr) < 0) {
        close(fd);
        return -1;
    }
    close(fd);
    return 0;
}

int ccmni_up(const char* ifname) {
    return set_up_flag(ifname, 1);
}

int ccmni_down(const char* ifname) {
    return set_up_flag(ifname, 0);
}

int ccmni_set_v4(const char* ifname, const char* address) {
    struct ril_ccmni_ifreq ifr;
    int fd;

    if (!address || !address[0]) return -1;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    memset(&ifr, 0, sizeof(ifr));
    snprintf(ifr.name, sizeof(ifr.name), "%s", ifname);
    ifr.u.in.family = AF_INET;
    ifr.u.in.port = 0;
    if (inet_pton(AF_INET, address, &ifr.u.in.addr) != 1) {
        close(fd);
        return -1;
    }
    if (ioctl(fd, RIL_CCMNI_SIOCSIFADDR, &ifr) < 0) {
        close(fd);
        return -1;
    }
    close(fd);
    return 0;
}

int ccmni_set_v6(const char* ifname, const char* address) {
    struct ril_ccmni_ifreq ifr;
    struct ril_ccmni_in6_ifreq ifr6;
    int fd;

    if (!address || !address[0]) return -1;
    fd = socket(AF_INET6, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    memset(&ifr, 0, sizeof(ifr));
    snprintf(ifr.name, sizeof(ifr.name), "%s", ifname);
    if (ioctl(fd, RIL_CCMNI_SIOCGIFINDEX, &ifr) < 0) {
        close(fd);
        return -1;
    }
    memset(&ifr6, 0, sizeof(ifr6));
    if (inet_pton(AF_INET6, address, ifr6.addr) != 1) {
        close(fd);
        return -1;
    }
    ifr6.prefixlen = 0x40;
    ifr6.ifindex = ifr.u.ifindex;
    if (ioctl(fd, RIL_CCMNI_SIOCSIFADDR, &ifr6) < 0) {
        close(fd);
        return -1;
    }
    close(fd);
    return 0;
}

int ccmni_configure(const char* ifname, const char* v4, const char* v6) {
    int rc = ccmni_up(ifname);

    if (v4 && v4[0]) ccmni_set_v4(ifname, v4);
    if (v6 && v6[0]) ccmni_set_v6(ifname, v6);
    return rc;
}
