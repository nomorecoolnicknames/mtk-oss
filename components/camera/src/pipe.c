// SPDX-License-Identifier: Apache-2.0
/*
 * The pass-1 preview pipe. SPEC.md §6 has the sequence this file follows, §7 the interrupt and
 * dequeue protocol, §8 the register program; AUDIT.md checks the emulated kernel's answers.
 *
 * The sensor interface (SENINF) and the MIPI receiver are not programmed here: the ISP block's TG
 * window and enable bits are, SENINF's fields are not documented anywhere in this kernel, and a
 * capture answers for them the same way it does for the module registers.
 *
 * What the split with the kernel is, in one paragraph: the driver owns the DMA base addresses, the
 * frame counters, the software reset and the buffer ring, and it wakes a waiter when pass-1
 * finishes a frame. Everything else - the sensor mode, the TG window, the module registers, the
 * viewfinder enable - is userspace's, and the module registers are the phone's tuning data, so they
 * arrive from a program file rather than from this source.
 */
#define _GNU_SOURCE
#include "pipe.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "program.h"

/* Registers of the first TG, as offsets in the 0x15000000 window. The kernel names three of them
 * (camera_isp.h cites the lines); the other two are the ones the stock sensor-interface driver
 * writes for a mode, and the comment gives the function that writes them. */
#define TG1_CTL 0x4410u    /* SeninfDrvImp::setTg1Cfg / setTg1ViewFinderMode, libcam.halsensor.so */
#define TG1_CTL_EN (1u << 0)  /* both functions set it; the kernel reads it as "TG running" */
#define TG1_CTL_SEL (1u << 2) /* setTg1ViewFinderMode sets it as well */
#define TG1_VF CAMERA_ISP_REG_TG_VF_CON /* 0x4414 */
#define TG1_GRAB_W CAMERA_ISP_REG_TG_GRAB_W /* 0x4418 */
#define TG1_GRAB_H CAMERA_ISP_REG_TG_GRAB_H /* 0x441c */
/* A grab range register holds the first and the last column: low half first, bits 30:16 last
 * (SeninfDrvImp::setTg1GrabRange, which stores (end << 16) | start). */
#define GRAB_RANGE(start, count) ((uint32_t)(start) | ((uint32_t)((start) + (count)) << 16))

struct cam_pipe {
    int sensor_fd;
    int isp_fd;
    volatile uint8_t *regs; /* the 0x15000000 window; the ISP block sits 0x4000 into it */
    uint32_t width, height;
    uint32_t grab_x, grab_y;
    uint32_t bytes_per_line;
    struct cam_pipe_buffer buf[CAMERA_ISP_RING_DEPTH];
    int nbuf;
    int32_t irq_key;
    int started;
    struct cam_reg_program *program;
};

static int tg_write(struct cam_pipe *p, uint32_t offset, uint32_t value)
{
    if (offset + 4 > CAMERA_ISP_MMAP_REGS_SIZE) {
        errno = EINVAL;
        return -1;
    }
    *(volatile uint32_t *)(p->regs + offset) = value;
    return 0;
}

static uint32_t tg_read(struct cam_pipe *p, uint32_t offset)
{
    return *(volatile uint32_t *)(p->regs + offset);
}

/* One enqueue, with the geometry the DMA needs. The kernel stores the structure and programs the
 * base address from base_paddr (camera_isp_D1.c:4169-4214); it validates none of the rest, which is
 * why the fields the hardware uses have to be right here. */
static int pipe_enqueue(struct cam_pipe *p, const struct cam_pipe_buffer *b)
{
    struct camera_isp_rt_buf_info info;
    struct camera_isp_buffer_ctrl ctrl;

    memset(&info, 0, sizeof(info));
    info.mem_id = CAMERA_ISP_DMA_IMGO;
    info.size = b->size;
    info.base_vaddr = (uint64_t)(uintptr_t)b->vaddr;
    info.base_paddr = b->mva;
    info.image.w = p->width;
    info.image.h = p->height;
    info.image.xsize = p->bytes_per_line;
    info.image.stride = p->bytes_per_line;
    /* ISP_PURE_RAW: pass-1 output is the sensor's own frame, not a processed one. */
    info.process_raw = 1;

    memset(&ctrl, 0, sizeof(ctrl));
    ctrl.ctrl = CAMERA_ISP_BUF_ENQUE;
    ctrl.buf_id = CAMERA_ISP_DMA_IMGO;
    ctrl.data = (uint32_t)(uintptr_t)&info;
    return cam_isp_buffer_ctrl(p->isp_fd, &ctrl);
}

