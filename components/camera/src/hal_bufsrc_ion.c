// SPDX-License-Identifier: Apache-2.0
/*
 * The device DMA buffer source: ION multimedia-heap buffers with an M4U MVA, the way the stock
 * libcamdrv.so's IMemDrvImp gets them (SPEC.md §14). This is the only buffer source the HAL has;
 * an earlier malloc source with placeholder MVAs was removed once the emulated kernel could
 * model /dev/ion and /proc/m4u (hal_bufsrc.h explains why a placeholder source must never be
 * reachable from a ROM build).
 *
 * The sequence per buffer is the stock one (SPEC.md §14.1), minus the import dance the stock
 * needs because its IMEM_BUF_INFO keeps a share fd where this source keeps the handle:
 *
 *   ion_alloc_mm(fd, size, 0, ION_FLAG_CACHED|ION_FLAG_CACHED_NEEDS_SYNC, &handle)
 *     -> ion_share -> ion_mmap(NULL, size, READ|WRITE, MAP_SHARED, share_fd, 0)
 *     -> ION_CMD_MULTIMEDIA { ION_MM_CONFIG_BUFFER, handle, eModuleID = M4U_PORT_IMGI,
 *                             security = 0, coherent = 0 }
 *     -> ION_CMD_SYSTEM { ION_SYS_GET_PHYS, handle } -> mva
 *
 * eModuleID is M4U_PORT_IMGI exactly as the stock hardcodes it (libcamdrv.so+0x253d6). SPEC.md
 * §14.2 gives why that is valid for the IMGO writer: this platform has exactly one M4U domain
 * (m4u_hw.c:1974-1988), so an MVA allocated under any port resolves for every port. security=0 /
 * coherent=0 give prot = READ|WRITE — non-secure, non-coherent DMA with explicit cache
 * maintenance, the same combination components/venc runs on the phone.
 *
 * Cache maintenance is by handle (ION_SYS_CACHE_SYNC with ION_CACHE_FLUSH_BY_RANGE /
 * ION_CACHE_INVALID_BY_RANGE), never the _USE_VA forms: those run cache maintenance on the user
 * address and crashed this phone's kernel in the venc stream (components/venc/NOTES.md).
 *
 * On first alloc the source also does what IMemDrvImp::init does for the camera path: opens
 * /proc/m4u and configures the twenty camera ports for translation (SPEC.md §14.1 step 4, same
 * order, same 24-byte structs). Without that the ISP would treat MVAs as physical addresses
 * (SPEC.md §14.2). Unlike the stock singleton this source is per device-open, so a reopen
 * re-sends the port configs; the kernel writes are idempotent (m4u_hw.c:1147-1197).
 *
 * The ISP reference count of IMemDrvImp::init is deliberately not reproduced: the pipe takes its
 * own reference (SPEC.md §6).
 */
#include "hal_bufsrc.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <graphics_ion.h>
#include <media_m4u.h>

/* ION client entry points, from components/graphics/ion_mtk (module libion_mtk; the camera
 * component requires the graphics component, component.mk). They return 0 or -errno, not -1
 * with errno set; ion_err() below normalizes that to this interface's contract. */
extern int mt_ion_open(const char *name);
extern int ion_close(int fd);
extern int ion_alloc_mm(int fd, size_t len, size_t align, unsigned int flags,
                        ion_user_handle_t *handle);
extern int ion_share(int fd, ion_user_handle_t handle, int *share_fd);
extern int ion_free(int fd, ion_user_handle_t handle);
extern int ion_share_close(int fd, int share_fd);
extern void *ion_mmap(int fd, unsigned char *addr, size_t length, int prot, int flags,
                      int share_fd, off_t offset);
extern int ion_munmap(int fd, void *addr, size_t length);
extern int ion_custom_ioctl(int fd, unsigned int cmd, void *arg);

static int ion_err(int ret)
{
    if (ret < 0) {
        errno = -ret;
        return -1;
    }
    return 0;
}

/* One buffer: the CPU mapping, the MVA the ISP DMAs to, and the ION handles the kernel wants
 * cache maintenance by. */
struct ion_buf {
    void *va;
    uint32_t size;
    uint32_t mva;
    ion_user_handle_t handle;
    int share_fd;
};

#define CAM_HAL_ION_MAX_BUFS 8 /* preview ring (3) + still-capture source and destination */

struct ion_src {
    struct cam_hal_bufsrc base;
    int ion_fd;
    int m4u_fd;
    int opened;
    struct ion_buf bufs[CAM_HAL_ION_MAX_BUFS];
    int nbufs;
};

/* The twenty camera-path ports IMemDrvImp::init configures for translation, in the stock order
 * (SPEC.md §14.1 step 4; call sites libcamdrv.so+0x24e88..0x24fe0). LCSO (17) is the one camera
 * port not in the stock list. */
