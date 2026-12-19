// SPDX-License-Identifier: Apache-2.0
/*
 * The RBSP bit reader of the stock libvcodec_utility.so, re-implemented.
 *
 * Who uses this: the closed libvcodecdrv.so imports eBufInit, eBufGetBits,
 * eBufNextBits, eBufGetBitCnt, eBufGetBufSize, eBufCheckEOF and eBufDeinit and
 * calls them from its MPEG-4 part 2, DivX 3.11 and MPEG-2 software parsers.
 * Its H.264 decoder does not read bits through this API at all - slice syntax
 * is decoded by the hardware VLD and read back from registers, and SPS/PPS go
 * through a private RBSP reader inside libvcodecdrv - so this file is not on
 * the H.264 path.  It exists so the closed driver can keep decoding the other
 * codecs without the closed utility library.
 *
 * Bit order and the raw-versus-logical position counter follow the stock code;
 * SPEC.md section 5 gives the instruction address behind each rule and
 * tests/run.sh compares every returned value with the stock library on the
 * same buffers.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "vcodec_abi.h"
#include "vcodec_hal.h"

/*
 * Formats that select the emulation-prevention (00 00 03) remover inside
 * eBufInit: the stock code tests format - 6 against the bit mask 0x00880001,
 * i.e. formats 6, 25 and 29 (SPEC.md 5.2).  This implementation only has the
 * plain reader, so it refuses them instead of returning wrong bits.  Format 6
 * is H264_DEC, which never uses this API; 25 and 29 are codecs this tree does
 * not decode (the kernel headers number 25 VC1_ADV_DEC and 29 HEVC_DEC).
 */
static int format_uses_remover(int format)
{
    switch (format) {
    case 6:
    case 25:
    case 29:
        return 1;
    default:
        return 0;
    }
}

/* *a_phBitsHandle is the handle: the stock ABI dereferences the argument. */
static vc_bits_t *bits_of(VAL_HANDLE_T *h)
{
    return h ? (vc_bits_t *)(uintptr_t)*h : NULL;
}

/* ARM shift semantics: the shift amount is taken modulo 32, which is what the
 * stock code does when a bit count exceeds 32 (SPEC.md 5.6). */
static uint32_t shr32(uint32_t x, uint32_t n)
{
    return x >> (n & 31);
}

static uint32_t shl32(uint32_t x, uint32_t n)
{
    return x << (n & 31);
}

static uint32_t read_be_word(const vc_bits_t *b, unsigned long byte)
{
    const uint8_t *p = (const uint8_t *)(uintptr_t)b->start_addr;
    unsigned i;
    uint32_t w = 0;

    if (byte + 4 <= b->size)
        return ((uint32_t)p[byte] << 24) | ((uint32_t)p[byte + 1] << 16) |
               ((uint32_t)p[byte + 2] << 8) | p[byte + 3];
    for (i = 0; i < 4; i++)
        if (byte + i < b->size)
            w |= (uint32_t)p[byte + i] << (24 - 8 * i);
    return w;
}

/*
 * Load the next window.  The last window is zero-padded and sets bEOF; a read
 * at or past the end of the buffer yields zero, which is what the stock reader
 * returns too (it never tests bEOF inside eBufGetBits).
 */
static void prepare_normal(void *bits)
{
    vc_bits_t *b = bits;
    unsigned long byte = b->bit_cnt >> 3;

    b->cur_bit_cnt = 0;
    if (byte == b->size) {
        b->cur32 = 0;
        b->eof = 1;
        return;
    }
    b->cur32 = read_be_word(b, byte);
    if (byte + 4 > b->size)
        b->eof = 1;
}

VAL_RESULT_T eBufInit(
        VAL_HANDLE_T *a_phBitsHandle,
        VAL_HANDLE_T hVALHandle,
        VAL_HANDLE_T hHALHandle,
        VAL_MEM_ADDR_T rBufAddrStart,
        uint32_t nMode,
        VAL_DRIVER_TYPE_T vFormat)
{
    vc_bits_t *b;

    if (!a_phBitsHandle)
        return VAL_RESULT_INVALID_PARAMETER;
    if (format_uses_remover((int)vFormat)) {
        /* See the comment at the top of this file. */
        return VAL_RESULT_INVALID_PARAMETER;
    }
    b = calloc(1, sizeof(*b));
    if (!b)
        return VAL_RESULT_INVALID_MEMORY;
    b->hHALHandle = (uint32_t)hHALHandle;
    b->hVALHandle = (uint32_t)hVALHandle;
    b->bits_start.va = (unsigned long)rBufAddrStart.u4VA;
    b->bits_start.pa = (unsigned long)rBufAddrStart.u4PA;
    b->bits_start.size = (unsigned long)rBufAddrStart.u4Size;
    b->reading_mode = nMode;
    b->start_addr = (unsigned long)rBufAddrStart.u4VA;
    b->size = (uint32_t)rBufAddrStart.u4Size;
    b->n03_first = -1;
    b->n03_second = -1;
    b->prepare = prepare_normal;
    b->format = (int)vFormat;
    /* The driver type lives in the HAL handle and eHalCmdProc reads it there
     * (the stock eBufInit stores it the same way, SPEC.md 3.2). */
    if (hHALHandle) {
        vc_hal_t *hal = (vc_hal_t *)(uintptr_t)*(VAL_HANDLE_T *)hHALHandle;
        if (hal)
            hal->driver_type = (int)vFormat;
    }
    *a_phBitsHandle = (VAL_HANDLE_T)(uintptr_t)b;
    b->prepare(b);
    return VAL_RESULT_NO_ERROR;
}

