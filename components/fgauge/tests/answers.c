// SPDX-License-Identifier: Apache-2.0
/*
 * Probes the answers the emulated kernel gives for the fuel-gauge kernel
 * interfaces.  Expected values and their kernel evidence are checked by
 * tests/run.sh.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "fgauge_kernel.h"

static const char* err_name(int e) {
    switch (e) {
        case ENOENT:
            return "ENOENT";
        case EACCES:
            return "EACCES";
        case EPROTONOSUPPORT:
            return "EPROTONOSUPPORT";
        case ESOCKTNOSUPPORT:
            return "ESOCKTNOSUPPORT";
        default:
            return "other";
    }
}

int main(void) {
    int fd, e;
    ssize_t n;

    setvbuf(stdout, NULL, _IONBF, 0);

    fd = socket(AF_NETLINK, SOCK_DGRAM, FGAUGE_NETLINK_PROTOCOL);
    e = errno;
    printf("socket(dgram,proto=%d) ret=%d errno=%s\n", FGAUGE_NETLINK_PROTOCOL, fd,
           fd < 0 ? err_name(e) : "-");

    fd = socket(AF_NETLINK, SOCK_RAW, FGAUGE_NETLINK_PROTOCOL);
    e = errno;
    printf("socket(raw,proto=%d) ret=%d errno=%s\n", FGAUGE_NETLINK_PROTOCOL, fd,
           fd < 0 ? err_name(e) : "-");

    fd = open(FGAUGE_KMSG_DEVICE, O_WRONLY);
    e = errno;
    printf("open(kmsg,O_WRONLY) ret=%s\n", fd < 0 ? "-1" : "fd");
    if (fd < 0) printf("open(kmsg) errno=%s\n", err_name(e));

    if (fd >= 0) {
        n = write(fd, "<5>probe\n", 9);
        e = errno;
        printf("write(kmsg,9) ret=%d\n", (int)n);
        if (n < 0) printf("write(kmsg) errno=%s\n", err_name(e));
        printf("close(kmsg) ret=%d\n", close(fd));
    }

    fd = open(FGAUGE_DAEMON_LOG_LEVEL_ATTR, O_WRONLY);
    e = errno;
    printf("open(log_level,O_WRONLY) ret=%d errno=%s\n", fd, fd < 0 ? err_name(e) : "-");

    if (access(FGAUGE_DAEMON_LOG_LEVEL_ATTR, W_OK) == 0) {
        printf("access(log_level,W_OK) ret=0\n");
    } else {
        e = errno;
        printf("access(log_level,W_OK) ret=-1 errno=%s\n", err_name(e));
    }

    fd = open(FGAUGE_DAEMON_DISABLE_ATTR, O_WRONLY);
    e = errno;
    printf("open(disable,O_WRONLY) ret=%d errno=%s\n", fd, fd < 0 ? err_name(e) : "-");

    printf("DONE\n");
    return 0;
}