static const int cam_ports[] = {
    MEDIA_M4U_PORT_IMGO,  MEDIA_M4U_PORT_RRZO,  MEDIA_M4U_PORT_AAO,  MEDIA_M4U_PORT_ESFKO,
    MEDIA_M4U_PORT_IMGO_S, MEDIA_M4U_PORT_LSCI, MEDIA_M4U_PORT_LSCI_D, MEDIA_M4U_PORT_BPCI,
    MEDIA_M4U_PORT_BPCI_D, MEDIA_M4U_PORT_UFDI, MEDIA_M4U_PORT_IMGI, MEDIA_M4U_PORT_IMG2O,
    MEDIA_M4U_PORT_IMG3O, MEDIA_M4U_PORT_VIPI, MEDIA_M4U_PORT_VIP2I, MEDIA_M4U_PORT_VIP3I,
    MEDIA_M4U_PORT_LCEI,  MEDIA_M4U_PORT_RB,    MEDIA_M4U_PORT_RP,   MEDIA_M4U_PORT_WR,
};

static int ion_src_open(struct ion_src *s)
{
    int fd;

    if (s->opened)
        return 0;
    /* The same client name the stock opens with, so the ION debugfs listing looks the same
     * (SPEC.md §14.1 step 2). */
    fd = mt_ion_open("imem_drv.cpp");
    if (fd < 0) {
        errno = -fd;
        return -1;
    }
    s->ion_fd = fd;
    s->m4u_fd = open(MEDIA_M4U_DEVICE, O_RDONLY);
    if (s->m4u_fd < 0)
        goto fail_ion;
    /* Port translation is off until configured (SPEC.md §14.2): without these calls the ISP
     * would treat the MVAs as physical addresses. Same 24-byte structs, same order as the
     * stock. A failure here is fatal on purpose: running the ISP untranslated is worse than
     * not running it. */
    for (size_t i = 0; i < sizeof(cam_ports) / sizeof(cam_ports[0]); i++) {
        M4U_PORT_STRUCT cfg;

        memset(&cfg, 0, sizeof(cfg));
        cfg.ePortID = cam_ports[i];
        cfg.Virtuality = 1;
        cfg.Security = 0;
        cfg.domain = 3;   /* the stock's value; the kernel does not write this field
                            * (m4u_hw.c:1183-1186), SPEC.md §14.2 */
        cfg.Distance = 1;
        cfg.Direction = 0;
        if (ioctl(s->m4u_fd, MEDIA_M4U_T_CONFIG_PORT, &cfg) != 0)
            goto fail_m4u;
    }
    s->opened = 1;
    return 0;

fail_m4u:
    {
        int e = errno;
        close(s->m4u_fd);
        ion_close(s->ion_fd);
        s->m4u_fd = s->ion_fd = -1;
        errno = e;
    }
    return -1;
fail_ion:
    {
        int e = errno;
        ion_close(s->ion_fd);
        s->ion_fd = -1;
        errno = e;
    }
    return -1;
}

static void ion_buf_release(struct ion_src *s, struct ion_buf *b)
{
    if (b->va)
        ion_munmap(s->ion_fd, b->va, b->size);
    if (b->share_fd >= 0)
        ion_share_close(s->ion_fd, b->share_fd);
    if (b->handle)
        ion_free(s->ion_fd, b->handle);
    /* The kernel drops the MVA with the last handle of a configured buffer (SPEC.md §14.2). */
    memset(b, 0, sizeof(*b));
    b->share_fd = -1;
}

static int ion_buf_alloc(struct ion_src *s, uint32_t size, struct ion_buf *b)
{
    ion_mm_data_t mm;
    ion_sys_data_t sys;

    memset(b, 0, sizeof(*b));
    b->share_fd = -1;
    if (ion_err(ion_alloc_mm(s->ion_fd, size, 0,
                             ION_FLAG_CACHED | ION_FLAG_CACHED_NEEDS_SYNC, &b->handle)) != 0)
        return -1;
    if (ion_err(ion_share(s->ion_fd, b->handle, &b->share_fd)) != 0)
        goto fail_handle;
    b->va = ion_mmap(s->ion_fd, NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, b->share_fd, 0);
    if (!b->va)
        goto fail_share;
    b->size = size;
    /* Record the buffer's M4U port, then read back the MVA the kernel lazily allocates for it
     * (SPEC.md §14.1 mapPhyAddr, §14.2). */
    memset(&mm, 0, sizeof(mm));
    mm.mm_cmd = ION_MM_CONFIG_BUFFER;
    mm.config_buffer_param.handle = b->handle;
    mm.config_buffer_param.eModuleID = MEDIA_M4U_PORT_IMGI;
    mm.config_buffer_param.security = 0;
    mm.config_buffer_param.coherent = 0;
    if (ion_err(ion_custom_ioctl(s->ion_fd, ION_CMD_MULTIMEDIA, &mm)) != 0)
        goto fail_buf;
    memset(&sys, 0, sizeof(sys));
    sys.sys_cmd = ION_SYS_GET_PHYS;
    sys.get_phys_param.handle = b->handle;
    if (ion_err(ion_custom_ioctl(s->ion_fd, ION_CMD_SYSTEM, &sys)) != 0)
        goto fail_buf;
    b->mva = sys.get_phys_param.phy_addr;
    return 0;

fail_buf:
    ion_buf_release(s, b);
    return -1;
fail_share:
    ion_share_close(s->ion_fd, b->share_fd);
    b->share_fd = -1;
fail_handle:
    ion_free(s->ion_fd, b->handle);
    memset(b, 0, sizeof(*b));
    b->share_fd = -1;
    return -1;
}

