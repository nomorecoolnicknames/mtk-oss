// SPDX-License-Identifier: Apache-2.0
/*
 * Differential driver for the libvcodec_utility replacement.
 *
 * Runs the same calls against the stock library and against the replacement
 * (LD_LIBRARY_PATH decides which), printing only values that must be equal:
 * return codes, the words read back from the emulated register windows, bit
 * reader results and the physical addresses the emulated ION hands out.
 * Pointers and fds are never printed, so two runs are comparable.
 *
 *   util_t queue   register command engine (eHalInit/eHalCmdProc/eHalDeInit)
 *   util_t bits <file>  RBSP bit reader over the file's contents
 *   util_t mem     allocation, set, copy and free through the ION shim
 */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "vcodec_abi.h"

static void run_queue(VAL_HANDLE_T *h, const char *name, VCODEC_DRV_CMD_T *q)
{
    VAL_RESULT_T r = eHalCmdProc(h, HAL_CMD_SET_CMD_QUEUE, q, NULL);

    printf("queue %s ret=%d\n", name, (int)r);
}

static int cmd_queue(void)
{
    VAL_HANDLE_T h = 0;
    VAL_RESULT_T r;
    uint32_t read_back = 0, polled = 0, misc_read = 0, isr = 0;
    unsigned long avcvld, misc, vldtop;

    /* The stock driver opens /dev/Vcodec and takes its power reference before
     * it builds the HAL handle; eValInit's argument is the driver type. */
    {
        VAL_HANDLE_T type = VAL_DRIVER_TYPE_H264_DEC;

        printf("valinit=%d\n", (int)eValInit(&type));
    }
    r = eHalInit(&h, 0);
    printf("halinit=%d handle=%d\n", (int)r, h != 0);
    if (r != VAL_RESULT_NO_ERROR || !h)
        return 1;
    avcvld = eHalGetMMAP(&h, 0x16023000);
    misc = eHalGetMMAP(&h, 0x16020000);
    vldtop = eHalGetMMAP(&h, 0x16021800);
    printf("mmap avcvld=%d misc=%d vldtop=%d\n", avcvld != 0, misc != 0, vldtop != 0);

    /* 1: plain writes, a read back, the +0x800 window, a masked write, a poll,
     *    the timeout, the memory barrier ioctl and the end marker. */
    {
        VCODEC_DRV_CMD_T q[] = {
            {ENABLE_HW_CMD, 0, 0, 0, 0},
            {WRITE_REG_CMD, 0x16023000, 0x88, 0x000d2345, 0xffffffff},
            {WRITE_REG_CMD, 0x16022000, 0x00, 0x12345678, 0},
            {READ_REG_CMD, 0x16023000, 0x88, (VAL_ULONG_T)(uintptr_t)&read_back, 0},
            {WRITE_REG_CMD, 0x16021800, 0x10, 0xa5a5a5a5, 0},
            {MASTER_WRITE_CMD, 0x16022000, 0x00, 0x0000ff00, 0xffff00ff},
            {READ_REG_CMD, 0x16022000, 0x00, (VAL_ULONG_T)(uintptr_t)&misc_read, 0},
            {POLL_REG_STATUS_CMD, 0x16020000, 0x104, (VAL_ULONG_T)(uintptr_t)&polled, 0},
            {TIMEOUT_CMD, 0, 0, 120, 0},
            {WAIT_ISR_CMD, 0, 0, (VAL_ULONG_T)(uintptr_t)&isr, 0},
            {MB_CMD, 0, 0, 0, 0},
            {DISABLE_HW_CMD, 0, 0, 0, 0},
            {END_CMD, 0, 0, 0, 0},
        };
        run_queue(&h, "mixed", q);
        printf("read avcvld_88=%08x misc_00=%08x poll=%08x isr=%08x\n", read_back, misc_read,
               polled, isr);
    }
    /* 2: an unknown command type is skipped, not fatal. */
    {
        VCODEC_DRV_CMD_T q[] = {
            {WRITE_REG_CMD, 0x16023000, 0x8c, 0x11223344, 0},
            {40, 0x16023000, 0x8c, 0xdeadbeef, 0},
            {READ_REG_CMD, 0x16023000, 0x8c, (VAL_ULONG_T)(uintptr_t)&read_back, 0},
            {END_CMD, 0, 0, 0, 0},
        };
        run_queue(&h, "unknown_type", q);
        printf("read avcvld_8c=%08x\n", read_back);
    }
    /* 3: a queue made only of the types the engine ignores. */
    {
        VCODEC_DRV_CMD_T q[] = {
            {SETUP_ISR_CMD, 0x16023000, 0x90, 0x1, 0},
            {WRITE_SYSRAM_RANGE_CMD, 0x16023000, 0x94, 0x2, 0},
            {READ_SYSRAM_RANGE_CMD, 0x16023000, 0x98, 0x3, 0},
            {END_CMD, 0, 0, 0, 0},
        };
        run_queue(&h, "ignored", q);
    }
    /* 4: the top-level commands. */
    printf("cmd power=%d isr=%d cache=%d huge=%d\n",
           (int)eHalCmdProc(&h, HAL_CMD_SET_POWER, NULL, NULL),
           (int)eHalCmdProc(&h, HAL_CMD_SET_ISR, NULL, NULL),
           (int)eHalCmdProc(&h, HAL_CMD_GET_CACHE_CTRL_ADDR, NULL, NULL),
           (int)eHalCmdProc(&h, (HAL_CMD_T)99, NULL, NULL));

    r = eHalDeInit(&h);
    printf("haldeinit=%d\n", (int)r);
    {
        VAL_HANDLE_T type = VAL_DRIVER_TYPE_H264_DEC;

        printf("valdeinit=%d\n", (int)eValDeInit(&type));
    }
    return 0;
}

