// SPDX-License-Identifier: Apache-2.0
/*
 * Answers of the thermal test emulator, checked against the kernel ABI.
 *
 * The differential test compares stock binaries with the reference "no
 * daemon" and cannot see a wrong world both accept. This probe asks the
 * emulator the same questions the stock programs ask and prints the answers,
 * which run.sh compares with the kernel source's answers (SPEC.md section 2).
 *
 *   open(missing)                 ENOENT
 *   open(ro, O_RDWR)              EACCES (0444 root:root or root:system)
 *   open(ro, O_RDONLY) + read     fixture content
 *   open(rw, O_RDWR) + write      fd, count (proc_reg_write)
 *   access()                      ENOENT / EACCES / 0
 *   unmodelled ioctl              -1/ENOTTY (proc_reg_unlocked_ioctl)
 *   poll(proc attribute)          DEFAULT_POLLMASK (proc_reg_poll)
 */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "thermal_config.h"
#include "thermal_kernel.h"

#define RW THERMAL_PROC_CLWMT_PID
#define RO THERMAL_PROC_MDM_MDINFOEX_THRE
#define MISSING THERMAL_PROC_DIR "/missing"

int main(void) {
    char buf[128];
    int fd, ret;
    struct pollfd pfd;
    struct thermal_config cfg;

    thermal_config_load(&cfg);

    errno = 0;
    ret = open(MISSING, O_RDWR);
    printf("open(missing) ret=%d errno=%s\n", ret,
           ret < 0 ? (errno == ENOENT ? "ENOENT" : "other") : "fd");

    errno = 0;
    ret = open(RO, O_RDWR);
    printf("open(ro,O_RDWR) ret=%d errno=%s\n", ret,
           ret < 0 ? (errno == EACCES ? "EACCES" : "other") : "fd");
    if (ret >= 0) close(ret);

    errno = 0;
    ret = open(RO, O_RDONLY);
    printf("open(ro,O_RDONLY) ret=%s\n", ret < 0 ? "error" : "fd");
    if (ret >= 0) {
        ssize_t n = read(ret, buf, sizeof(buf) - 1);
        if (n > 0) buf[n] = '\0';
        printf("read(ro) match=%s\n", n > 0 && !strcmp(buf, cfg.mdinfoex_thre) ? "yes" : "no");
        close(ret);
    }

    fd = open(RW, O_RDWR);
    printf("open(rw) ret=%s\n", fd < 0 ? "error" : "fd");
    if (fd >= 0) {
        ret = (int)write(fd, "4321", 4);
        printf("write(rw) ret=%d\n", ret);
        close(fd);
    }

    printf("access(missing,F_OK) ret=%d\n", access(MISSING, F_OK));
    printf("access(ro,W_OK) ret=%d\n", access(RO, W_OK));
    printf("access(rw,W_OK) ret=%d\n", access(RW, W_OK));

    fd = open(RW, O_RDWR);
    if (fd >= 0) {
        errno = 0;
        ret = ioctl(fd, 0xc4689107, buf);
        printf("ioctl(rw,unmodelled) ret=%d errno=%s\n", ret,
               ret < 0 ? (errno == ENOTTY ? "ENOTTY" : "other") : "SUCCESS");
        close(fd);
    }

    fd = open(RO, O_RDONLY);
    if (fd >= 0) {
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        ret = poll(&pfd, 1, 0);
        printf("poll(ro) ret=%d revents=%s\n", ret,
               (pfd.revents & (POLLIN | POLLOUT | POLLRDNORM | POLLWRNORM)) ==
                               (POLLIN | POLLOUT | POLLRDNORM | POLLWRNORM)
                       ? "DEFAULT_POLLMASK"
                       : "other");
        close(fd);
    }

    thermal_config_free(&cfg);
    printf("DONE\n");
    return 0;
}