static struct ion_buf *ion_buf_find(struct ion_src *s, const struct cam_pipe_buffer *buf)
{
    for (int i = 0; i < s->nbufs; i++)
        if (s->bufs[i].va == buf->vaddr)
            return &s->bufs[i];
    return NULL;
}

/* By handle: the kernel maps each page of the buffer itself (ion_drv.c:120-165, SPEC.md §14.2).
 * The _USE_VA sync types take the user-VA path instead — the variants that crashed this phone's
 * kernel (components/venc/NOTES.md); they are never used here. */
static int ion_buf_sync(struct ion_src *s, const struct cam_pipe_buffer *buf, uint32_t sync_type)
{
    struct ion_buf *b = ion_buf_find(s, buf);
    ion_sys_data_t sys;

    if (!b) {
        errno = ENOENT;
        return -1;
    }
    memset(&sys, 0, sizeof(sys));
    sys.sys_cmd = ION_SYS_CACHE_SYNC;
    sys.cache_sync_param.handle = b->handle;
    sys.cache_sync_param.va = b->va;
    sys.cache_sync_param.size = b->size;
    sys.cache_sync_param.sync_type = sync_type;
    return ion_err(ion_custom_ioctl(s->ion_fd, ION_CMD_SYSTEM, &sys));
}

static int ion_alloc(struct cam_hal_bufsrc *bs, uint32_t size, int count,
                     struct cam_pipe_buffer *out)
{
    struct ion_src *s = (struct ion_src *)bs;

    if (count <= 0 || count > CAM_HAL_ION_MAX_BUFS - s->nbufs) {
        errno = EINVAL;
        return -1;
    }
    if (ion_src_open(s) != 0)
        return -1;
    for (int i = 0; i < count; i++) {
        if (ion_buf_alloc(s, size, &s->bufs[s->nbufs]) != 0) {
            while (i > 0) {
                s->nbufs--;
                ion_buf_release(s, &s->bufs[s->nbufs]);
            }
            return -1;
        }
        out[i].vaddr = s->bufs[s->nbufs].va;
        out[i].mva = s->bufs[s->nbufs].mva;
        out[i].size = size;
        s->nbufs++;
    }
    return 0;
}

static void ion_release(struct cam_hal_bufsrc *bs, struct cam_pipe_buffer *bufs, int count)
{
    struct ion_src *s = (struct ion_src *)bs;

    for (int i = 0; i < count; i++) {
        struct ion_buf *b = ion_buf_find(s, &bufs[i]);

        if (b) {
            int idx = (int)(b - s->bufs);

            ion_buf_release(s, b);
            /* Compact the record array. */
            memmove(&s->bufs[idx], &s->bufs[idx + 1],
                    (size_t)(s->nbufs - idx - 1) * sizeof(s->bufs[0]));
            s->nbufs--;
        }
    }
}

static int ion_flush(struct cam_hal_bufsrc *bs, const struct cam_pipe_buffer *buf)
{
    return ion_buf_sync((struct ion_src *)bs, buf, ION_CACHE_FLUSH_BY_RANGE);
}

static int ion_invalidate(struct cam_hal_bufsrc *bs, const struct cam_pipe_buffer *buf)
{
    return ion_buf_sync((struct ion_src *)bs, buf, ION_CACHE_INVALID_BY_RANGE);
}

static void ion_destroy(struct cam_hal_bufsrc *bs)
{
    struct ion_src *s = (struct ion_src *)bs;

    for (int i = 0; i < s->nbufs; i++)
        ion_buf_release(s, &s->bufs[i]);
    if (s->m4u_fd >= 0)
        close(s->m4u_fd);
    if (s->ion_fd >= 0)
        ion_close(s->ion_fd);
    free(s);
}

struct cam_hal_bufsrc *cam_hal_bufsrc_ion(void)
{
    struct ion_src *s = calloc(1, sizeof(*s));

    if (!s)
        return NULL;
    s->ion_fd = -1;
    s->m4u_fd = -1;
    s->base.ctx = s;
    s->base.alloc = ion_alloc;
    s->base.release = ion_release;
    s->base.flush = ion_flush;
    s->base.invalidate = ion_invalidate;
    s->base.destroy = ion_destroy;
    return &s->base;
}