static uint8_t *read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    uint8_t *buf;
    long n;

    if (!f) {
        perror(path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = malloc((size_t)n + 1);
    if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        free(buf);
        return NULL;
    }
    fclose(f);
    *len = (size_t)n;
    return buf;
}

/* The bit handle's layout is the stock one (SPEC.md section 5.1); printing its
 * state is what localises a difference between two readers. */
struct bits_state {
    uint32_t hhal;
    uint32_t hval;
    uint8_t start[24];
    uint8_t mem[88];
    uint32_t reading_mode;   /* 0x78 */
    uint32_t start_addr;     /* 0x7c */
    uint32_t size;           /* 0x80 */
    uint32_t bit_cnt;        /* 0x84 */
    uint32_t zero_cnt;       /* 0x88 */
    uint32_t cur32;          /* 0x8c */
    uint32_t cur_bit_cnt;    /* 0x90 */
    uint32_t n03_remove;     /* 0x94 */
    uint32_t n03_count_bit;  /* 0x98 */
    int32_t n03_first;       /* 0x9c */
    int32_t n03_second;      /* 0xa0 */
    uint32_t n03_ignore;     /* 0xa4 */
    uint8_t first_check;     /* 0xa8 */
    uint8_t ever_remove;     /* 0xa9 */
    uint8_t ignore_by_bs;    /* 0xaa */
    uint8_t eof;             /* 0xab */
    uint32_t prepare;        /* 0xac */
    uint32_t format;         /* 0xb0 */
    uint32_t value;          /* 0xb4 */
};

static void print_state(VAL_HANDLE_T *h, const char *tag)
{
    const struct bits_state *st = h ? (const struct bits_state *)(uintptr_t)*h : NULL;

    if (!st)
        return;
    printf("  %s cnt=%u cur=%08x off=%u zero=%u n03=%u/%d/%d eof=%u\n", tag, st->bit_cnt,
           st->cur32, st->cur_bit_cnt, st->zero_cnt, st->n03_remove, st->n03_first,
           st->n03_second, st->eof);
}

