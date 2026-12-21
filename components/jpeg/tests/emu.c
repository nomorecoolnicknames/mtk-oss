// SPDX-License-Identifier: Apache-2.0
/*
 * LD_PRELOAD model of the kernel's /proc/mtk_jpeg (drivers/misc/mediatek/jpeg/v2/jpeg_drv.c).
 *
 * Every call is logged so two runs can be compared byte for byte. The answers follow the kernel
 * source; AUDIT.md holds the line each one comes from. The model is deliberately small: it keeps
 * the per-descriptor status word, the global enc_status lock, the last CONFIG block (the driver
 * reads the destination address back out of its registers at WAIT time) and an interrupt status
 * the environment can set. It uses raw syscalls only - no dlsym - because an interposer that
 * resolves the real functions lazily deadlocks when its first intercepted call comes from inside
 * dlopen.
 *
 * Environment:
 *   JPEG_EMU_LOG        file to log to (default stderr)
 *   JPEG_EMU_FILESIZE  file size WAIT reports (default 4321)
 *   JPEG_EMU_CYCLE     cycle count WAIT reports (default 999)
 *   JPEG_EMU_INT       interrupt status bits at WAIT (default 0x1 = DONE; 0 = timeout, no bits)
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <jpeg.h>

#define MAX_FDS 16
#define ENOIOCTLCMD 515

struct fakefd {
    int used;
    int real_fd;
    uint32_t status; /* file->private_data word */
};

static struct fakefd g_fd[MAX_FDS];
static int g_enc_status;      /* the driver's global enc_status (jpeg_drv.c:163) */
static int g_logfd = 2;
static int g_log_open;

/* Register model: only what WAIT reads back (jpeg_drv_enc.c:434-436, :449). */
static uint32_t g_reg_dst_addr0;
static uint32_t g_reg_dma_addr0;

static uint32_t env_u32(const char *name, uint32_t def)
{
    const char *v = getenv(name);

    return v ? (uint32_t)strtoul(v, NULL, 0) : def;
}

static void logf(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    int n;

    if (!g_log_open) {
        const char *p = getenv("JPEG_EMU_LOG");

        g_log_open = 1;
        if (p) {
            int fd = (int)syscall(SYS_openat, AT_FDCWD, p, O_WRONLY | O_CREAT | O_TRUNC, 0666);

            if (fd >= 0)
                g_logfd = fd;
        }
    }
    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) {
        ssize_t r = syscall(SYS_write, g_logfd, buf, (size_t)n);

        (void)r;
    }
}

static void log_hex(const char *tag, const uint8_t *p, size_t n)
{
    char buf[8 + 128 * 2 + 2];
    size_t o = (size_t)snprintf(buf, sizeof(buf), "%s", tag);
    size_t i;

    for (i = 0; i < n && o + 2 < sizeof(buf); i++)
        o += (size_t)snprintf(buf + o, sizeof(buf) - o, "%02x", p[i]);
    logf("%s\n", buf);
}

static int is_jpeg_node(const char *path)
{
    return path && strcmp(path, JPEG_NODE) == 0;
}

static struct fakefd *find_fd(int fd)
{
    int i;

    for (i = 0; i < MAX_FDS; i++)
        if (g_fd[i].used && g_fd[i].real_fd == fd)
            return &g_fd[i];
    return NULL;
}

static int emu_open(const char *path, int flags, mode_t mode)
{
    int fd, i;

    if (!is_jpeg_node(path))
        return (int)syscall(SYS_openat, AT_FDCWD, path, flags, mode);

    /* jpeg_open (jpeg_drv.c:1176-1197): a fresh status word of 0 per descriptor; the open flags
     * are never looked at. */
    fd = (int)syscall(SYS_openat, AT_FDCWD, "/dev/null", O_RDWR, 0);
    if (fd < 0)
        return fd;
    for (i = 0; i < MAX_FDS; i++) {
        if (!g_fd[i].used) {
            g_fd[i].used = 1;
            g_fd[i].real_fd = fd;
            g_fd[i].status = JPEG_STATUS_NONE;
            logf("open %s flags=0x%x -> fd=%d status=0\n", path, flags, fd);
            return fd;
        }
    }
    syscall(SYS_close, fd);
    return -EMFILE;
}

