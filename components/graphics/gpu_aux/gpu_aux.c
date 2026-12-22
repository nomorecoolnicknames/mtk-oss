// SPDX-License-Identifier: Apache-2.0
/*
 * libgpu_aux stub: reports no auxiliary format support so Mali stays on its
 * normal path. SPEC.md §9 has the answers and the reason.
 */
#include <stdlib.h>
#include <string.h>

#include "graphics_gpu_aux.h"

/* No logging: no answer depends on it. */

/* Context layout: 0x18 bytes, byte-for-byte with the stock module. */
struct gpu_aux_context {
    void* queue; /* [0x00] GuiExtAuxBufferQueue */
    int idx;     /* [0x04] -1 until an aux buffer has been acquired */
    void* src;   /* [0x08] */
    void* aux;   /* [0x0c] */
    int crop_w;  /* [0x10] */
    int crop_h;  /* [0x14] */
};

/* Always 0: no conversion is offered, see SPEC.md §9. */
int GpuAuxIsSupportFormat(void* buffer) {
    (void)buffer;
    return 0;
}

/* Returns a context in the stock's "nothing prepared yet" state. */
void* GpuAuxCreateContext(unsigned int format, unsigned int flags) {
    struct gpu_aux_context* c;

    (void)format;
    (void)flags;
    c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->queue = NULL;
    c->idx = -1;
    c->src = NULL;
    c->aux = NULL;
    return c;
}

/* Frees the context and returns 0. */
int GpuAuxDestoryContext(void* ctx) {
    if (ctx) free(ctx);
    return 0;
}

/* Returns 0 without preparing anything; callers ignore the value. */
int GpuAuxPrepareBuffer(void* ctx, void* buffer, int w, int h) {
    struct gpu_aux_context* c = ctx;

    (void)buffer;
    (void)w;
    (void)h;
    if (!c) return 0;
    return 0;
}

#if MTK_GPU_AUX_HAS_SET_BUFFER_CROP_SIZE
/* Stores the crop size (zero if invalid) and returns 0. */
int GpuAuxSetBufferCropSize(void* ctx, int w, int h) {
    struct gpu_aux_context* c = ctx;

    if (!c) return 0;
    if (w > 0 && h > 0) {
        c->crop_w = w;
        c->crop_h = h;
    } else {
        c->crop_w = 0;
        c->crop_h = 0;
    }
    /* The stock returns a log-call leftover here; 0 is returned instead. */
    return 0;
}
#endif

#if MTK_GPU_AUX_HAS_IS_UIPQ_FORMAT
/*
 * UIPQ formats: the stock reads the format word at buffer+0x2c and answers 1
 * for the values 1..4, 0 for anything else and for a NULL buffer. This stub
 * offers no conversion either way (SPEC.md §9), so the answer only has to
 * match the stock's classification.
 */
int GpuAuxIsUIPQFormat(void* buffer) {
    int fmt;

    if (!buffer) return 0;
    memcpy(&fmt, (const char*)buffer + 0x2c, sizeof(fmt));
    return (unsigned int)(fmt - 1) < 4u ? 1 : 0;
}
#endif

/* No conversion is performed; callers ignore the result. */
int GpuAuxDoConversionIfNeed(void* ctx) {
    (void)ctx;
    return 0;
}

/* Returns the context index, -1 before any prepare. */
int GpuAuxGetCurrentIdx(void* ctx) {
    struct gpu_aux_context* c = ctx;

    return c ? c->idx : 0;
}

/* Returns the auxiliary buffer, NULL in this stub. */
void* GpuAuxGetCurrentAuxBuffer(void* ctx) {
    struct gpu_aux_context* c = ctx;

    return c ? c->aux : NULL;
}

/* Returns the source buffer, NULL in this stub. */
void* GpuAuxGetCurrentSourceBuffer(void* ctx) {
    struct gpu_aux_context* c = ctx;

    return c ? c->src : NULL;
}