/* The dequeue answer lands in the extended pointer, and only the first buffer of the one-element
 * array is used (P1_DEQUE_CNT is 1). */
static int pipe_dequeue(struct cam_pipe *p, struct camera_isp_deque_buf *out)
{
    struct camera_isp_buffer_ctrl ctrl;

    memset(out, 0, sizeof(*out));
    memset(&ctrl, 0, sizeof(ctrl));
    ctrl.ctrl = CAMERA_ISP_BUF_DEQUE;
    ctrl.buf_id = CAMERA_ISP_DMA_IMGO;
    ctrl.extend = (uint32_t)(uintptr_t)out;
    return cam_isp_buffer_ctrl(p->isp_fd, &ctrl);
}

struct cam_pipe *cam_pipe_open(const struct cam_pipe_cfg *cfg)
{
    struct cam_pipe *p;
    struct camera_sensor_window window;
    struct camera_sensor_config sconfig;
    uint32_t chip = CAMERA_SENSOR_ID_NONE;
    int ret;

    if (cfg == NULL || cfg->buffers == NULL || cfg->buffer_count < 2 ||
        cfg->buffer_count > CAMERA_ISP_RING_DEPTH || cfg->width == 0 || cfg->height == 0) {
        errno = EINVAL;
        return NULL;
    }
    p = calloc(1, sizeof(*p));
    if (p == NULL) {
        errno = ENOMEM;
        return NULL;
    }
    p->sensor_fd = -1;
    p->isp_fd = -1;

    /* Sensor side: node, driver table, the socket to power, the clock, then the power-on and the id
     * probe of SPEC.md §3. */
    p->sensor_fd = cam_sensor_open_dev(cfg->socket);
    if (p->sensor_fd < 0)
        goto fail;
    if (cam_sensor_set_driver(p->sensor_fd, cfg->drv_index) != 0)
        goto fail;
    if (cam_sensor_set_current(p->sensor_fd, cfg->socket) != 0)
        goto fail;
    if (cam_sensor_set_mclk(p->sensor_fd, 1, CAMERA_SENSOR_MCLK_48M) != 0)
        goto fail;
    if (cam_sensor_power_on(p->sensor_fd) != 0)
        goto fail;
    if (cam_sensor_check_id(p->sensor_fd, cfg->socket, &chip) != 0)
        goto fail;
    if (chip == CAMERA_SENSOR_ID_NONE) {
        errno = ENODEV;
        goto fail;
    }
    /* Load the mode before the TG is programmed: the sensor's own mode table decides the frame
     * timing the TG is fed with. */
    memset(&window, 0, sizeof(window));
    window.window_width = (uint16_t)cfg->width;
    window.window_height = (uint16_t)cfg->height;
    window.target_width = (uint16_t)cfg->width;
    window.target_height = (uint16_t)cfg->height;
    memset(&sconfig, 0, sizeof(sconfig));
    ret = cam_sensor_set_scenario(p->sensor_fd, cfg->socket, (unsigned int)cfg->scenario, &window,
                                  &sconfig);
    if (ret != 0) {
        errno = EIO;
        goto fail;
    }

    /* ISP side: open, hold a reference so the block stays clocked, register an interrupt key. */
    p->isp_fd = cam_isp_open();
    if (p->isp_fd < 0)
        goto fail;
    {
        int32_t count = 0;

        /* libcamdrv counts the pass-1 pipe under ISP_REF_CNT_ID_P1_PIPE before any other command
         * (IspDrvImp::pipeCountInc, and the id mapping is in its switch). */
        if (cam_isp_ref_cnt(p->isp_fd, CAMERA_ISP_REF_INC, CAMERA_ISP_REF_ID_P1_PIPE, &count) != 0)
            goto fail;
    }
    if (cam_isp_register_irq_key(p->isp_fd, "mtkoss-camera", &p->irq_key) != 0)
        goto fail;
    if (cam_isp_set_user_pid(p->isp_fd, (uint32_t)getpid()) != 0)
        goto fail;

