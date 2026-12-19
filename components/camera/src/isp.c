// SPDX-License-Identifier: Apache-2.0
/*
 * The ISP device: what the kernel does on /dev/camera-isp and what a client must do around it.
 * SPEC.md §4 describes the pipe; platform/mt6735-k3.18/camera_isp.h holds the numbers.
 *
 * The ISP register block is written by userspace, so this file deliberately contains no register
 * values: it opens the device, holds a reference count, resets blocks, passes register pairs
 * through and moves DMA buffers. The pipe configuration itself belongs to a later component.
 */
#define _GNU_SOURCE
#include "sensor.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

int cam_isp_open(void)
{
    /* The stock driver layer opens read-write and falls back to read-only, because a read-only
     * descriptor is enough to hold a reference count (libcamdrv.so IspDrvImp::isp_fd_open and
     * IMemDrvImp::init). */
    int fd = open(CAMERA_ISP_DEV, O_RDWR | O_CLOEXEC);
    if (fd < 0)
        fd = open(CAMERA_ISP_DEV, O_RDONLY | O_CLOEXEC);
    return fd;
}

int cam_isp_close(int fd)
{
    if (fd < 0) {
        errno = EBADF;
        return -1;
    }
    return close(fd);
}

int cam_isp_ref_cnt(int fd, int ctrl, int id, int32_t *value)
{
    struct camera_isp_ref_cnt arg;

    if (value == NULL) {
        errno = EINVAL;
        return -1;
    }
    memset(&arg, 0, sizeof(arg));
    arg.ctrl = ctrl;
    arg.id = id;
    arg.value = (uint32_t)(uintptr_t)value;
    /* The kernel rejects a ctrl outside the enum with -EINVAL and answers GET by writing the count
     * back through the pointer (camera_isp_D1.c:10306-10330). */
    return ioctl(fd, CAMERA_ISP_IOCTL_REF_CNT, &arg);
}

int cam_isp_set_user_pid(int fd, uint32_t pid)
{
    /* Password-free: the driver only records the pid (camera_isp_D1.c:10288). */
    return ioctl(fd, CAMERA_ISP_IOCTL_SET_USER_PID, &pid);
}

int cam_isp_reset(int fd, int unit)
{
    static const unsigned long cmd[] = {
        CAMERA_ISP_IOCTL_RESET_P1, CAMERA_ISP_IOCTL_RESET_P2, CAMERA_ISP_IOCTL_RESET_CAMSV,
        CAMERA_ISP_IOCTL_RESET_CAMSV2, CAMERA_ISP_IOCTL_RESET_BUF,
    };

    if (unit < 0 || (size_t)unit >= sizeof(cmd) / sizeof(cmd[0])) {
        errno = EINVAL;
        return -1;
    }
    return ioctl(fd, cmd[unit], 0);
}

int cam_isp_wakelock(int fd, int enable)
{
    uint32_t arg = enable ? 1 : 0;

    return ioctl(fd, CAMERA_ISP_IOCTL_WAKELOCK, &arg);
}

int cam_isp_write_regs(int fd, const uint32_t *pairs, uint32_t count)
{
    struct camera_isp_reg_io arg;

    if (pairs == NULL || count == 0) {
        errno = EINVAL;
        return -1;
    }
    arg.data = (uint32_t)(uintptr_t)pairs;
    arg.count = count;
    /* The kernel copies the 8-byte descriptor, then the pair array from the address it holds
     * (camera_isp_D1.c:9920, ISP_WriteReg). */
    return ioctl(fd, CAMERA_ISP_IOCTL_WRITE_REG, &arg);
}

int cam_isp_read_regs(int fd, uint32_t *pairs, uint32_t count)
{
    struct camera_isp_reg_io arg;

    if (pairs == NULL || count == 0) {
        errno = EINVAL;
        return -1;
    }
    arg.data = (uint32_t)(uintptr_t)pairs;
    arg.count = count;
    return ioctl(fd, CAMERA_ISP_IOCTL_READ_REG, &arg);
}

int cam_isp_buffer_ctrl(int fd, struct camera_isp_buffer_ctrl *ctrl)
{
    if (ctrl == NULL) {
        errno = EINVAL;
        return -1;
    }
    /* The kernel copies the 20-byte control block and, for the enqueue direction, the
     * camera_isp_rt_buf_info array it points at; for dequeue it writes the filled buffer back
     * (camera_isp_D1.c:4729-4760, 5597-5640). */
    return ioctl(fd, CAMERA_ISP_IOCTL_BUFFER_CTRL, ctrl);
}

void *cam_isp_map_window(int fd, uint32_t offset, uint32_t length)
{
    /* The offset is the physical address of the window, not a page index: ISP_mmap shifts vm_pgoff
     * back into an address and compares it against its whitelist (camera_isp_D1.c:11278-11328). */
    return mmap(NULL, length, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)offset);
}

int cam_isp_register_irq_key(int fd, const char *name, int32_t *key)
{
    struct camera_isp_user_key arg;

    if (name == NULL || key == NULL) {
        errno = EINVAL;
        return -1;
    }
    arg.user_key = -1; /* the driver allocates one and writes it back (:7749-7793) */
    arg.user_name = (uint32_t)(uintptr_t)name;
    if (ioctl(fd, CAMERA_ISP_IOCTL_REGISTER_IRQ_KEY, &arg) != 0)
        return -1;
    *key = arg.user_key;
    if (arg.user_key < 1) {
        errno = EPERM;
        return -1;
    }
    return 0;
}

int cam_isp_wait_irq(int fd, struct camera_isp_wait_irq *irq)
{
    if (irq == NULL) {
        errno = EINVAL;
        return -1;
    }
    /* A timeout comes back as -1/EFAULT and an interruption by a signal as -1/ERESTARTSYS
     * (camera_isp_D1.c:8118-8133); the caller decides what either means. */
    return ioctl(fd, CAMERA_ISP_IOCTL_WAIT_IRQ, irq);
}

int cam_isp_dma_en(int fd, const uint8_t active[CAMERA_ISP_DMA_MAX])
{
    struct camera_isp_buffer_ctrl ctrl;

    if (active == NULL) {
        errno = EINVAL;
        return -1;
    }
    memset(&ctrl, 0, sizeof(ctrl));
    ctrl.ctrl = CAMERA_ISP_BUF_DMA_EN;
    ctrl.extend = (uint32_t)(uintptr_t)active;
    /* buf_id is not read on this path; the kernel copies the byte array from pExtend and stores one
     * activation flag per port (camera_isp_D1.c:6096-6135). */
    return ioctl(fd, CAMERA_ISP_IOCTL_BUFFER_CTRL, &ctrl);
}
