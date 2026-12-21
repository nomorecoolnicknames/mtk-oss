// SPDX-License-Identifier: Apache-2.0
/*
 * Differential driver for libhwm: runs one scripted scenario against the
 * library named in argv[1] (stock blob or open replacement) and prints every
 * return value and output buffer as hex.  tests/run_hwm.sh runs it twice,
 * against the stock libhwm.so and the replacement, under the same emulated
 * kernel (hwm_sandbox.c) and the same seeded NVRAM tree, and compares the
 * outputs byte for byte.
 *
 * Usage: t_hwm <libhwm.so>
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static void* g_lib;

static void* sym(const char* name) {
    void* p = dlsym(g_lib, name);
    if (!p) {
        fprintf(stderr, "missing symbol %s\n", name);
        exit(2);
    }
    return p;
}

static void dump_words(const char* what, const void* buf, int words) {
    const uint32_t* w = (const uint32_t*)buf;
    printf("%s", what);
    for (int i = 0; i < words; i++) printf(" %08x", w[i]);
    printf("\n");
}

static void dump_file(const char* path) {
    /* The sandbox redirects /data/... under $HWM_ROOT. */
    FILE* f = fopen(path, "rb");
    if (!f) {
        printf("file %s: cannot open\n", path);
        return;
    }
    unsigned char buf[64];
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    printf("file %s: %zu bytes", path, n);
    for (size_t i = 0; i < n; i++) printf(" %02x", buf[i]);
    printf("\n");
}