VAL_RESULT_T eBufDeinit(VAL_HANDLE_T *a_phBitsHandle)
{
    vc_bits_t *b = bits_of(a_phBitsHandle);

    if (!b)
        return VAL_RESULT_INVALID_PARAMETER;
    free(b);
    *a_phBitsHandle = 0;
    return VAL_RESULT_NO_ERROR;
}

uint32_t vc_hw_bits(unsigned long reg, uint32_t bits)
{
    const volatile uint32_t *p;

    if (!reg || !bits)
        return 0;
    if (bits > 32)
        bits = 32;
    p = (const volatile uint32_t *)(uintptr_t)(reg + 4 * bits);
    return *p >> (32 - bits);
}

uint32_t eBufGetBits(VAL_HANDLE_T *a_phBitsHandle, uint32_t num_bits)
{
    vc_bits_t *b = bits_of(a_phBitsHandle);
    uint32_t off, room, need, value;

    if (!b)
        return 0;
    if (b->reading_mode == 1)
        return 0;
    if (b->reading_mode == 2) {
        unsigned long reg = eHalGetMMAP((VAL_HANDLE_T *)(uintptr_t)&b->hHALHandle, 0x16021000);

        if ((b->bit_cnt >> 3) > b->size || num_bits + b->bit_cnt > b->size * 8) {
            b->bit_cnt = b->size * 8;
            b->eof = 1;
            return 0;
        }
        if (num_bits <= 16)
            return vc_hw_bits(reg, num_bits);
        value = vc_hw_bits(reg, 16) << (num_bits - 16);
        b->bit_cnt += num_bits;
        return value | vc_hw_bits(reg, num_bits - 16);
    }
    if (!num_bits)
        return 0;

    off = b->cur_bit_cnt & 31;
    if (off == 0 && b->bit_cnt != 0)
        b->prepare(b);
    room = 32 - off;

    if (num_bits <= room) {
        /* Bits are consumed from the top of the window: drop the consumed ones
         * and keep the next num_bits. */
        value = (shr32(b->cur32, 32 - num_bits - off)) &
                (num_bits == 32 ? 0xffffffffu : ((1u << num_bits) - 1));
        b->bit_cnt += num_bits;
        b->cur_bit_cnt += num_bits;
        return value;
    }

    need = num_bits - room;
    if (num_bits > 32) {
        /* Only reachable through a Golomb overrun at the end of a buffer.  The
         * stock code pieces the value together with the ARM shift rule (the
         * amount is taken modulo 32), which drops the rest of the current
         * window and leaves the low (num_bits + off - 32) bits of the next
         * one; SPEC.md 5.6. */
        value = shr32(shl32(b->cur32, off), 32 - num_bits);
    } else {
        value = shl32(b->cur32 & ((1u << room) - 1), need);
    }
    b->bit_cnt += room;
    b->prepare(b);
    b->bit_cnt += need;
    b->cur_bit_cnt = need;
    value |= shr32(b->cur32, 32 - need) &
             (need >= 32 ? 0xffffffffu : ((1u << need) - 1));
    return value;
}

