// SPDX-License-Identifier: Apache-2.0
/* The malloc DMA buffer source: test and bring-up only. See hal_bufsrc.h for why this must not
 * run on the phone. */
#include "hal_bufsrc.h"

#include <stdlib.h>

struct malloc_src {
    struct cam_hal_bufsrc base;
    void *mem[8];
    int nmem;
};

static int malloc_alloc(struct cam_hal_bufsrc *s, uint32_t size, int count,
                        struct cam_pipe_buffer *out)
{
    struct malloc_src *m = (struct malloc_src *)s;

    if (count <= 0 || count > 8)
        return -1;
    for (int i = 0; i < count; i++) {
        m->mem[i] = malloc(size);
        if (!m->mem[i]) {
            while (i > 0)
                free(m->mem[--i]);
            return -1;
        }
        out[i].vaddr = m->mem[i];
        /* Placeholder MVAs in the range the pipe tests use; the emulated kernel only logs them.
         * On the phone these would be M4U addresses from the device buffer source. */
        out[i].mva = 0x20000000u + (uint32_t)i * 0x00100000u;
        out[i].size = size;
    }
    m->nmem = count;
    return 0;
}

static void malloc_release(struct cam_hal_bufsrc *s, struct cam_pipe_buffer *bufs, int count)
{
    struct malloc_src *m = (struct malloc_src *)s;

    (void)bufs;
    for (int i = 0; i < m->nmem && i < count; i++) {
        free(m->mem[i]);
        m->mem[i] = NULL;
    }
    m->nmem = 0;
}

struct cam_hal_bufsrc *cam_hal_bufsrc_malloc(void)
{
    struct malloc_src *m = calloc(1, sizeof(*m));

    if (!m)
        return NULL;
    m->base.ctx = m;
    m->base.alloc = malloc_alloc;
    m->base.release = malloc_release;
    return &m->base;
}
