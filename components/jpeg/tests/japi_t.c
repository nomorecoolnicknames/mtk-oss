// SPDX-License-Identifier: Apache-2.0
/*
 * Drives the stock-compatible JPEG encoder interface of one library through a scripted scenario,
 * so tests/run.sh can run the same program against the phone's libJpgEncPipe.so and against
 * libmtkoss_jpeg.so under the same emulated kernel and diff the results.
 *
 * Usage: japi_t <library> <scenario>
 * The library is dlopen'd by name; the five functions are resolved by their mangled names, exactly
 * as a closed caller would link them. Output goes to stdout, one line per call, and must be
 * identical between the two libraries for the differential test to pass.
 */
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../src/mtkoss_jpeg.h"

typedef int (*lock_fn)(int *);
typedef int (*unlock_fn)(int);
typedef int (*config_fn)(int, struct jpeg_enc_hal_in);
typedef int (*start_fn)(int);
typedef int (*wait_fn)(int, long, unsigned int *, int *);

static lock_fn p_lock;
static unlock_fn p_unlock;
static config_fn p_config;
static start_fn p_start;
static wait_fn p_wait;

static void die(const char *what)
{
    printf("driver: %s: %s\n", what, dlerror());
    exit(3);
}

static void load(const char *lib)
{
    void *h = dlopen(lib, RTLD_NOW);

    if (!h)
        die("dlopen");
    p_lock = (lock_fn)dlsym(h, "_Z18jpegEncLockEncoderPi");
    p_unlock = (unlock_fn)dlsym(h, "_Z20jpegEncUnlockEncoderi");
    p_config = (config_fn)dlsym(h, "_Z20jpegEncConfigEncoderi15JPEG_ENC_HAL_IN");
    p_start = (start_fn)dlsym(h, "_Z12jpegEncStarti");
    p_wait = (wait_fn)dlsym(h, "_Z14jpegEncWaitIRQilPjP20JPEG_ENC_RESULT_ENUM");
    if (!p_lock || !p_unlock || !p_config || !p_start || !p_wait)
        die("dlsym");
    printf("loaded ok\n");
}

/* The standard 640x480 NV12 job, with a destination address whose low nibble is non-zero so the
 * byte-offset mask path is exercised. */
static void job_nv12(struct jpeg_enc_hal_in *in)
{
    memset(in, 0, sizeof(*in));
    in->dst_addr = 0x61000003u;
    in->dst_size = 0x10000u;
    in->width = 640;
    in->height = 480;
    in->restart = 0;
    in->mem_stride = 640;
    in->src_luma = 0x62000000u;
    in->src_chroma = 0x62080000u;
    in->exif = 1;
    in->quality = JPEG_ENC_QUALITY_Q90;
    in->format = JPEG_ENC_FORMAT_NV12;
}

static int do_lock(int *fd)
{
    int ret = p_lock(fd);

    printf("lock ret=%d fd=%d\n", ret, *fd);
    return ret;
}

static int do_config(int fd, const struct jpeg_enc_hal_in *in)
{
    int ret = p_config(fd, *in);

    printf("config ret=%d\n", ret);
    return ret;
}

static int do_start(int fd)
{
    int ret = p_start(fd);

    printf("start ret=%d\n", ret);
    return ret;
}

static int do_wait(int fd, long timeout)
{
    unsigned int file_size = 0xdeadbeefu;
    int result = -99;
    int ret = p_wait(fd, timeout, &file_size, &result);

    printf("wait ret=%d fileSize=%u result=%d\n", ret, file_size, result);
    return ret;
}

static int do_unlock(int fd)
{
    int ret = p_unlock(fd);

    printf("unlock ret=%d\n", ret);
    return ret;
}

static int scenario_encode(const char *name)
{
    struct jpeg_enc_hal_in in;
    int fd = -2;

    job_nv12(&in);
    if (strcmp(name, "encode_yuyv") == 0) {
        in.width = 320;
        in.height = 240;
        in.mem_stride = 640; /* 320 pixels * 2 bytes */
        in.exif = 0;
        in.quality = JPEG_ENC_QUALITY_Q80;
        in.format = JPEG_ENC_FORMAT_YUYV;
        in.dst_addr = 0x61000000u;
    } else if (strcmp(name, "encode_nv21_restart") == 0) {
        in.restart = 10;
        in.quality = JPEG_ENC_QUALITY_Q95;
        in.format = JPEG_ENC_FORMAT_NV21;
    }
    if (do_lock(&fd))
        return 1;
    do_config(fd, &in);
    do_start(fd);
    do_wait(fd, 1000);
    do_unlock(fd);
    return 0;
}

static int scenario_busy(void)
{
    int fd1 = -2, fd2 = -2;

    if (do_lock(&fd1))
        return 1;
    /* The encoder is single-user (SPEC.md section 1): the second lock must fail. */
    do_lock(&fd2);
    do_unlock(fd1);
    /* After the unlock the encoder is free again. */
    if (do_lock(&fd2))
        return 1;
    do_unlock(fd2);
    return 0;
}

static int scenario_wrongfd(void)
{
    int fd = -2;
    struct jpeg_enc_hal_in in;

    job_nv12(&in);
    if (do_lock(&fd))
        return 1;
    /* fd+1 is not the descriptor the library recorded: config, start and wait must refuse
     * without touching the kernel (SPEC.md section 4). */
    do_config(fd + 1, &in);
    do_start(fd + 1);
    do_wait(fd + 1, 1000);
    do_unlock(fd);
    return 0;
}

static int scenario_badconfig(void)
{
    int fd = -2;
    struct jpeg_enc_hal_in in;

    job_nv12(&in);
    if (do_lock(&fd))
        return 1;
    in.width = 0x10000u; /* exceeds the driver's 16-bit image size */
    do_config(fd, &in);
    job_nv12(&in);
    in.dst_size = 100; /* below the 624-byte header reserve */
    do_config(fd, &in);
    job_nv12(&in);
    in.mem_stride = 638; /* not 16-byte aligned */
    do_config(fd, &in);
    job_nv12(&in);
    do_config(fd, &in);
    do_start(fd);
    do_wait(fd, 1000);
    do_unlock(fd);
    return 0;
}

static int scenario_closelock(void)
{
    int fd = -2, fd2 = -2;

    if (do_lock(&fd))
        return 1;
    /* Closing without DEINIT: the driver's flush deinitialises the encoder
     * (SPEC.md section 1), so the next lock must succeed. */
    printf("close(%d)\n", fd);
    close(fd);
    if (do_lock(&fd2))
        return 1;
    do_unlock(fd2);
    return 0;
}

int main(int argc, char **argv)
{
    const char *scenario;

    setbuf(stdout, NULL);
    if (argc != 3) {
        printf("usage: japi_t <library> <scenario>\n");
        return 2;
    }
    load(argv[1]);
    scenario = argv[2];

    if (strncmp(scenario, "encode", 6) == 0)
        return scenario_encode(scenario);
    if (strcmp(scenario, "busy") == 0)
        return scenario_busy();
    if (strcmp(scenario, "wrongfd") == 0)
        return scenario_wrongfd();
    if (strcmp(scenario, "badconfig") == 0)
        return scenario_badconfig();
    if (strcmp(scenario, "closelock") == 0)
        return scenario_closelock();
    printf("driver: unknown scenario %s\n", scenario);
    return 2;
}
