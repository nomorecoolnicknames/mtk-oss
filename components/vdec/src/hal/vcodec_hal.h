// SPDX-License-Identifier: Apache-2.0
/*
 * Internal definitions of the libvcodec_utility replacement: the HAL handle as
 * the stock library lays it out, the register windows, and the bit reader's
 * context.
 */
#ifndef MTKOSS_VDEC_HAL_H
#define MTKOSS_VDEC_HAL_H

#include <stdint.h>

#include "vcodec_abi.h"

/*
 * The stock HAL_HANDLE_T (hal_api.h:136-152) is 200 bytes and the closed
 * libvcodecdrv.so reads it: the field offsets below are proven by the stock
 * utility's own accesses (SPEC.md section 3.2).  The array has room for 17
 * entries while this kernel's REGISTER_GROUP_T has 15, so the last two slots
 * are never filled; they exist to keep the following fields at their offsets.
 */
typedef struct {
    int fd_vdec;             /* 0x00 */
    int fd_venc;             /* 0x04 */
    uint8_t mem_record[88];  /* 0x08: the 88-byte allocation record of the handle itself */
    unsigned long mmap[17];  /* 0x60: mapped register windows, by REGISTER_GROUP_T */
    int driver_type;         /* 0xa4: VAL_DRIVER_TYPE_T, written by eBufInit */
    uint32_t timeout;        /* 0xa8: u4TimeOut, default 50 ms */
    uint32_t frame_count;    /* 0xac: incremented once per ENABLE_HW_CMD */
    void *dump;              /* 0xb0: register dump file, always NULL here */
    int prof_hw_time;        /* 0xb4: profiling flag, always 0 here */
    uint64_t hw_time[2];     /* 0xb8 */
} vc_hal_t;

/* One register window: the physical base and length the driver maps. */
struct vc_window {
    unsigned long pa;
    unsigned long len;
};

/* The 14 windows eHalInit maps, indexed by REGISTER_GROUP_T (SPEC.md 3.2). */
extern const struct vc_window vc_windows[17];
#define VC_WINDOW_COUNT 14

/*
 * The bit reader's context.  The offsets are the stock ones (bits_api.h:14-42,
 * verified in SPEC.md section 5); fields the stock code never reads are kept
 * so the layout matches.
 */
typedef struct {
    uint32_t hHALHandle;             /* 0x00 */
    uint32_t hVALHandle;             /* 0x04 */
    struct {
        unsigned long va;            /* 0x08 */
        unsigned long pa;            /* 0x0c */
        unsigned long size;          /* 0x10 */
        unsigned long reserved;      /* 0x14 */
        uint64_t ext;                /* 0x18: the TEE-extended tail of VAL_MEM_ADDR_T */
    } bits_start;                    /* 24 bytes */
    uint8_t handle_mem[88];          /* 0x20 */
    uint32_t reading_mode;           /* 0x78: 0 software, 1 mmap, 2 hardware */
    unsigned long start_addr;        /* 0x7c */
    uint32_t size;                   /* 0x80 */
    uint32_t bit_cnt;                /* 0x84: raw bit position */
    uint32_t zero_cnt;               /* 0x88 */
    uint32_t cur32;                  /* 0x8c: the current big-endian window */
    uint32_t cur_bit_cnt;            /* 0x90: bits consumed from cur32 */
    uint32_t n03_remove_count;       /* 0x94 */
    uint32_t n03_count_bit;          /* 0x98: never used by the stock code */
    int32_t n03_first;               /* 0x9c */
    int32_t n03_second;              /* 0xa0 */
    uint32_t n03_remove_ignore;      /* 0xa4: never used by the stock code */
    uint8_t first_check;             /* 0xa8: never used by the stock code */
    uint8_t ever_remove;             /* 0xa9: never used by the stock code */
    uint8_t ignore_by_bs;            /* 0xaa */
    uint8_t eof;                     /* 0xab */
    void (*prepare)(void *bits);     /* 0xac: the refill hook */
    int format;                      /* 0xb0: VAL_DRIVER_TYPE_T */
    uint32_t value;                  /* 0xb4 */
} vc_bits_t;

/* Position bookkeeping shared by eBufGetBits and the refill hook. */
void vc_bits_cash_03(vc_bits_t *b, uint32_t new_cur_bit_cnt);

/* One hardware bit read: the hardware encodes the width in the address. */
uint32_t vc_hw_bits(unsigned long reg, uint32_t bits);

/* ION-backed allocation used for the HAL handle (SPEC.md section 3.1). */
extern VAL_MEMORY_T s_handle_mem;
void *vc_mem_alloc(size_t size, size_t align, int codec, unsigned long *pa);

#endif /* MTKOSS_VDEC_HAL_H */
