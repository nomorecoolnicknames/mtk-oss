// SPDX-License-Identifier: Apache-2.0
/*
 * The HAL layer of the stock libvcodec_utility.so: the register windows, the
 * command engine that programs them, and the HAL handle.
 *
 * This is the part of the stock library that the H.264 decode path really
 * needs.  libvcodecdrv.so builds VCODEC_DRV_CMD_T queues (hal_api.h:121-127)
 * and hands each of them to eHalCmdProc; the engine translates the queue's
 * register group into a mapped window and writes or reads the word.  SPEC.md
 * section 3 gives the stock instruction address behind every rule below.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <unistd.h>

#include "vcodec_abi.h"
#include "vcodec_hal.h"

/*
 * The 14 windows eHalInit maps and where each register group lives inside
 * them: group g is mapped at vc_windows[g].pa with length vc_windows[g].len,
 * in the stock order.  Two groups share a physical page (2 and 3, both from
 * 0x16021000), and groups 11 and 12 repeat 0x16027000; eHalInit maps each of
 * them separately, exactly as the stock code does.
 */
const struct vc_window vc_windows[17] = {
    {0x16000000, 0x100},  /* 0  VDEC_SYS */
    {0x16020000, 0x200},  /* 1  VDEC_MISC */
    {0x16021000, 0x400},  /* 2  VDEC_VLD */
    {0x16021000, 0x1000}, /* 3  VDEC_VLD_TOP */
    {0x16022000, 0x1000}, /* 4  VDEC_MC */
    {0x16023000, 0x1000}, /* 5  VDEC_AVC_VLD */
    {0x16024000, 0x300},  /* 6  VDEC_AVC_MV */
    {0x16028000, 0x1000}, /* 7  VDEC_PP */
    {0x16024000, 0x1000}, /* 8  VDEC_HEVC_VLD */
    {0x16025000, 0x1000}, /* 9  VDEC_HEVC_MV */
    {0x16026000, 0x1000}, /* 10 VDEC_VP8_VLD */
    {0x16027000, 0x1000}, /* 11 VDEC_VP6_VLD */
    {0x16027000, 0x1000}, /* 12 VDEC_VP8_VLD2 */
    {0x17002000, 0x1000}, /* 13 VENC_HW_BASE */
    {0, 0},               /* 14 VENC_MP4_HW_BASE, not mapped by the stock code */
    {0, 0},
    {0, 0},
};

static void barrier(void)
{
    __sync_synchronize();
}

/*
 * The stock translation table (SPEC.md 3.3): a compare chain, not a formula.
 * Anything unrecognised -- including 0x16000000 -- falls into group 0.
 */
static int group_of(unsigned long addr)
{
    switch (addr) {
    case 0x16024000:
        return 6;
    case 0x16021800:
        return 3;
    case 0x16020000:
        return 1;
    case 0x16021000:
        return 2;
    case 0x16022000:
        return 4;
    case 0x16023000:
        return 5;
    case 0x16027000:
        return 11;
    case 0x16025000:
        return 9;
    case 0x16026800:
        return 10;
    case 0x16028000:
        return 7;
    case 0x17002000:
        return 13;
    case 0x16027800:
        return 12;
    default:
        return 0;
    }
}

/*
 * A queue entry addresses a group and an offset inside it.  Two addresses sit
 * 0x800 bytes into their window and the stock code adds that offset for the
 * command engine, while eHalGetMMAP adds it to the base instead.
 */
static uint32_t *reg_of(vc_hal_t *hal, unsigned long group_addr, unsigned long off)
{
    int group = group_of(group_addr);
    unsigned long base;

    if (group_addr == 0x16021800 || group_addr == 0x16026800)
        off += 0x800;
    base = hal->mmap[group];
    if (!base)
        return NULL;
    return (uint32_t *)(uintptr_t)(base + off);
}

VAL_ULONG_T eHalGetMMAP(VAL_HANDLE_T *a_hHalHandle, VAL_UINT32_T reg_addr)
{
    vc_hal_t *hal;

    if (!a_hHalHandle)
        return 0;
    hal = (vc_hal_t *)(uintptr_t)*a_hHalHandle;
    if (!hal)
        return 0;
    return (VAL_ULONG_T)reg_of(hal, reg_addr, 0) + ((reg_addr == 0x16021800 ||
                                                    reg_addr == 0x16026800 ||
                                                    reg_addr == 0x16027800)
                                                           ? 0x800
                                                           : 0);
}

/*
 * Wait until the block reports that it finished: bits 0 and 4 of the VDEC_MISC
 * status word.  The stock code waits 20 ms here and forever after an ISR; we
 * keep the 20 ms budget in both places, because an unbounded spin inside a
 * decoder is a hang no video frame is worth (SPEC.md section 3.6).
 */