static int cmd_bits(const char *path, int golomb)
{
    uint8_t *data;
    size_t len;
    VAL_HANDLE_T bits = 0;
    VAL_MEM_ADDR_T addr;
    VAL_RESULT_T r;
    uint32_t i, v;
    int32_t s;

    data = read_file(path, &len);
    if (!data)
        return 1;
    memset(&addr, 0, sizeof(addr));
    addr.u4VA = (VAL_ULONG_T)(uintptr_t)data;
    addr.u4PA = 0x40000000;
    addr.u4Size = (VAL_ULONG_T)len;
    r = eBufInit(&bits, 0, 0, addr, 0 /* software */, VAL_DRIVER_TYPE_MP4_DEC);
    printf("bufinit=%d size=%u\n", (int)r, eBufGetBufSize(&bits));
    printf("paddr=%08x\n", eBufGetPAddr(&bits));
    for (i = 0; i < 24; i++) {
        uint32_t n = 1 + (i % 17);
        uint32_t cnt;
        int eof;

        v = eBufGetBits(&bits, n);
        cnt = eBufGetBitCnt(&bits);
        eof = (int)eBufCheckEOF(&bits);
        printf("getbits[%u,%u]=%08x cnt=%u eof=%d\n", i, n, v, cnt, eof);
        print_state(&bits, "state");
        printf("  next[%u]=%08x\n", n, eBufNextBits(&bits, n));
    }
    /* Golomb reads are only compared inside the buffer: past its end the stock
     * reader keeps its own wrapped state and returns values that depend on it
     * (NOTES.md, "what is not reproduced"). */
    for (i = 0; golomb && i < 12; i++) {
        uint32_t cnt;

        if (eBufGetBitCnt(&bits) >= eBufGetBufSize(&bits) * 8) {
            printf("golomb-stop at %u\n", i);
            break;
        }
        v = eBufGetUEGolomb(&bits);
        s = eBufGetSEGolomb(&bits);
        cnt = eBufGetBitCnt(&bits);
        printf("golomb[%u]=%u se=%d cnt=%u\n", i, v, s, cnt);
    }
    NextBytesAlignment(&bits, 4);
    printf("align4 cnt=%u\n", eBufGetBitCnt(&bits));
    for (i = 0; i < 40; i++) {
        if (eBufGetBitCnt(&bits) >= eBufGetBufSize(&bits) * 8) {
            printf("tail-stop at %u\n", i);
            break;
        }
        printf("tail[%u]=%08x\n", i, eBufGetBits(&bits, 32));
    }
    printf("reinit=%d\n", (int)eBufReInite(&bits, 0, 40));
    r = eBufDeinit(&bits);
    printf("bufdeinit=%d\n", (int)r);
    free(data);
    return 0;
}

static int cmd_mem(void)
{
    VAL_MEMORY_T rec, dst;
    VAL_RESULT_T r;
    static uint8_t payload[64];

    memset(&rec, 0, sizeof(rec));
    rec.eMemType = VAL_MEM_TYPE_FOR_HW_CACHEABLE;
    rec.u4MemSize = 0x2000;
    rec.eAlignment = VAL_MEM_ALIGN_4K;
    rec.eMemCodec = VAL_MEM_CODEC_FOR_VDEC;
    r = eVideoMemAlloc(&rec, sizeof(rec));
    printf("memalloc=%d va=%d pa=%08x alignva=%d sharefd=%d\n", (int)r, rec.pvMemVa != NULL,
           (unsigned)(uintptr_t)rec.pvMemPa, rec.pvAlignMemVa != NULL, rec.i4IonShareFd != 0);
    if (r != VAL_RESULT_NO_ERROR)
        return 1;
    memset(payload, 0x5a, sizeof(payload));
    r = eVideoMemSet(&rec, sizeof(rec), 0, 16);
    printf("memset=%d first=%02x\n", (int)r, ((uint8_t *)rec.pvAlignMemVa)[0]);
    memset(&dst, 0, sizeof(dst));
    dst.eMemType = VAL_MEM_TYPE_FOR_HW_CACHEABLE;
    dst.u4MemSize = 0x1000;
    dst.eAlignment = VAL_MEM_ALIGN_4K;
    dst.eMemCodec = VAL_MEM_CODEC_FOR_VDEC;
    r = eVideoMemAlloc(&dst, sizeof(dst));
    printf("memalloc2=%d pa=%08x\n", (int)r, (unsigned)(uintptr_t)dst.pvMemPa);
    memcpy(dst.pvAlignMemVa, payload, sizeof(payload));
    printf("memcpy=%d cmp=%d\n",
           (int)eVideoMemCpy(&dst, sizeof(dst), &rec, sizeof(rec), 8),
           (int)eVideoMemCmp(&rec, sizeof(rec), &rec, sizeof(rec), &dst, sizeof(dst), 8));
    printf("flush=%d inval=%d\n", (int)eVideoFlushCache(NULL, 0, 0),
           (int)eVideoInvalidateCache(&rec, sizeof(rec), 1));
    printf("memfree=%d memfree2=%d\n", (int)eVideoMemFree(&rec, sizeof(rec)),
           (int)eVideoMemFree(&dst, sizeof(dst)));
    printf("memfree_again=%d\n", (int)eVideoMemFree(&rec, sizeof(rec)));
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s queue|bits|bitsnogolomb <file>|mem\n", argv[0]);
        return 2;
    }
    if (!strcmp(argv[1], "queue"))
        return cmd_queue();
    if (!strcmp(argv[1], "bits") && argc > 2)
        return cmd_bits(argv[2], 1);
    if (!strcmp(argv[1], "bitsnogolomb") && argc > 2)
        return cmd_bits(argv[2], 0);
    if (!strcmp(argv[1], "mem"))
        return cmd_mem();
    fprintf(stderr, "unknown mode %s\n", argv[1]);
    return 2;
}