uint32_t eBufNextBits(VAL_HANDLE_T *a_phBitsHandle, uint32_t num_bits)
{
    vc_bits_t *b = bits_of(a_phBitsHandle);
    uint32_t off, room, need, next, value;

    if (!b)
        return 0;
    if (num_bits > 32)
        num_bits = 32;
    if (b->reading_mode == 1)
        return 0;
    if (b->reading_mode == 2) {
        unsigned long reg = eHalGetMMAP((VAL_HANDLE_T *)(uintptr_t)&b->hHALHandle, 0x16021000);
        return vc_hw_bits(reg, num_bits) >> ((32 - num_bits) & 31);
    }
    off = b->cur_bit_cnt & 31;
    room = 32 - off;
    if (num_bits <= room)
        return num_bits == 32 ? b->cur32
                              : (b->cur32 >> (32 - num_bits - off)) & ((1u << num_bits) - 1);
    /*
     * Look ahead into the raw next window: the stock reader applies no
     * 00 00 03 removal here and changes no counter.  A whole word is read
     * from the byte where the bits left in the current window end
     * (nBitCnt + room, 0x80d8), but a window that does not fit inside the
     * buffer is read from nBitCnt>>3 instead (0x80f4 uses nBitCnt>>3 as the
     * base while 0x811a uses the look-ahead index) - a quirk of the stock
     * function that this reproduces because callers see the difference.
     */
    {
        unsigned long idx = (b->bit_cnt + room) >> 3;

        if (b->eof) {
            next = 0;
        } else if (idx + 4 <= b->size) {
            next = read_be_word(b, idx);
        } else {
            unsigned long base = b->bit_cnt >> 3;
            unsigned long avail = base < b->size ? b->size - base : 0;
            uint32_t w = 0;
            unsigned long i;

            for (i = 0; i < avail && i < 4; i++)
                w = (w << 8) | ((const uint8_t *)(uintptr_t)b->start_addr)[base + i];
            for (; i < 4; i++)
                w <<= 8;
            next = w;
        }
    }
    need = num_bits - room;
    value = (b->cur32 & ((1u << room) - 1)) << need;
    value |= (next >> (32 - need)) & ((1u << need) - 1);
    return value;
}

uint32_t eBufGetUEGolomb(VAL_HANDLE_T *a_phBitsHandle)
{
    uint32_t zeros = 0;
    vc_bits_t *b;

    for (;;) {
        if (eBufGetBits(a_phBitsHandle, 1)) {
            if (!zeros)
                return 0;
            return ((1u << (zeros & 31)) - 1) + eBufGetBits(a_phBitsHandle, zeros);
        }
        b = bits_of(a_phBitsHandle);
        if (b && b->eof) {
            /* The stock reader treats end of buffer as a one bit and returns
             * the (meaningless) code number; callers only see it when they
             * read past the end of a NAL. */
            if (!zeros)
                return 0;
            return ((1u << (zeros & 31)) - 1) + eBufGetBits(a_phBitsHandle, zeros);
        }
        zeros++;
    }
}

int32_t eBufGetSEGolomb(VAL_HANDLE_T *a_phBitsHandle)
{
    uint32_t c = eBufGetUEGolomb(a_phBitsHandle);
    int32_t x = (int32_t)((c + 1) >> 1);

    return (c & 1) ? x : -x;
}

uint32_t eBufGetBitCnt(VAL_HANDLE_T *a_phBitsHandle)
{
    vc_bits_t *b = bits_of(a_phBitsHandle);

    return b ? b->bit_cnt : 0;
}

uint32_t eBufGetBufSize(VAL_HANDLE_T *a_phBitsHandle)
{
    vc_bits_t *b = bits_of(a_phBitsHandle);

    return b ? b->size : 0;
}

VAL_BOOL_T eBufCheckEOF(VAL_HANDLE_T *a_phBitsHandle)
{
    vc_bits_t *b = bits_of(a_phBitsHandle);

    return b ? (VAL_BOOL_T)b->eof : 0;
}

uint32_t eBufGetPAddr(VAL_HANDLE_T *a_phBitsHandle)
{
    vc_bits_t *b = bits_of(a_phBitsHandle);

    return b ? (uint32_t)b->bits_start.pa : 0;
}

VAL_BOOL_T eBufReInite(VAL_HANDLE_T *a_phBitsHandle, uint32_t nBytes, uint32_t nBits)
{
    (void)nBytes; /* the stock function ignores its second argument */
    while (nBits > 16) {
        eBufGetBits(a_phBitsHandle, 16);
        nBits -= 16;
    }
    if (nBits)
        eBufGetBits(a_phBitsHandle, nBits);
    return 1;
}

void NextBytesAlignment(VAL_HANDLE_T *a_phBitsHandle, uint32_t nBytesAlignment)
{
    vc_bits_t *b = bits_of(a_phBitsHandle);
    unsigned long cur, q;

    if (!b)
        return;
    if (b->reading_mode == 2) {
        while (b->bit_cnt & 7)
            eBufGetBits(a_phBitsHandle, 8 - (b->bit_cnt & 7));
        return;
    }
    /* The stock code rounds up on the raw counter and then refills; an
     * alignment of zero wraps the position back to the start. */
    cur = b->bit_cnt >> 3;
    if (b->bit_cnt & 7)
        cur++;
    if (!nBytesAlignment) {
        b->bit_cnt = 0;
    } else {
        q = cur / nBytesAlignment;
        if (cur - q * nBytesAlignment)
            cur = q * nBytesAlignment + nBytesAlignment;
        b->bit_cnt = (uint32_t)(cur * 8);
    }
    b->prepare(b);
}
