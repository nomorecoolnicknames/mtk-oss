// SPDX-License-Identifier: Apache-2.0
/*
 * Answers of the stub test emulator, checked against the kernel ABI.
 *
 * The probe asks the emulator the questions the tested binaries ask and
 * prints the answers; tests/run.sh compares them with the kernel answers
 * listed in SPEC.md section 5.
 *
 *   open(missing)                 ENOENT (absent platform attribute; see
 *                                 SPEC.md section 5)
 *   open(ro, O_RDWR)              EACCES (0444 proc entry)
 *   open(rw), read(rw)            fd, content
 *   write(rw)                     count (sysfs store returns the count)
 *   access()                      ENOENT / EACCES (W_OK) / 0
 *   unmodelled ioctl              -1/ENOTTY
 *   poll(text attribute)          POLLIN (DEFAULT_POLLMASK)
 *   read(chr)                     EAGAIN, not modelled (no test relies on it)
 */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "stubs_kernel.h"

#define RW STUBS_BOOT_MODE_ATTR
#define RO STUBS_AED_PROC_REBOOT_REASON
#define MISSING STUBS_MRDUMP_VERSION_ATTR
#define CHR STUBS_AED_DEV_EE

int main(void) {
    char buf[128];
    int fd, ret;
    struct pollfd pfd;

    setvbuf(stdout, NULL, _IONBF, 0);

    errno = 0;
    ret = open(MISSING, O_RDONLY);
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
    if (ret >= 0) close(ret);

    fd = open(RW, O_RDWR);
    printf("open(rw) ret=%s\n", fd < 0 ? "error" : "fd");
    if (fd >= 0) {
        ssize_t n = read(fd, buf, sizeof(buf) - 1);
        if (n > 0) buf[n] = '\0';
        printf("read(rw) n=%d match=%s\n", (int)n,
               n > 0 && !strcmp(buf, STUBS_DEFAULT_BOOT_MODE_TEXT) ? "yes" : "no");
        ret = (int)write(fd, "probe\n", 6);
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
        printf("poll(ro) ret=%d revents=%s\n", ret, (pfd.revents & POLLIN) ? "POLLIN" : "none");
        close(fd);
    }

    fd = open(CHR, O_RDONLY);
    if (fd >= 0) {
        errno = 0;
        ret = (int)read(fd, buf, sizeof(buf));
        printf("read(chr) ret=%d errno=%s UNMODELLED\n", ret,
               ret < 0 && errno == EAGAIN ? "EAGAIN" : "-");
        close(fd);
    }

    printf("DONE\n");
    return 0;
}