static void wait_vdec_idle(vc_hal_t *hal)
{
    volatile uint32_t *status;
    struct timeval t0, t1;
    uint32_t *reset;

    if (!hal->mmap[0] || !hal->mmap[1])
        return;
    if (!(*(uint32_t *)(uintptr_t)hal->mmap[0] & 0x10))
        return;
    reset = (uint32_t *)(uintptr_t)(hal->mmap[1] + 0x100);
    *reset |= 1;
    barrier();
    status = (volatile uint32_t *)(uintptr_t)(hal->mmap[1] + 0x104);
    gettimeofday(&t0, NULL);
    for (;;) {
        if ((*status & 0x11) == 0x11)
            return;
        gettimeofday(&t1, NULL);
        if (t1.tv_sec != t0.tv_sec) {
            if ((t1.tv_sec - t0.tv_sec) * 1000000 + t1.tv_usec - t0.tv_usec > 20000)
                return;
        } else if (t1.tv_usec - t0.tv_usec > 20000) {
            return;
        }
    }
}

static void fill_lock(vc_hal_t *hal, VAL_HW_LOCK_T *lock)
{
    memset(lock, 0, sizeof(*lock));
    lock->pvHandle = hal;
    lock->u4HandleSize = sizeof(*hal);
    lock->u4TimeoutMs = 1000;
    lock->eDriverType = (VAL_DRIVER_TYPE_T)hal->driver_type;
    lock->bSecureInst = 0;
}

VAL_RESULT_T eHalCmdProc(
        VAL_HANDLE_T *a_hHalHandle,
        HAL_CMD_T a_eHalCmd,
        VAL_VOID_T *a_pvInParam,
        VAL_VOID_T *a_pvOutParam)
{
    vc_hal_t *hal;
    P_VCODEC_DRV_CMD_T cmd = a_pvInParam;

    (void)a_pvOutParam; /* the stock engine never reads it */
    if (a_eHalCmd != HAL_CMD_SET_CMD_QUEUE)
        /* SET_POWER and SET_ISR are accepted no-ops, anything else is
         * VAL_RESULT_INVALID_PARAMETER (SPEC.md 3.1). */
        return a_eHalCmd <= HAL_CMD_SET_ISR ? VAL_RESULT_NO_ERROR : VAL_RESULT_INVALID_PARAMETER;
    if (!a_hHalHandle || !a_pvInParam)
        return VAL_RESULT_INVALID_PARAMETER;
    hal = (vc_hal_t *)(uintptr_t)*a_hHalHandle;
    if (!hal)
        return VAL_RESULT_INVALID_PARAMETER;

    for (; cmd->type != END_CMD; cmd++) {
        switch (cmd->type) {
        case ENABLE_HW_CMD: {
            VAL_HW_LOCK_T lock;

            fill_lock(hal, &lock);
            /* The stock engine retries until the lock is granted. */
            while (eVideoLockHW(&lock, sizeof(lock)) != VAL_RESULT_NO_ERROR)
                usleep(1000);
            hal->frame_count++;
            break;
        }
        case DISABLE_HW_CMD: {
            VAL_HW_LOCK_T lock;

            wait_vdec_idle(hal);
            fill_lock(hal, &lock);
            (void)eVideoUnLockHW(&lock, sizeof(lock));
            break;
        }
        case WRITE_REG_CMD: {
            uint32_t *p = reg_of(hal, cmd->address, cmd->offset);

            if (p) {
                *p = (uint32_t)cmd->value;
                barrier();
            }
            break;
        }
        case READ_REG_CMD: {
            uint32_t *p = reg_of(hal, cmd->address, cmd->offset);

            if (p && cmd->value)
                *(uint32_t *)(uintptr_t)cmd->value = *p;
            break;
        }
        case WRITE_SYSRAM_CMD:
            if (cmd->address)
                *(uint32_t *)(uintptr_t)cmd->address = (uint32_t)cmd->value;
            break;
        case READ_SYSRAM_CMD:
            if (cmd->value && cmd->address)
                *(uint32_t *)(uintptr_t)cmd->value = *(uint32_t *)(uintptr_t)cmd->address;
            break;
        case MASTER_WRITE_CMD: {
            uint32_t *p = reg_of(hal, cmd->address, cmd->offset);

            if (p) {
                *p = (*p & (uint32_t)cmd->mask) | (uint32_t)cmd->value;
                barrier();
            }
            break;
        }
        case WRITE_SYSRAM_RANGE_CMD:
        case READ_SYSRAM_RANGE_CMD:
        case SETUP_ISR_CMD:
            /* The stock engine does nothing for these three. */
            break;
        case WAIT_ISR_CMD: {
            VAL_ISR_T isr;
            VAL_RESULT_T r;

            memset(&isr, 0, sizeof(isr));
            isr.pvHandle = hal;
            isr.u4HandleSize = 4;
            isr.eDriverType = (VAL_DRIVER_TYPE_T)hal->driver_type;
            isr.u4TimeoutMs = hal->timeout;
            r = WaitISR((VAL_HW_LOCK_T *)&isr, sizeof(isr));
            if (cmd->value)
                *(uint32_t *)(uintptr_t)cmd->value = (uint32_t)r;
            wait_vdec_idle(hal);
            break;
        }
        case TIMEOUT_CMD:
            hal->timeout = (uint32_t)cmd->value;
            break;
        case MB_CMD:
            ioctl(hal->fd_vdec, VCODEC_MB, NULL);
            break;
        case POLL_REG_STATUS_CMD: {
            uint32_t *p = reg_of(hal, cmd->address, cmd->offset);
            volatile uint32_t *dest = (volatile uint32_t *)(uintptr_t)cmd->value;
            int i;

            if (!p || !dest)
                break;
            *dest = *p;
            /* The stock loop reads at most 10001 times and gives up silently;
             * a mask of 0 therefore always runs the whole budget. */
            for (i = 0; i < 10001; i++) {
                if (*dest & (uint32_t)cmd->mask)
                    break;
                *dest = *p;
            }
            break;
        }
        default:
            /* Types above END_CMD are skipped without touching anything. */
            break;
        }
    }
    return VAL_RESULT_NO_ERROR;
}

