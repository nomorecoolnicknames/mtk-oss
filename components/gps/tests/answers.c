// SPDX-License-Identifier: Apache-2.0
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <cutils/properties.h>

#include "gps_defaults.h"
#include "gps_framework.h"
#include "gps_kernel.h"
#include "gps_mnld.h"

int main(void) {
    char b[16];
    char v[92];
    int len;
    int fd;
    ssize_t n;
    int (*gw)(const char*, size_t);

    printf("device=%s\n", GPS_DEVICE_NODE);
    printf("kernel_device=%s class=%s\n", GPS_KERNEL_DEVICE_NAME, GPS_KERNEL_CLASS_NAME);
    printf("kernel_buffer=%d\n", GPS_KERNEL_BUFFER_SIZE);
    printf("mnld_buffer=%d max=%d\n", GPS_MNLD_BUFFER_SIZE, GPS_MNLD_MAX_MESSAGE);
    printf("prop_chipid=%s\n", GPS_PROP_CHIPID);
    printf("prop_mnl=%s\n", GPS_PROP_MNL);
    printf("default_control=%s\n", GPS_DEFAULT_MNLD_CONTROL_SOCKET);
    printf("default_event=%s\n", GPS_DEFAULT_MNLD_EVENT_SOCKET);

    fd = open(GPS_DEVICE_NODE, O_RDONLY);
    printf("open ret=%d\n", fd >= 0 ? 0 : -1);
    if (fd < 0) return 1;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    errno = 0;
    n = read(fd, b, sizeof(b));
    printf("read_empty ret=%d eagain=%d\n", (int)n, n < 0 && errno == EAGAIN);

    gw = (int (*)(const char*, size_t))dlsym(RTLD_DEFAULT, "sim_gps_write");
    if (!gw) {
        printf("no sim_gps_write\n");
        return 1;
    }
    gw("abc", 3);
    errno = 0;
    n = read(fd, b, sizeof(b));
    printf("read_data ret=%d data=%.*s\n", (int)n, (int)(n > 0 ? n : 0), b);
    errno = 0;
    n = read(fd, b, sizeof(b));
    printf("read_drained ret=%d eagain=%d\n", (int)n, n < 0 && errno == EAGAIN);

    len = property_get(GPS_PROP_CHIPID, v, "");
    printf("prop_chipid_value=%s len=%d\n", v, len);
    len = property_get(GPS_PROP_MNL, v, "");
    printf("prop_mnl_value=%s len=%d\n", v, len);
    len = property_get("mtkoss.test.missing", v, "fallback");
    printf("prop_missing_value=%s len=%d\n", v, len);
    printf("DONE\n");
    return 0;
}
