// SPDX-License-Identifier: Apache-2.0
/*
 * Drives the open device DMA buffer source (src/hal_bufsrc_ion.c) against the emulated /dev/ion
 * and /proc/m4u (tests/emu.c). tests/run.sh compares the emulated-kernel trace with the one the
 * stock libcamdrv.so produces when stock_imem.c drives its IMemDrvImp through the same emulated
 * kernel: the port configs, the allocation arguments and the config/get-phys/cache-sync commands
 * must match (SPEC.md §14.3 lists the deliberate differences, which the comparison normalizes
 * away).
 *
 * The output is deterministic: the emulated kernel hands out MVAs from a fixed base and fake fds
 * from a fixed range, and no real address is printed.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "hal_bufsrc.h"

int main(void)
{
    struct cam_hal_bufsrc *s = cam_hal_bufsrc_ion();
    struct cam_pipe_buffer bufs[2];
    struct cam_pipe_buffer unknown;
    int rc = 0;

    if (!s) {
        printf("create failed: %s\n", strerror(errno));
        return 1;
    }
    memset(bufs, 0, sizeof(bufs));
    if (s->alloc(s, 0x1000, 2, bufs) != 0) {
        printf("alloc failed: %s\n", strerror(errno));
        return 1;
    }
    printf("alloc ok mva=0x%x,0x%x va=%d,%d\n", bufs[0].mva, bufs[1].mva,
           bufs[0].vaddr != NULL, bufs[1].vaddr != NULL);
    if (!bufs[0].vaddr || !bufs[1].vaddr || bufs[0].mva == 0 || bufs[1].mva == 0 ||
        bufs[0].mva == bufs[1].mva) {
        printf("bad buffers\n");
        rc = 1;
    }
    if (s->flush(s, &bufs[0]) != 0) {
        printf("flush failed: %s\n", strerror(errno));
        rc = 1;
    } else {
        printf("flush ok\n");
    }
    if (s->invalidate(s, &bufs[1]) != 0) {
        printf("invalidate failed: %s\n", strerror(errno));
        rc = 1;
    } else {
        printf("invalidate ok\n");
    }
    /* A buffer the source does not know is refused before any ioctl. */
    memset(&unknown, 0, sizeof(unknown));
    unknown.vaddr = (void *)(uintptr_t)0x12345000u;
    if (s->flush(s, &unknown) == 0) {
        printf("flush of unknown buffer accepted\n");
        rc = 1;
    } else {
        printf("unknown buffer refused: %s\n", strerror(errno));
    }
    s->release(s, bufs, 2);
    printf("released\n");
    /* The records are reusable after a release. */
    memset(bufs, 0, sizeof(bufs));
    if (s->alloc(s, 0x2000, 1, bufs) != 0) {
        printf("realloc failed: %s\n", strerror(errno));
        rc = 1;
    } else {
        printf("realloc ok mva=0x%x\n", bufs[0].mva);
        s->release(s, bufs, 1);
    }
    s->destroy(s);
    printf("done rc=%d\n", rc);
    return rc;
}
