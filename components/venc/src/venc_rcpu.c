// SPDX-License-Identifier: Apache-2.0
/*
 * The RCPU image loader (venc_rcpu.h).  The read_region pattern is the one
 * components/gnss/src/mnld/mnld_chip.c uses for its engine image: pread the
 * region, check the SHA-256, refuse on any mismatch.
 */
#include "venc_rcpu.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "mtkoss_config.h"
#include "sha256.h"

/* Reads `want` bytes at `off` from `path` and checks them against `sha`
 * (hex, 64 characters).  Returns a malloc'd buffer or NULL; *got receives
 * the number of bytes read. */
static uint8_t *read_region(const char *what, const char *path, long off,
                            size_t want, const char *sha, size_t *got)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    uint8_t *buf;
    ssize_t n;

    if (fd < 0) {
        fprintf(stderr, "venc: %s: %s: %s\n", what, path, strerror(errno));
        return NULL;
    }
    buf = malloc(want);
    n = buf ? pread(fd, buf, want, (off_t)off) : -1;
    close(fd);
    if (n <= 0) {
        fprintf(stderr, "venc: %s: short read from %s\n", what, path);
        free(buf);
        return NULL;
    }
    if ((size_t)n != want) {
        fprintf(stderr, "venc: %s: short read from %s (%zd of %zu bytes)\n",
                what, path, n, want);
        free(buf);
        return NULL;
    }
    if (sha && sha[0]) {
        uint8_t md[32];
        char hex[65];
        int i;

        sha256(buf, (size_t)n, md);
        for (i = 0; i < 32; i++)
            snprintf(hex + 2 * i, 3, "%02x", md[i]);
        if (strcasecmp(hex, sha) != 0) {
            fprintf(stderr, "venc: %s: hash %.16s... does not match %s, refused\n",
                    what, hex, path);
            free(buf);
            return NULL;
        }
    }
    *got = (size_t)n;
    return buf;
}

uint8_t *venc_rcpu_load(const char *conf_path, uint8_t **image, size_t *image_len)
{
    struct mtkoss_config *cfg;
    const char *file, *sha;
    long off, size;
    uint8_t *buf;
    size_t got = 0;

    *image = NULL;
    *image_len = 0;
    cfg = conf_path ? mtkoss_config_load_path(conf_path) : mtkoss_config_load("venc");
    file = mtkoss_config_str(cfg, "rcpu.file", NULL);
    off = mtkoss_config_int(cfg, "rcpu.offset", -1);
    size = mtkoss_config_int(cfg, "rcpu.size", 0);
    sha = mtkoss_config_str(cfg, "rcpu.sha256", NULL);
    if (!file || off < 0 || size <= 0 || !sha || !sha[0]) {
        fprintf(stderr, "venc: rcpu.* configuration incomplete, encoder disabled\n");
        mtkoss_config_free(cfg);
        return NULL;
    }
    buf = read_region("rcpu image", file, off, (size_t)size, sha, &got);
    mtkoss_config_free(cfg);
    if (!buf)
        return NULL;
    *image = buf;
    *image_len = got;
    return buf;
}

/* Reads the chip.name key (the VAL_CHIP_NAME_T value the stock driver
 * derives from /proc/chip/hw_code; SPEC.md 8.6).  Returns 0 and sets *name
 * on success, -1 when the configuration is missing or the key absent. */
int venc_conf_chip_name(const char *conf_path, uint32_t *name)
{
    struct mtkoss_config *cfg;
    long v;

    cfg = conf_path ? mtkoss_config_load_path(conf_path) : mtkoss_config_load("venc");
    v = mtkoss_config_int(cfg, "chip.name", -1);
    mtkoss_config_free(cfg);
    if (v < 0)
        return -1;
    *name = (uint32_t)v;
    return 0;
}
