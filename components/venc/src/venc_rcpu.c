// SPDX-License-Identifier: Apache-2.0
/*
 * The RCPU image loader (venc_rcpu.h).  The image exists only inside the
 * phone's own stock libvcodecdrv.so; it is read from there at run time and
 * never committed.  By default the library is found among the usual paths
 * and the image by its exported symbol (platform venc_defaults.h), so a phone
 * needs no configuration.  venc.conf may override every step:
 *   rcpu.file     the library
 *   rcpu.symbol   the symbol to read
 *   rcpu.offset / rcpu.size   a fixed location instead of a symbol
 *   rcpu.sha256   pin the bytes (refuse anything else)
 *   chip.name     the VAL_CHIP_NAME_T value (SPEC.md 2)
 */
#include "venc_rcpu.h"

#include <stdio.h>
#include <stdlib.h>

#include "mtkoss_blob.h"
#include "mtkoss_config.h"
#include "venc_defaults.h"

static struct mtkoss_config *load_cfg(const char *conf_path)
{
    return conf_path ? mtkoss_config_load_path(conf_path) : mtkoss_config_load("venc");
}

uint8_t *venc_rcpu_load(const char *conf_path, uint8_t **image, size_t *image_len)
{
    struct mtkoss_config *cfg = load_cfg(conf_path);
    const char *file, *sym, *sha;
    char path[256], why[256];
    long off, size;
    uint8_t *buf = NULL;

    *image = NULL;
    *image_len = 0;
    file = mtkoss_config_str(cfg, "rcpu.file", NULL);
    if (!file)
        file = mtkoss_blob_first(VENC_DEFAULT_RCPU_FILES, path, sizeof(path));
    if (!file) {
        fprintf(stderr, "venc: no libvcodecdrv.so found, encoder disabled\n");
        goto out;
    }
    off = mtkoss_config_int(cfg, "rcpu.offset", -1);
    size = mtkoss_config_int(cfg, "rcpu.size", 0);
    sym = mtkoss_config_str(cfg, "rcpu.symbol", VENC_DEFAULT_RCPU_SYMBOL);
    if ((off < 0 || size <= 0) && mtkoss_blob_symbol(file, sym, &off, &size) != 0) {
        fprintf(stderr, "venc: %s: no symbol %s, encoder disabled\n", file, sym);
        goto out;
    }
    sha = mtkoss_config_str(cfg, "rcpu.sha256", "");
    buf = mtkoss_blob_read(file, off, size, sha, why, sizeof(why));
    if (!buf) {
        fprintf(stderr, "venc: rcpu image: %s, encoder disabled\n", why);
        goto out;
    }
    *image = buf;
    *image_len = (size_t)size;
out:
    mtkoss_config_free(cfg);
    return buf;
}

int venc_conf_chip_name(const char *conf_path, uint32_t *name)
{
    struct mtkoss_config *cfg = load_cfg(conf_path);
    long v = mtkoss_config_int(cfg, "chip.name", VENC_DEFAULT_CHIP_NAME);

    mtkoss_config_free(cfg);
    if (v < 0)
        return -1;
    *name = (uint32_t)v;
    return 0;
}