int open(const char *path, int flags, ...)
{
    mode_t mode = 0;

    if (flags & O_CREAT) {
        va_list ap;

        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    return emu_open(path, flags, mode);
}

int openat(int dirfd, const char *path, int flags, ...)
{
    mode_t mode = 0;

    if (flags & O_CREAT) {
        va_list ap;

        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    if (!is_jpeg_node(path))
        return (int)syscall(SYS_openat, dirfd, path, flags, mode);
    return emu_open(path, flags, mode);
}

int close(int fd)
{
    struct fakefd *f = find_fd(fd);

    if (!f)
        return (int)syscall(SYS_close, fd);

    /* jpeg_flush (jpeg_drv.c:1208-1232): a descriptor that still holds JPEG_ENC_PROCESS
     * deinitialises the encoder on close. */
    if (f->status == JPEG_STATUS_ENC_PROCESS && g_enc_status) {
        g_enc_status = 0;
        logf("close fd=%d: flush deinitialises the encoder (jpeg_drv.c:1220-1223)\n", fd);
    } else {
        logf("close fd=%d\n", fd);
    }
    f->used = 0;
    f->status = JPEG_STATUS_NONE;
    return (int)syscall(SYS_close, fd);
}

/* The CONFIG validations, in the order jpeg_enc_ioctl runs them (jpeg_drv.c:750-851). Returns 0
 * when the kernel would return 0, -EFAULT otherwise. */
static int config_checks(const struct jpeg_enc_drv_in *c)
{
    /* 1. jpeg_drv_enc_set_src_image (jpeg_drv_enc.c:60-69): image size, format, block count. */
    if ((c->encWidth & 0xffff0000u) || (c->encHeight & 0xffff0000u))
        return -EFAULT; /* set_img_size :250-253 */
    if (c->encFormat & ~3u)
        return -EFAULT; /* set_encFormat :207-210 */
    if (c->totalEncDU < 4)
        return -EFAULT; /* set_blk_num :264-266 */

    /* 2. jpeg_drv_enc_set_src_buf (:72-97): format-dependent 32-byte check, then the 16-byte
     * checks of the individual setters. The luma/chroma addresses only warn. */
    if (c->encFormat == JPEG_ENC_FORMAT_YUYV || c->encFormat == JPEG_ENC_FORMAT_YVYU) {
        if ((c->memStride & 0x1f) || (c->imgStride & 0x1f))
            return -EFAULT; /* :79-86 */
    }
    if (c->imgStride & 0xf)
        return -EFAULT; /* set_image_stride :311-314 */
    if (c->memStride & 0xf)
        return -EFAULT; /* set_memory_stride :297-300 */

    /* 3. jpeg_drv_enc_set_dst_buff (:351-375): the stall size must leave room for the header. */
    if (c->dstBufferSize < 624)
        return -EFAULT; /* :354-357 */

    /* 4. jpeg_drv_enc_ctrl_cfg (:100-108) cannot fail: set_quality's rejection of 8 and 0xC is
     * ignored by its caller (:103, :231-244). */
    return 0;
}

int ioctl(int fd, int cmd, ...)
{
    va_list ap;
    void *arg;
    struct fakefd *f;

    va_start(ap, cmd);
    arg = va_arg(ap, void *);
    va_end(ap);

    f = find_fd(fd);
    if (!f)
        return (int)syscall(SYS_ioctl, fd, cmd, arg);

    /* A 32-bit caller reaches compat_jpeg_ioctl first (jpeg_drv.c:1062-1145); commands it has no
     * case for get -ENOIOCTLCMD (:1144) without touching the driver. */
    switch ((uint32_t)cmd) {
    case JPEG_ENC_IOCTL_INIT:
    case JPEG_ENC_IOCTL_CONFIG:
    case JPEG_ENC_IOCTL_WAIT:
    case JPEG_ENC_IOCTL_DEINIT:
    case JPEG_ENC_IOCTL_START:
        break;
    default:
        logf("ioctl fd=%d cmd=0x%x -> -ENOIOCTLCMD (compat_jpeg_ioctl has no case)\n", fd, cmd);
        return -ENOIOCTLCMD;
    }

    logf("ioctl fd=%d cmd=0x%x", fd, cmd);
    switch ((uint32_t)cmd) {
    case JPEG_ENC_IOCTL_INIT:
        /* jpeg_drv.c:730-737 + jpeg_drv_enc_init :381-400: single user, -EBUSY while held. */
        if (g_enc_status) {
            logf(" INIT -> -EBUSY (encoder busy)\n");
            return -EBUSY;
        }
        g_enc_status = 1;
        f->status = JPEG_STATUS_ENC_PROCESS;
        logf(" INIT -> 0 status=%u\n", f->status);
        return 0;

    case JPEG_ENC_IOCTL_CONFIG: {
        const struct jpeg_enc_drv_in *c = arg;
        int rc;

        logf(" CONFIG\n");
        log_hex("  arg64 ", (const uint8_t *)arg, sizeof(*c));
        /* jpeg_drv.c:752-761: the per-descriptor word and the global lock gate everything. */
        if (f->status != JPEG_STATUS_ENC_PROCESS) {
            logf("  -> -EFAULT (descriptor not initialised)\n");
            return -EFAULT;
        }
        if (!g_enc_status) {
            f->status = JPEG_STATUS_NONE;
            logf("  -> -EFAULT (enc_status dropped, status cleared)\n");
            return -EFAULT;
        }
        rc = config_checks(c);
        if (rc != 0) {
            logf("  -> %d (validation)\n", rc);
            return rc;
        }
        /* The driver keeps the destination in its registers; WAIT reads it back. */
        g_reg_dst_addr0 = c->dstBufferAddr;
        g_reg_dma_addr0 = c->dstBufferAddr;
        logf("  -> 0\n");
        return 0;
    }

    case JPEG_ENC_IOCTL_START:
        if (f->status != JPEG_STATUS_ENC_PROCESS || !g_enc_status) {
            logf(" START -> -EFAULT\n");
            return -EFAULT;
        }
        logf(" START -> 0\n");
        return 0;

    case JPEG_ENC_IOCTL_WAIT: {
        const struct jpeg_enc_wait32 *w = arg;
        uint32_t *p_file = (uint32_t *)(uintptr_t)w->fileSize;
        uint32_t *p_res = (uint32_t *)(uintptr_t)w->result;
        uint32_t *p_cycle = (uint32_t *)(uintptr_t)w->cycleCount;
        uint32_t int_status, file_size, result;

        logf(" WAIT\n");
        /* The block's three pointer words are process-specific stack addresses, not behaviour;
         * log the timeout and mark the pointers instead of comparing raw bytes. */
        logf("  arg16 timeout=%d ptrs=%c%c%c\n", w->timeout_ms,
             w->fileSize ? 'P' : '0', w->result ? 'P' : '0', w->cycleCount ? 'P' : '0');
        if (f->status != JPEG_STATUS_ENC_PROCESS || !g_enc_status) {
            logf("  -> -EFAULT\n");
            return -EFAULT;
        }
        /* jpeg_drv.c:906-926: wait for the interrupt, then read the result registers. The model
         * sets the DMA address to dst + the scripted file size when the DONE bit is present. */
        int_status = env_u32("JPEG_EMU_INT", 0x1u);
        if (int_status & 0x1u)
            g_reg_dma_addr0 = g_reg_dst_addr0 + env_u32("JPEG_EMU_FILESIZE", 4321u);
        file_size = g_reg_dma_addr0 - g_reg_dst_addr0; /* jpeg_drv_enc.c:434-436 */
        if (int_status & 0x1u)
            result = JPEG_ENC_RESULT_DONE;
        else if (int_status & 0x2u)
            result = JPEG_ENC_RESULT_STALL;
        else if (int_status & 0x10u)
            result = JPEG_ENC_RESULT_VCODEC_IRQ;
        else
            result = JPEG_ENC_RESULT_OTHER; /* jpeg_drv_enc.c:439-455 */
        logf("  timeout=%d int=0x%x -> fileSize=%u result=%u cycle=%u\n", w->timeout_ms,
             int_status, file_size, result, env_u32("JPEG_EMU_CYCLE", 999u));
        *p_file = file_size;
        *p_res = result;
        *p_cycle = env_u32("JPEG_EMU_CYCLE", 999u);
        logf("  -> 0\n");
        return 0;
    }

    case JPEG_ENC_IOCTL_DEINIT:
        if (f->status != JPEG_STATUS_ENC_PROCESS || !g_enc_status) {
            logf(" DEINIT -> -EFAULT\n");
            return -EFAULT;
        }
        g_enc_status = 0;
        f->status = JPEG_STATUS_NONE;
        logf(" DEINIT -> 0\n");
        return 0;

    default:
        return -ENOIOCTLCMD;
    }
}
