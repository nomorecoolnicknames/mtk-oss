// SPDX-License-Identifier: Apache-2.0
/*
 * Answers of the sensors test emulator, checked against the kernel ABI.
 *
 * The differential tests compare a stock blob with the replacement and cannot
 * see a wrong world that both would accept. This probe asks the emulator the
 * same questions the HAL asks and prints the answers, which run.sh compares
 * with the kernel source's answers (SPEC.md §4, §5, §6).
 *
 *   open(missing)                 ENOENT
 *   open(ro, O_RDWR)              EACCES
 *   open(rw)                      fd
 *   write(rw)                     count
 *   access()                      ENOENT / EACCES / 0
 *   unmodelled ioctl              -1/ENOTTY
 *   poll(text attribute)          POLLIN (kernfs DEFAULT_POLLMASK)
 *   poll/read(evdev)              ready, one read returns the queued bytes
 *   read(chr)                     EAGAIN, not modelled (no test relies on it)
 */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "sensors_kernel.h"
#include "sensors_test_config.h"

#define RW SENSORS_DELAY_ATTR
#define RO SENSORS_DEVNUM_ATTR
#define MISSING SENSORS_MISC_DIR "/missing"
#define CHR SENSORS_MISC_DEV

int main(void) {
    char buf[1024];
    char ev_path[64];
    int fd, ret;
    struct pollfd pfd;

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
        char expected[32];
        ssize_t n = read(ret, buf, sizeof(buf) - 1);
        if (n > 0) buf[n] = '\0';
        snprintf(expected, sizeof(expected), "%d", SENSORS_TEST_ACCEL_EVENT_NUM);
        printf("read(ro) n=%d match=%s\n", (int)n, n > 0 && !strcmp(buf, expected) ? "yes" : "no");
        close(ret);
    }

    fd = open(RW, O_RDWR);
    printf("open(rw) ret=%s\n", fd < 0 ? "error" : "fd");
    if (fd >= 0) {
        ret = (int)write(fd, "10000\n", 6);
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

    snprintf(ev_path, sizeof(ev_path), SENSORS_INPUT_EVENT_PATH_FMT, SENSORS_TEST_ACCEL_EVENT_NUM);
    fd = open(ev_path, O_RDONLY);
    if (fd >= 0) {
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        ret = poll(&pfd, 1, 0);
        printf("poll(ev,ready) ret=%d revents=%s\n", ret,
               (pfd.revents & POLLIN) ? "POLLIN" : "none");

        ret = (int)read(fd, buf, sizeof(buf));
        printf("read(ev) n=%d\n", ret);

        pfd.revents = 0;
        ret = poll(&pfd, 1, 0);
        printf("poll(ev,empty) ret=%d\n", ret);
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
