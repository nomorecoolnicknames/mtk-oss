// SPDX-License-Identifier: Apache-2.0
/*
 * The fake gralloc module for the HAL tests, preloaded (LD_PRELOAD) so that the HAL's
 * hw_get_module("gralloc") resolves here instead of to the phone's libhardware. It implements only
 * what the HAL uses: lock_ycbcr and unlock, over the fake buffer handles of hal_fake.h that the
 * test driver's fake preview window hands out. Anything that is not "gralloc" is refused, which is
 * also a check that the HAL asks for nothing else.
 *
 * No dlsym anywhere: an interposer that resolves symbols lazily inside a call reached from dlopen
 * deadlocks (the jpeg component's tests learned this the hard way).
 */
#include <errno.h>
#include <string.h>

#include <hardware/gralloc.h>

#include "hal_fake.h"

static int fake_lock_ycbcr(struct gralloc_module_t const *module, buffer_handle_t buffer,
                           int usage, int l, int t, int w, int h, struct android_ycbcr *ycbcr)
{
    struct hal_fake_buf *fb = (struct hal_fake_buf *)buffer;
    uint32_t ysize;

    (void)module;
    (void)usage;
    (void)l;
    (void)t;
    (void)w;
    (void)h;
    if (!fb || fb->magic != HAL_FAKE_MAGIC || !ycbcr)
        return -EINVAL;
    memset(ycbcr, 0, sizeof(*ycbcr));
    ysize = fb->height * fb->ystride;
    ycbcr->y = fb->base;
    ycbcr->ystride = fb->ystride;
    ycbcr->cstride = fb->cstride;
    ycbcr->chroma_step = 1; /* YV12: planar, V before U */
    ycbcr->cr = fb->base + ysize;
    ycbcr->cb = fb->base + ysize + (size_t)(fb->height / 2) * fb->cstride;
    return 0;
}

static int fake_unlock(struct gralloc_module_t const *module, buffer_handle_t buffer)
{
    struct hal_fake_buf *fb = (struct hal_fake_buf *)buffer;

    (void)module;
    return fb && fb->magic == HAL_FAKE_MAGIC ? 0 : -EINVAL;
}

static struct gralloc_module_t g_fake_gralloc = {
    .common = {
        .tag = HARDWARE_MODULE_TAG,
        .module_api_version = 1,
        .hal_api_version = 0,
        .id = GRALLOC_HARDWARE_MODULE_ID,
        .name = "hal test fake gralloc",
        .author = "mtk-oss tests",
        .methods = NULL,
    },
    .lock_ycbcr = fake_lock_ycbcr,
    .unlock = fake_unlock,
};

int hw_get_module(const char *id, const struct hw_module_t **module)
{
    if (!id || !module)
        return -EINVAL;
    if (strcmp(id, GRALLOC_HARDWARE_MODULE_ID) == 0) {
        *module = &g_fake_gralloc.common;
        return 0;
    }
    return -ENOENT;
}