    p->regs = cam_isp_map_window(p->isp_fd, CAMERA_ISP_MMAP_REGS_OFFSET,
                                 CAMERA_ISP_MMAP_REGS_SIZE);
    if (p->regs == MAP_FAILED) {
        p->regs = NULL;
        goto fail;
    }
    p->width = cfg->width;
    p->height = cfg->height;
    p->grab_x = cfg->grab_x;
    p->grab_y = cfg->grab_y;
    p->bytes_per_line = cfg->bytes_per_line;
    p->nbuf = cfg->buffer_count;
    memcpy(p->buf, cfg->buffers, (size_t)p->nbuf * sizeof(p->buf[0]));
    if (cfg->tuning_path != NULL) {
        p->program = cam_reg_load(cfg->tuning_path);
        if (p->program == NULL)
            goto fail;
    }
    return p;

fail:
    cam_pipe_close(p);
    return NULL;
}

int cam_pipe_start(struct cam_pipe *p)
{
    uint8_t active[CAMERA_ISP_DMA_MAX];
    int ret;

    if (p == NULL) {
        errno = EINVAL;
        return -1;
    }
    if (p->started) {
        errno = EBUSY;
        return -1;
    }

    /* The module program goes in before the TG runs: the ISP latches its configuration while the
     * viewfinder is off (SPEC.md §8). */
    if (p->program != NULL &&
        cam_reg_apply(p->program, (volatile uint8_t *)p->regs, CAMERA_ISP_MMAP_REGS_SIZE) != 0)
        return -1;

    /* Grab window: where the sensor's frame is cut. The mode's offsets and size come from the
     * caller, which read them from the sensor's info block (SPEC.md §7). */
    if (tg_write(p, TG1_GRAB_W, GRAB_RANGE(p->grab_x, p->width)) != 0 ||
        tg_write(p, TG1_GRAB_H, GRAB_RANGE(p->grab_y, p->height)) != 0)
        return -1;

    /* Only the pass-1 raw output port is active. A port that is not activated refuses buffers
     * (camera_isp_D1.c:5292-5306). */
    memset(active, 0, sizeof(active));
    active[CAMERA_ISP_DMA_IMGO] = 1;
    if (cam_isp_dma_en(p->isp_fd, active) != 0)
        return -1;

    /* Buffers next, while the viewfinder is still off: that is the path where the driver programs
     * the DMA base address straight away (camera_isp_D1.c:4195-4214). */
    for (int i = 0; i < p->nbuf; i++) {
        ret = pipe_enqueue(p, &p->buf[i]);
        if (ret != 0)
            return -1;
    }

    /* Finally the viewfinder: bit 0 of TG_VF_CON is what the driver tests as "streaming"
     * (camera_isp_D1.c:4739-4744) and clears when the last client goes (:11157-11164). */
    if (tg_write(p, TG1_CTL, tg_read(p, TG1_CTL) | TG1_CTL_EN | TG1_CTL_SEL) != 0)
        return -1;
    if (tg_write(p, TG1_VF, tg_read(p, TG1_VF) | CAMERA_ISP_TG_VF_EN) != 0)
        return -1;
    p->started = 1;
    return 0;
}

/* The sensor descriptor the pipe opened. A caller that needs to send sensor feature requests
 * (exposure, gain) while the pipe streams must use this descriptor: a second open of
 * /dev/kd_camera_hw is the second-client hazard of SPEC.md §3.4, and the kernel's imgsensor state
 * is per-device, not per-fd. */
int cam_pipe_sensor_fd(const struct cam_pipe *p)
{
    return p ? p->sensor_fd : -1;
}

