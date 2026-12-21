// SPDX-License-Identifier: Apache-2.0
/*
 * ION memory of the open H.264 encoder path (venc_ion.h).
 *
 * The calls are the ones the stock libvcodec_utility.so makes for the same
 * buffer, in the same order: ion_alloc_mm, ion_share, ion_mmap,
 * ION_MM_CONFIG_BUFFER with the VENC module id, ION_SYS_GET_PHYS
 * (SPEC.md 4, AUDIT.md).  Only the module id and the cache policy differ
 * from components/vdec's vdec_ion.c.
 */
#include "venc_ion.h"

#include <string.h>
#include <sys/mman.h>

extern int mt_ion_open(const char *name);
extern int ion_alloc_mm(int fd, size_t len, size_t align, unsigned int flags, int *handle);
extern int ion_share(int fd, int handle, int *share_fd);
extern int ion_free(int fd, int handle);
extern int ion_share_close(int fd, int share_fd);
extern void *ion_mmap(int fd, unsigned char *addr, size_t length, int prot, int flags,
                      int share_fd, off_t offset);
extern int ion_munmap(int fd, void *addr, size_t length);
extern int ion_custom_ioctl(int fd, unsigned int cmd, void *arg);

/* The two ION command payloads (drivers/staging/android/ion/mtk/ion_drv.h):
 * `mm_cmd` with ION_MM_CONFIG_BUFFER tells ION which M4U port the buffer
 * belongs to, `sys_cmd` with ION_SYS_GET_PHYS reads back the MVA.  Only the
 * fields of those two commands are here (SPEC.md 4, AUDIT.md). */
typedef struct {
    int mm_cmd;
    int handle;
    int eModuleID;
    unsigned int security;
    unsigned int coherent;
} ion_mm_cmd_t;

typedef struct {
    int sys_cmd;
    int handle;
    unsigned int phy_addr;
    unsigned int len;
} ion_sys_cmd_t;

/* ION_SYS_CACHE_SYNC's payload as a 32-bit caller lays it out (ion_drv.h:49-57,
 * read field by field by compat_ion.c:417-433); the tail pads it to the size of
 * the kernel's union so a native copy never reads past it. */
typedef struct {
    int sys_cmd;
    int handle;
    uint32_t va;
    unsigned int size;
    unsigned int sync_type;
    uint32_t pad[11];
} ion_cache_cmd_t;

#define ION_SYS_CACHE_SYNC 0
#define ION_CACHE_INVALID_BY_RANGE 1   /* ion_drv.h:33-43 */
#define ION_CACHE_FLUSH_BY_RANGE 2
#define ION_MM_CONFIG_BUFFER 0
#define ION_CMD_MULTIMEDIA 1
#define ION_SYS_GET_PHYS 1
#define ION_CMD_SYSTEM 0
#define ION_MODULE_ID_VENC 39          /* VENC, SPEC.md 4 (log "[M4U] VENC_MODULEID(39)") */
/* ION_FLAG_CACHED | ION_FLAG_CACHED_NEEDS_SYNC: what the stock utility asks for. */
#define ION_FLAGS_VENC 3

int venc_ion_open(void)
{
    return mt_ion_open("val_public");
}

int venc_ion_alloc(int fd, venc_ion_buf_t *buf, size_t len, size_t align)
{
    ion_mm_cmd_t mm;
    ion_sys_cmd_t phys;

    memset(buf, 0, sizeof(*buf));
    buf->fd = fd;
    if (fd < 0)
        return -1;
    if (ion_alloc_mm(fd, len, align, ION_FLAGS_VENC, &buf->handle) != 0)
        return -1;
    if (ion_share(fd, buf->handle, &buf->share_fd) != 0) {
        ion_free(fd, buf->handle);
        buf->handle = 0;
        return -1;
    }
    buf->va = ion_mmap(fd, NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, buf->share_fd, 0);
    if (!buf->va) {
        ion_share_close(fd, buf->share_fd);
        ion_free(fd, buf->handle);
        memset(buf, 0, sizeof(*buf));
        return -1;
    }
    buf->len = len;
    memset(&mm, 0, sizeof(mm));
    mm.mm_cmd = ION_MM_CONFIG_BUFFER;
    mm.handle = buf->handle;
    mm.eModuleID = ION_MODULE_ID_VENC;
    if (ion_custom_ioctl(fd, ION_CMD_MULTIMEDIA, &mm) != 0)
        goto fail_mapped;
    memset(&phys, 0, sizeof(phys));
    phys.sys_cmd = ION_SYS_GET_PHYS;
    phys.handle = buf->handle;
    if (ion_custom_ioctl(fd, ION_CMD_SYSTEM, &phys) != 0)
        goto fail_mapped;
    buf->mva = phys.phy_addr;
    return 0;

fail_mapped:
    ion_munmap(fd, buf->va, buf->len);
    ion_share_close(fd, buf->share_fd);
    ion_free(fd, buf->handle);
    memset(buf, 0, sizeof(*buf));
    return -1;
}

void venc_ion_free(int fd, venc_ion_buf_t *buf)
{
    if (!buf->va)
        return;
    ion_munmap(fd, buf->va, buf->len);
    if (buf->share_fd)
        ion_share_close(fd, buf->share_fd);
    if (buf->handle)
        ion_free(fd, buf->handle);
    memset(buf, 0, sizeof(*buf));
}

/* By handle: the kernel maps each page of the buffer itself
 * (ion_drv.c:120-165).  The _USE_VA variant runs cache maintenance on the
 * user address and oopses on an unfaulted page. */
static int cache_sync(int fd, const venc_ion_buf_t *buf, size_t len, unsigned int type)
{
    ion_cache_cmd_t cmd;

    if (!buf || !buf->va || !buf->handle)
        return -1;
    if (len > buf->len)
        len = buf->len;
    memset(&cmd, 0, sizeof(cmd));
    cmd.sys_cmd = ION_SYS_CACHE_SYNC;
    cmd.handle = buf->handle;
    cmd.va = (uint32_t)(uintptr_t)buf->va;
    cmd.size = (unsigned int)len;
    cmd.sync_type = type;
    return ion_custom_ioctl(fd, ION_CMD_SYSTEM, &cmd);
}

int venc_ion_flush(int fd, const venc_ion_buf_t *buf, size_t len)
{
    return cache_sync(fd, buf, len, ION_CACHE_FLUSH_BY_RANGE);
}

int venc_ion_invalidate(int fd, const venc_ion_buf_t *buf, size_t len)
{
    return cache_sync(fd, buf, len, ION_CACHE_INVALID_BY_RANGE);
}