int main(int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <libhwm.so>\n", argv[0]);
        return 2;
    }
    g_lib = dlopen(argv[1], RTLD_NOW);
    if (!g_lib) {
        fprintf(stderr, "dlopen: %s\n", dlerror());
        return 2;
    }

    int (*gsensor_open)(int*) = sym("gsensor_open");
    int (*gsensor_close)(int) = sym("gsensor_close");
    int (*gsensor_read_nvram)(void*) = sym("gsensor_read_nvram");
    int (*gsensor_write_nvram)(void*) = sym("gsensor_write_nvram");
    int (*gsensor_set_cali)(int, void*) = sym("gsensor_set_cali");
    int (*gsensor_get_cali)(int, void*) = sym("gsensor_get_cali");
    int (*gyroscope_open)(int*) = sym("gyroscope_open");
    int (*gyroscope_close)(int) = sym("gyroscope_close");
    int (*gyroscope_read_nvram)(void*) = sym("gyroscope_read_nvram");
    int (*gyroscope_write_nvram)(void*) = sym("gyroscope_write_nvram");
    int (*gyroscope_set_cali)(int, void*) = sym("gyroscope_set_cali");
    int (*gyroscope_get_cali)(int, void*) = sym("gyroscope_get_cali");
    int (*alsps_open)(void) = sym("alsps_open");
    int (*alsps_close)(int) = sym("alsps_close");
    int (*alsps_read_nvram)(void*) = sym("alsps_read_nvram");
    int (*alsps_write_nvram)(void*) = sym("alsps_write_nvram");
    int (*alsps_set_cali)(int, void*) = sym("alsps_set_cali");
    int (*alsps_get_cali)(int, void*) = sym("alsps_get_cali");
    int (*alsps_set_threshold)(int, void*) = sym("alsps_set_threshold");

    float f3[3];
    int i4[4];
    int ret;
    int fd;

    /* --- gsensor: node present in this kernel ---------------------------- */
    fd = -1;
    ret = gsensor_open(&fd);
    printf("gsensor_open ret=%d fd=%d\n", ret, fd);
    int gfd = fd;
    ret = gsensor_open(&fd);
    printf("gsensor_open_again ret=%d fd=%d\n", ret, fd);

    memset(f3, 0xee, sizeof f3);
    ret = gsensor_read_nvram(f3);
    printf("gsensor_read_nvram ret=%d\n", ret);
    dump_words("  out", f3, 3);

    f3[0] = 1.5f; f3[1] = -2.25f; f3[2] = 0.001f;
    ret = gsensor_set_cali(gfd, f3);
    printf("gsensor_set_cali ret=%d\n", ret);
    ret = gsensor_set_cali(-1, f3);
    printf("gsensor_set_cali_badfd ret=%d\n", ret);

    memset(f3, 0xee, sizeof f3);
    ret = gsensor_get_cali(gfd, f3);
    printf("gsensor_get_cali ret=%d\n", ret);
    dump_words("  out", f3, 3);
    ret = gsensor_get_cali(-1, f3);
    printf("gsensor_get_cali_badfd ret=%d\n", ret);

    f3[0] = 9.80665f; f3[1] = 0.0f; f3[2] = -19.6133f;
    ret = gsensor_write_nvram(f3);
    printf("gsensor_write_nvram ret=%d\n", ret);
    dump_file("/data/nvram/APCFG/APRDCL/HWMON_ACC");

    ret = gsensor_close(gfd);
    printf("gsensor_close ret=%d\n", ret);
    ret = gsensor_close(0);
    printf("gsensor_close_zero ret=%d\n", ret);
    ret = gsensor_close(-5);
    printf("gsensor_close_neg ret=%d\n", ret);

    /* --- gyroscope: node absent in this kernel --------------------------- */
    fd = -1;
    ret = gyroscope_open(&fd);
    printf("gyroscope_open ret=%d fd=%d\n", ret, fd);

    memset(f3, 0xee, sizeof f3);
    ret = gyroscope_read_nvram(f3);
    printf("gyroscope_read_nvram ret=%d\n", ret);
    dump_words("  out", f3, 3);

    f3[0] = 1.5f; f3[1] = -2.25f; f3[2] = 300.7f;
    ret = gyroscope_set_cali(-1, f3);
    printf("gyroscope_set_cali_badfd ret=%d\n", ret);

    memset(f3, 0xee, sizeof f3);
    ret = gyroscope_get_cali(-1, f3);
    printf("gyroscope_get_cali_badfd ret=%d\n", ret);

    f3[0] = 1.5f; f3[1] = -2.25f; f3[2] = 300.7f;
    ret = gyroscope_write_nvram(f3);
    printf("gyroscope_write_nvram ret=%d\n", ret);
    dump_file("/data/nvram/APCFG/APRDCL/HWMON_GYRO");

    ret = gyroscope_close(-1);
    printf("gyroscope_close_neg ret=%d\n", ret);

    /* --- alsps: node absent in this kernel ------------------------------- */
    ret = alsps_open();
    printf("alsps_open ret=%d\n", ret);

    i4[0] = 0xdeadbeef; i4[1] = 0xdeadbeef; i4[2] = 0xdeadbeef; i4[3] = 0xdeadbeef;
    ret = alsps_read_nvram(i4);
    printf("alsps_read_nvram ret=%d\n", ret);
    dump_words("  out", i4, 4);

    i4[0] = 111; i4[1] = 222; i4[2] = 333; i4[3] = 444;
    ret = alsps_write_nvram(i4);
    printf("alsps_write_nvram ret=%d\n", ret);
    dump_file("/data/nvram/APCFG/APRDCL/HWMON_PS");

    i4[1] = 77;
    ret = alsps_set_cali(-1, i4);
    printf("alsps_set_cali_badfd ret=%d\n", ret);
    ret = alsps_get_cali(-1, i4);
    printf("alsps_get_cali_badfd ret=%d\n", ret);

    /* zero thresholds return 0 without touching the fd, even a bad one */
    i4[2] = 0; i4[3] = 0;
    ret = alsps_set_threshold(-1, i4);
    printf("alsps_set_threshold_zero ret=%d\n", ret);
    i4[2] = 5; i4[3] = 0;
    ret = alsps_set_threshold(-1, i4);
    printf("alsps_set_threshold_halfzero ret=%d\n", ret);
    i4[2] = 5; i4[3] = 6;
    ret = alsps_set_threshold(-1, i4);
    printf("alsps_set_threshold_badfd ret=%d\n", ret);

    ret = alsps_close(-1);
    printf("alsps_close_neg ret=%d\n", ret);

    /* --- cross-wired fd: a gsensor fd passed to the other sensors' ioctls.
     * The mir3da driver answers -EINVAL for commands it does not know. */
    fd = -1;
    ret = gsensor_open(&fd);
    printf("gsensor_open2 ret=%d fd=%d\n", ret, fd);
    if (fd >= 0) {
        f3[0] = 1.0f; f3[1] = 2.0f; f3[2] = 3.0f;
        ret = gyroscope_set_cali(fd, f3);
        printf("gyroscope_set_cali_on_gsensor ret=%d\n", ret);
        ret = gyroscope_get_cali(fd, f3);
        printf("gyroscope_get_cali_on_gsensor ret=%d\n", ret);
        i4[1] = 9;
        ret = alsps_set_cali(fd, i4);
        printf("alsps_set_cali_on_gsensor ret=%d\n", ret);
        ret = alsps_get_cali(fd, i4);
        printf("alsps_get_cali_on_gsensor ret=%d\n", ret);
        i4[2] = 5; i4[3] = 6;
        ret = alsps_set_threshold(fd, i4);
        printf("alsps_set_threshold_on_gsensor ret=%d\n", ret);
        gsensor_close(fd);
    }

    /* close(0) last: alsps_close closes any fd >= 0, stdin included */
    ret = alsps_close(0);
    printf("alsps_close_zero ret=%d\n", ret);

    return 0;
}
