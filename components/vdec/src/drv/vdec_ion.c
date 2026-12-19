// SPDX-License-Identifier: Apache-2.0
/*
 * ION memory of the open H.264 path (vdec_ion.h).
 *
 * The calls are the ones the stock libvcodec_utility.so makes for the same
 * buffer, in the same order: what a caller sees on /dev/ion is identical to
 * eVideoMemAlloc on a VAL_MEM_TYPE_FOR_HW_CACHEABLE record with
 * VAL_MEM_CODEC_FOR_VDEC (SPEC.md 6.1).
 */
#include "vdec_ion.h"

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
 * fields of those two commands are here (SPEC.md 2.4, AUDIT.md section 3). */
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

#define ION_MM_CONFIG_BUFFER 0
#define ION_CMD_MULTIMEDIA 1
#define ION_SYS_GET_PHYS 1
#define ION_CMD_SYSTEM 0
#define ION_MODULE_ID_VDEC 7
/* ION_FLAG_CACHED | ION_FLAG_CACHED_NEEDS_SYNC: what the stock utility asks for,
 * and the only kind the decoder's M4U ports are configured for. */
#define ION_FLAGS_VDEC 3

int vdec_ion_open(void)
{
    return mt_ion_open("val_public");
}

int vdec_ion_alloc(int fd, vdec_ion_buf_t *buf, size_t len, size_t align)
{
    ion_mm_cmd_t mm;
    ion_sys_cmd_t phys;

    memset(buf, 0, sizeof(*buf));
    buf->fd = fd;
    if (fd < 0)
        return -1;
    if (ion_alloc_mm(fd, len, align, ION_FLAGS_VDEC, &buf->handle) != 0)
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
    mm.eModuleID = ION_MODULE_ID_VDEC;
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

void vdec_ion_free(int fd, vdec_ion_buf_t *buf)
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