int cam_pipe_wait_frame(struct cam_pipe *p, struct cam_pipe_frame *frame, int timeout_ms)
{
    struct camera_isp_wait_irq irq;
    struct camera_isp_deque_buf deque;
    const struct cam_pipe_buffer *back;

    if (p == NULL || frame == NULL) {
        errno = EINVAL;
        return -1;
    }
    if (!p->started) {
        errno = EINVAL;
        return -1;
    }
    memset(&irq, 0, sizeof(irq));
    irq.clear = CAMERA_ISP_IRQ_CLEAR_NONE;
    irq.type = CAMERA_ISP_IRQ_TYPE_P1_ST;
    irq.status = CAMERA_ISP_IRQ_P1_PASS1_DONE;
    irq.user_number = CAMERA_ISP_IRQ_USER_MW; /* zero would select the v3 argument (:9961-9988) */
    irq.timeout = (uint32_t)(timeout_ms < 0 ? 0 : timeout_ms);
    if (cam_isp_wait_irq(p->isp_fd, &irq) != 0) {
        /* The driver answers a timeout with -EFAULT and a signal interruption with -ERESTARTSYS
         * (:8118-8133); neither means the pipe is broken, so both become EAGAIN. */
        int err = errno;

        if (err == EFAULT || err == EINTR) {
            errno = EAGAIN;
            return -1;
        }
        return -1;
    }

    if (pipe_dequeue(p, &deque) != 0)
        return -1;
    if (deque.count == 0) {
        errno = EAGAIN;
        return -1;
    }
    frame->vaddr = (void *)(uintptr_t)deque.data[0].base_vaddr;
    frame->mva = deque.data[0].base_paddr;
    frame->timestamp_s = deque.data[0].timestamp_s;
    frame->timestamp_us = deque.data[0].timestamp_us;
    frame->width = deque.data[0].image.w;
    frame->height = deque.data[0].image.h;
    frame->xsize = deque.data[0].image.xsize;
    frame->stride = deque.data[0].image.stride;

    /* Give the buffer back before returning: the ring has as many entries as the caller handed in,
     * and a ring that is not refilled stalls after one pass. */
    back = NULL;
    for (int i = 0; i < p->nbuf; i++)
        if (p->buf[i].mva == frame->mva)
            back = &p->buf[i];
    if (back == NULL) {
        errno = EPROTO;
        return -1;
    }
    return pipe_enqueue(p, back);
}

int cam_pipe_stop(struct cam_pipe *p)
{
    uint8_t active[CAMERA_ISP_DMA_MAX];

    if (p == NULL) {
        errno = EINVAL;
        return -1;
    }
    if (!p->started)
        return 0;
    /* Viewfinder first: the hardware must not be mid-frame when the block is reset. */
    if (tg_write(p, TG1_VF, tg_read(p, TG1_VF) & ~CAMERA_ISP_TG_VF_EN) != 0)
        return -1;
    if (tg_write(p, TG1_CTL, tg_read(p, TG1_CTL) & ~(TG1_CTL_EN | TG1_CTL_SEL)) != 0)
        return -1;
    memset(active, 0, sizeof(active));
    if (cam_isp_dma_en(p->isp_fd, active) != 0)
        return -1;
    if (cam_isp_reset(p->isp_fd, CAMERA_ISP_CMD_RESET_CAM_P1) != 0)
        return -1;
    p->started = 0;
    return 0;
}

void cam_pipe_close(struct cam_pipe *p)
{
    if (p == NULL)
        return;
    if (p->started)
        cam_pipe_stop(p);
    if (p->regs != NULL)
        munmap((void *)p->regs, CAMERA_ISP_MMAP_REGS_SIZE);
    if (p->isp_fd >= 0) {
        int32_t count = 0;

        cam_isp_ref_cnt(p->isp_fd, CAMERA_ISP_REF_DEC, CAMERA_ISP_REF_ID_P1_PIPE, &count);
        cam_isp_close(p->isp_fd);
    }
    if (p->sensor_fd >= 0) {
        cam_sensor_power_off(p->sensor_fd);
        close(p->sensor_fd);
    }
    cam_reg_free(p->program);
    free(p);
}