VAL_RESULT_T eHalInit(VAL_HANDLE_T *a_phHalHandle, int a_eHalCodecType)
{
    vc_hal_t *hal;
    int i;
    int fd;
    int failed = 0;
    unsigned long pa = 0;
    int is_vdec = (a_eHalCodecType == 0);

    if (!a_phHalHandle)
        return VAL_RESULT_INVALID_PARAMETER;
    /* The handle itself is an allocation the driver hands to the kernel as the
     * lock owner; it is 200 bytes and must be physically contiguous, so it
     * comes from ION like the stock one (SPEC.md 3.1). */
    hal = vc_mem_alloc(sizeof(*hal), 1, is_vdec, &pa);
    if (!hal)
        return VAL_RESULT_INVALID_MEMORY;
    memset(hal, 0, sizeof(*hal));
    /* The 88-byte allocation record of the handle lives inside it, so
     * eHalDeInit can free it the way the stock code does. */
    memcpy(hal->mem_record, &s_handle_mem, sizeof(s_handle_mem));
    *a_phHalHandle = (VAL_HANDLE_T)(uintptr_t)hal;
    hal->timeout = 50;
    fd = open("/dev/Vcodec", O_RDWR);
    hal->fd_vdec = fd;
    if (fd < 0) {
        (void)eVideoMemFree((VAL_MEMORY_T *)(void *)hal->mem_record, sizeof(VAL_MEMORY_T));
        return VAL_RESULT_INVALID_DRIVER;
    }
    for (i = 0; i < VC_WINDOW_COUNT; i++) {
        if (i == 13 && is_vdec)
            continue; /* the encoder register window is mapped for VENC only */
        void *va = mmap(NULL, vc_windows[i].len, PROT_READ | PROT_WRITE, MAP_SHARED, fd,
                        (off_t)vc_windows[i].pa);
        if (va == MAP_FAILED) {
            /* The stock code logs and keeps going with a NULL slot, which the
             * command engine then skips (SPEC.md 3.2). */
            hal->mmap[i] = 0;
            failed = 1;
            continue;
        }
        hal->mmap[i] = (unsigned long)(uintptr_t)va;
    }
    if (failed)
        return VAL_RESULT_INVALID_MEMORY;
    return VAL_RESULT_NO_ERROR;
}

VAL_RESULT_T eHalDeInit(VAL_HANDLE_T *a_phHalHandle)
{
    vc_hal_t *hal;
    int i;

    if (!a_phHalHandle)
        return VAL_RESULT_INVALID_PARAMETER;
    hal = (vc_hal_t *)(uintptr_t)*a_phHalHandle;
    if (!hal)
        return VAL_RESULT_INVALID_PARAMETER;
    /* The stock order: the twelve decoder windows, close, the encoder window,
     * then the handle.  *a_phHalHandle is left pointing at the freed memory,
     * as the stock code leaves it. */
    for (i = 0; i < 13; i++) {
        if (!hal->mmap[i])
            continue;
        munmap((void *)(uintptr_t)hal->mmap[i], vc_windows[i].len);
        hal->mmap[i] = 0;
    }
    if (hal->fd_vdec >= 0)
        close(hal->fd_vdec);
    hal->fd_vdec = -1;
    if (hal->mmap[13]) {
        munmap((void *)(uintptr_t)hal->mmap[13], vc_windows[13].len);
        hal->mmap[13] = 0;
    }
    (void)eVideoMemFree((VAL_MEMORY_T *)(void *)hal->mem_record, sizeof(VAL_MEMORY_T));
    return VAL_RESULT_NO_ERROR;
}
