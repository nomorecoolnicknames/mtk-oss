// SPDX-License-Identifier: Apache-2.0
/*
 * One picture through the decoder: where it sits in output order, which
 * references it uses, and what that means in the decoder registers.
 *
 * The register program is a fixed sequence of writes with the parameter sets
 * and the slice header folded in (SPEC.md 7.7 lists the registers); the
 * reference lists are built here because the hardware is given the lists, not
 * the bitstream reordering commands.  The ioctl handshake around the program -
 * lock, wait for the interrupt, unlock - is part of it: the decoder must not be
 * programmed without the hardware lock.
 */
#include "h264_drv.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <android/log.h>

#include <sys/ioctl.h>

/* The register windows are memory-mapped words.  The tests build with
 * MTKOSS_VDEC_EMU: every access then goes through the emulator (tests/emu.c),
 * which traces it and answers the status and bit reader reads. */
#ifdef MTKOSS_VDEC_EMU
uint32_t mtkoss_vdec_emu_reg(int rd, volatile uint32_t *p, uint32_t v);
#else
#define mtkoss_vdec_emu_reg(rd, p, v) (v)
#endif

static inline void wr(volatile uint32_t *base, uint32_t off, uint32_t v)
{
    base[off >> 2] = v;
    (void)mtkoss_vdec_emu_reg(0, &base[off >> 2], v);
}

static inline uint32_t rd(volatile uint32_t *base, uint32_t off)
{
    return mtkoss_vdec_emu_reg(1, &base[off >> 2], base[off >> 2]);
}

static int compute_poc(h264_ctx_t *c, const h264_sps_t *sps, const h264_slice_t *sl)
{
    int poc = 0;
    int max_fn = 1 << (sps->log2_max_frame_num_minus4 + 4);

    if (sps->pic_order_cnt_type == 0) {
        int max_lsb = 1 << (sps->log2_max_pic_order_cnt_lsb_minus4 + 4);
        int top, bottom;
        if (sl->is_idr) {
            c->prev_poc_msb = 0;
            c->prev_poc_lsb = 0;
        } else {
            if (sl->pic_order_cnt_lsb < c->prev_poc_lsb &&
                (c->prev_poc_lsb - sl->pic_order_cnt_lsb) >= max_lsb / 2)
                c->prev_poc_msb += max_lsb;
            else if (sl->pic_order_cnt_lsb > c->prev_poc_lsb &&
                     (sl->pic_order_cnt_lsb - c->prev_poc_lsb) > max_lsb / 2)
                c->prev_poc_msb -= max_lsb;
        }
        c->prev_poc_lsb = sl->pic_order_cnt_lsb;
        top = c->prev_poc_msb + sl->pic_order_cnt_lsb;
        bottom = sl->field_pic_flag ? top : top + sl->delta_pic_order_cnt_bottom;
        poc = (top < bottom) ? top : bottom;
    } else if (sps->pic_order_cnt_type == 1) {
        int idr = sl->is_idr;
        int frame_num_offset;
        int abs_frame_num = 0;
        int expected = 0;
        int top, bottom;
        if (idr) {
            c->prev_frame_num = 0;
            c->prev_frame_num_offset = 0;
        }
        if (c->prev_frame_num > sl->frame_num)
            frame_num_offset = c->prev_frame_num_offset + max_fn;
        else
            frame_num_offset = c->prev_frame_num_offset;
        if (idr)
            frame_num_offset = 0;
        if (sps->num_ref_frames_in_pic_order_cnt_cycle != 0) {
            abs_frame_num = frame_num_offset + sl->frame_num;
            if (sl->nal_ref_idc == 0 && abs_frame_num > 0)
                abs_frame_num--;
        }
        if (abs_frame_num > 0) {
            int cycle = sps->num_ref_frames_in_pic_order_cnt_cycle;
            int delta_sum = 0;
            int pic_cnt_cycle, in_cycle, i;
            for (i = 0; i < cycle; i++)
                delta_sum += sps->offset_for_ref_frame[i];
            pic_cnt_cycle = (abs_frame_num - 1) / cycle;
            in_cycle = (abs_frame_num - 1) % cycle;
            expected = pic_cnt_cycle * delta_sum;
            for (i = 0; i <= in_cycle; i++)
                expected += sps->offset_for_ref_frame[i];
        }
        if (sl->nal_ref_idc == 0)
            expected += sps->offset_for_non_ref_pic;
        top = expected + sl->delta_pic_order_cnt[0];
        bottom = top + sps->offset_for_top_to_bottom_field +
                 sl->delta_pic_order_cnt[1];
        if (sl->field_pic_flag)
            poc = sl->bottom_field_flag ? bottom : top;
        else
            poc = (top < bottom) ? top : bottom;
        c->prev_frame_num = sl->frame_num;
        c->prev_frame_num_offset = frame_num_offset;
    } else if (sps->pic_order_cnt_type == 2) {
        int idr = sl->is_idr;
        int frame_num_offset;
        int temp;
        if (idr) {
            c->prev_frame_num = 0;
            c->prev_frame_num_offset = 0;
        }
        if (c->prev_frame_num > sl->frame_num)
            frame_num_offset = c->prev_frame_num_offset + max_fn;
        else
            frame_num_offset = c->prev_frame_num_offset;
        if (idr)
            frame_num_offset = 0;
        if (sl->nal_ref_idc == 0)
            temp = 2 * (frame_num_offset + sl->frame_num) - 1;
        else
            temp = 2 * (frame_num_offset + sl->frame_num);
        if (sl->field_pic_flag)
            poc = sl->bottom_field_flag ? temp + 1 : temp;
        else
            poc = temp;
        c->prev_frame_num = sl->frame_num;
        c->prev_frame_num_offset = frame_num_offset;
    } else {
        poc = sl->pic_order_cnt_lsb;
    }
    return poc;
}

static uint32_t max_dpb_mbs_of_level(int level_idc)
{
    switch (level_idc) {
    case 10: return 396;
    case 9: return 396;   /* 1b */
    case 11: return 900;
    case 12: return 2376;
    case 13: return 2376;
    case 20: return 2376;
    case 21: return 4752;
    case 22: return 8100;
    case 30: return 8100;
    case 31: return 18000;
    case 32: return 20480;
    case 40: return 32768;
    case 41: return 32768;
    case 42: return 34816;
    case 50: return 110400;
    case 51: return 184320;
    case 52: return 184320;
    case 60: return 696320;
    case 61: return 696320;
    case 62: return 696320;
    default: return 32768;
    }
}

int h264_dpb_size(const h264_sps_t *sps)
{
    uint32_t pic_mbs = (uint32_t)sps->width_mbs *
                       (uint32_t)sps->height_map_units *
                       (uint32_t)(2 - sps->frame_mbs_only_flag);
    uint32_t max_mbs = max_dpb_mbs_of_level(sps->level_idc);
    int frames = pic_mbs ? (int)(max_mbs / pic_mbs) : 0;
    int dpb = frames;
    if (dpb < sps->max_num_ref_frames)
        dpb = sps->max_num_ref_frames;
    if (dpb > 16)
        dpb = 16;
    if (dpb == 0)
        dpb = 16;
    if (sps->vui_parameters_present_flag && sps->bitstream_restriction_flag &&
        sps->max_dec_frame_buffering > dpb) {
        dpb = sps->max_dec_frame_buffering;
        if (dpb > 16)
            dpb = 16;
    }
    return dpb;
}

uint32_t h264_display_width(const h264_sps_t *sps)
{
    uint32_t width = (uint32_t)sps->width_mbs * 16;
    uint32_t unit = (sps->chroma_format_idc == 0) ? 1 : 2;
    if (sps->frame_cropping_flag)
        width -= unit * (uint32_t)(sps->crop_left + sps->crop_right);
    return width;
}

uint32_t h264_display_height(const h264_sps_t *sps)
{
    uint32_t height = (uint32_t)sps->height_map_units * 16;
    uint32_t unit = (sps->chroma_format_idc == 0) ? 1 : 2;
    if (sps->frame_cropping_flag)
        height -= unit * (uint32_t)(sps->crop_top + sps->crop_bottom);
    return height;
}

static uint32_t luma_size_of(const h264_sps_t *sps)
{
    uint32_t width = (uint32_t)sps->width_mbs * 16;
    uint32_t height = (uint32_t)sps->height_map_units * 16;
    uint32_t aligned = (height + 31) & ~31u;
    return width * aligned;
}

static uint32_t sps_avcvld88(const h264_sps_t *s)
{
    return ((uint32_t)(s->chroma_format_idc & 3))
         | (((uint32_t)s->log2_max_frame_num_minus4 & 0xf) << 2)
         | (((uint32_t)s->pic_order_cnt_type & 3) << 6)
         | (((uint32_t)s->log2_max_pic_order_cnt_lsb_minus4 & 0xf) << 8)
         | (((uint32_t)s->delta_pic_order_always_zero_flag & 1) << 12)
         | (((uint32_t)s->max_num_ref_frames & 0x1f) << 13)
         | (((uint32_t)s->frame_mbs_only_flag & 1) << 18)
         | (((uint32_t)s->mb_adaptive_frame_field_flag & 1) << 19)
         | (((uint32_t)s->direct_8x8_inference_flag & 1) << 20)
         | (1u << 21);
}

static uint32_t pps_avcvld90(const h264_pps_t *p)
{
    return ((uint32_t)(p->entropy_coding_mode_flag & 1))
         | (((uint32_t)p->bottom_field_pic_order_in_frame_present_flag & 1) << 1)
         | (((uint32_t)p->weighted_pred_flag & 1) << 2)
         | (((uint32_t)p->weighted_bipred_idc & 3) << 3)
         | ((((uint32_t)p->pic_init_qp_minus26) & 0x3f) << 5)
         | ((((uint32_t)p->chroma_qp_index_offset) & 0x1f) << 11)
         | (((uint32_t)p->deblocking_filter_control_present_flag & 1) << 16)
         | (((uint32_t)p->constrained_intra_pred_flag & 1) << 17)
         | (((uint32_t)p->transform_8x8_mode_flag & 1) << 18)
         | ((((uint32_t)p->second_chroma_qp_index_offset) & 0x1f) << 19);
}

static uint32_t pps_avcvld94(const h264_pps_t *p)
{
    return ((uint32_t)(p->num_ref_idx_l0_default_active_minus1 & 0x1f))
         | (((uint32_t)p->num_ref_idx_l1_default_active_minus1 & 0x1f) << 5);
}

static uint32_t slice_avcvld98(h264_ctx_t *c, const h264_slice_t *sl)
{
    uint32_t old = rd(c->avcvld, 0x98);
    uint32_t v = old & 0x1fffu;
    v |= ((uint32_t)sl->slice_type & 0xf) << 13;
    v |= ((uint32_t)sl->field_pic_flag & 1) << 17;
    v |= ((uint32_t)sl->bottom_field_flag & 1) << 18;
    v |= ((uint32_t)sl->direct_spatial_mv_pred_flag & 1) << 19;
    v |= ((uint32_t)sl->num_ref_idx_l0_active_minus1 & 0x1f) << 20;
    v |= ((uint32_t)sl->num_ref_idx_l1_active_minus1 & 0x1f) << 25;
    return v;
}

static uint32_t slice_avcvld9c(const h264_slice_t *sl)
{
    return (((uint32_t)sl->slice_qp_delta) & 0x7f)
         | (((uint32_t)sl->disable_deblocking_filter_idc & 3) << 7)
         | (((uint32_t)sl->slice_alpha_c0_offset_div2 & 0xf) << 9)
         | (((uint32_t)sl->slice_beta_offset_div2 & 0xf) << 13)
         | (((uint32_t)sl->nal_ref_idc & 3) << 17)
         | (((uint32_t)sl->is_idr & 1) << 19)
         | (((uint32_t)sl->cabac_init_idc & 3) << 20);
}

static void swap_reg(volatile uint32_t *base, uint32_t a, uint32_t b)
{
    uint32_t va = rd(base, a);
    uint32_t vb = rd(base, b);
    wr(base, a, vb);
    wr(base, b, va);
}

/* Busy VLD (VLD+0xf4 bit 15): wait for its idle bit 0, at most 50001 reads
 * (H264_HAL_ResetHW 0x1cec2, InitH264BarrelShifterAlign 0x1f40a). */
static void vld_wait_idle(h264_ctx_t *c)
{
    int n;

    if (!(rd(c->vld, 0xf4) & 0x8000u))
        return;
    for (n = 0; n < 50001; n++)
        if (rd(c->vld, 0xf4) & 1u)
            return;
}

/* bVDecIsVLDFetchOk (0x1f1c0): the shifter has its first words when VDEC_SYS
 * reads 0x111 and VLD+0xe8 bit 0 is set; bVDecWaitVldFetchOk tries 4097 times. */
static int vld_fetch_ok(h264_ctx_t *c)
{
    return rd(c->sys, 0) == 0x111u && (rd(c->vld, 0xe8) & 1u);
}

static int vld_wait_fetch(h264_ctx_t *c)
{
    int n;

    for (n = 0; n < 4097; n++)
        if (vld_fetch_ok(c))
            return 1;
    return 0;
}

static long elapsed_us(const struct timespec *t0)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (t.tv_sec - t0->tv_sec) * 1000000L + (t.tv_nsec - t0->tv_nsec) / 1000L;
}

/* Start one of the decoder's own syntax parsers (0x22c reordering, 0x230
 * weight table) and wait until it reports done, as H264_HAL_Reording (0x1e6fc)
 * and H264_HAL_PredWeightTable (0x1cd3c) do: 100 spins between reads, 1.5 ms. */
static void hw_run_parser(h264_ctx_t *c, uint32_t off)
{
    struct timespec t0;
    volatile int spin;

    wr(c->avcvld, off, 1);
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (;;) {
        for (spin = 0; spin < 100; spin++)
            ;
        if (rd(c->avcvld, off))
            return;
        if (elapsed_us(&t0) > 1500)
            return;
    }
}

/* A decoder still active after its interrupt (VDEC_SYS bit 4) is stopped
 * through MISC+0x100 and waited idle at MISC+0x104 (libvcodec_utility
 * eHalCmdProc 0x941e and 0x8e46), before the post-picture writes and the unlock. */
static void hw_stop_if_active(h264_ctx_t *c)
{
    struct timespec t0;

    if (!(rd(c->sys, 0) & 0x10u))
        return;
    wr(c->misc, 0x100, rd(c->misc, 0x100) | 1u);
    clock_gettime(CLOCK_MONOTONIC, &t0);
    while ((rd(c->misc, 0x104) & 0x11u) != 0x11u)
        if (elapsed_us(&t0) > 20000)
            return;
}

static void write_hw_reset(h264_ctx_t *c)
{
    vld_wait_idle(c);
    wr(c->vld, 0x108, 0x101);
    wr(c->sys, 0x0, 1);
    wr(c->misc, 0x84, 2);
    /* Bits 22 and up are kept (literal 0xff400000 at 0x1d10c), then read back. */
    wr(c->misc, 0x0, (rd(c->misc, 0x0) & 0xff400000u) | 0x801ff0u);
    (void)rd(c->misc, 0x0);
    wr(c->misc, 0xc8, 0x1f7);
    wr(c->misc, 0xcc, 0x53220180);
    wr(c->misc, 0x178, 0x60);
    wr(c->misc, 0xf4, 0);
    wr(c->misc, 0x84, 2);
    wr(c->vld, 0x108, 0);
    wr(c->sys, 0x18, 1);
    wr(c->misc, 0xec, 1);
    wr(c->misc, 0x4, 0x10);
    wr(c->misc, 0x160, 0x65ff10);
}

/* The bit reader, as H264_HAL_InitH264BarrelShift (0x1f640) and
 * InitH264BarrelShifterAlign (0x1f3dc) start it; 0 when the fetch never
 * completed, which the caller retries from the reset. */
static int write_barrel_shifter(h264_ctx_t *c, uint32_t work_mva, uint32_t vcl_len)
{
    uint32_t end = work_mva + vcl_len + 0x100;
    wr(c->vld, 0xc0, 0x40000);
    wr(c->avcvld, 0x84, 0xae00e007);
    wr(c->vldtop, 0x54, rd(c->vldtop, 0x54) | 1);
    wr(c->mc, 0x24, 6);
    wr(c->vld, 0xb4, work_mva >> 6);
    wr(c->vld, 0xb8, end >> 6);
    wr(c->vldtop, 0x28, c->buf32k.mva);
    wr(c->avcvld, 0x28c, 1);
    wr(c->avcvld, 0x28c, 0);
    vld_wait_idle(c);
    wr(c->vld, 0x110, rd(c->vld, 0x110) | 1);
    wr(c->vld, 0xb0, work_mva);
    wr(c->vld, 0xb0, work_mva);
    wr(c->vld, 0x110, end);
    wr(c->avcvld, 0x28c, 1);
    wr(c->vld, 0x108, 0x100);
    wr(c->vld, 0x108, 0);
    wr(c->vld, 0xcc, 0);
    wr(c->vld, 0x8c, 0x100000);
    if (!vld_wait_fetch(c))
        return 0;
    wr(c->vld, 0x8c, 0x800000);
    wr(c->avcvld, 0x28c, 0);
    (void)rd(c->avcvld, 0);
    return 1;
}

/*
 * The hardware bit reader (SPEC.md 7.7.1).  Reading AVCVLD+4n returns the
 * next bits and advances by n; +0 only peeks.  +0x23c and +0x240 decode one
 * ue(v) / se(v).  These are the accessors at 0x1c764-0x1c7ea.
 */
static uint32_t hw_u(h264_ctx_t *c, int n)
{
    uint32_t v = rd(c->avcvld, 0);

    (void)rd(c->avcvld, (uint32_t)n * 4u);
    return n ? v >> (32 - n) : 0;
}

static uint32_t hw_ue(h264_ctx_t *c)
{
    return rd(c->avcvld, 0x23c);
}

static int32_t hw_se(h264_ctx_t *c)
{
    return (int32_t)rd(c->avcvld, 0x240);
}

/* Each syntax element read through the hardware is checked against our own
 * parse: a difference means the reader is not where the decoder will start.
 * *bad counts elements; the first mismatch is logged and ends the picture. */
static void expect(int *bad, uint32_t got, uint32_t want)
{
    if (*bad < 0)
        return;
    (*bad)++;
    if (got != want) {
        __android_log_print(5, "mtkoss-vdec", "slice header element %d: reader %u, parser %u",
                            *bad, got, want);
        *bad = -1;
    }
}

/* H264_HAL_GetStartCode_8530 (0x1cc94): search the start code in hardware
 * unless the reader already sits on 00 00 01, then step over it and the NAL
 * header byte. */
static int hw_find_start_code(h264_ctx_t *c)
{
    uint32_t peek = rd(c->avcvld, 0);
    uint32_t ctl = rd(c->avcvld, 0x84);

    if ((peek >> 8) != 1 || (int32_t)ctl < 0) {
        uint32_t n = 0, st;

        wr(c->avcvld, 0x2d8, 1);
        while ((rd(c->avcvld, 0x2d8) & 1u) && ++n < 0x100000u)
            ;
        st = rd(c->avcvld, 0x2c8);
        if (n == 0x100000u && !(st & 0x800u))
            return -1;
    }
    (void)hw_u(c, 32);
    return 0;
}

/* The slice header up to the reference counts, in parseSliceHeaderHW's order
 * (before its Vdec_Drv_setDecPicInfo call, 0x228ea); the rest comes later. */
static void hw_slice_head(h264_ctx_t *c, const h264_sps_t *sps, const h264_pps_t *pps,
                          const h264_slice_t *sl, int *bad)
{
    int st = sl->slice_type % 5;

    expect(bad, hw_ue(c), (uint32_t)sl->first_mb_in_slice);
    expect(bad, hw_ue(c), (uint32_t)sl->slice_type);
    expect(bad, hw_ue(c), (uint32_t)sl->pps_id);
    if (sps->separate_colour_plane_flag)
        (void)hw_u(c, 2);
    expect(bad, hw_u(c, sps->log2_max_frame_num_minus4 + 4), (uint32_t)sl->frame_num);
    if (!sps->frame_mbs_only_flag) {
        expect(bad, hw_u(c, 1), (uint32_t)sl->field_pic_flag);
        if (sl->field_pic_flag)
            expect(bad, hw_u(c, 1), (uint32_t)sl->bottom_field_flag);
    }
    if (sl->is_idr)
        expect(bad, hw_ue(c), (uint32_t)sl->idr_pic_id);
    if (sps->pic_order_cnt_type == 0) {
        expect(bad, hw_u(c, sps->log2_max_pic_order_cnt_lsb_minus4 + 4),
               (uint32_t)sl->pic_order_cnt_lsb);
        if (pps->bottom_field_pic_order_in_frame_present_flag && !sl->field_pic_flag)
            expect(bad, (uint32_t)hw_se(c), (uint32_t)sl->delta_pic_order_cnt_bottom);
    } else if (sps->pic_order_cnt_type == 1 && !sps->delta_pic_order_always_zero_flag) {
        expect(bad, (uint32_t)hw_se(c), (uint32_t)sl->delta_pic_order_cnt[0]);
        if (pps->bottom_field_pic_order_in_frame_present_flag && !sl->field_pic_flag)
            expect(bad, (uint32_t)hw_se(c), (uint32_t)sl->delta_pic_order_cnt[1]);
    }
    if (pps->redundant_pic_cnt_present_flag)
        expect(bad, hw_ue(c), (uint32_t)sl->redundant_pic_cnt);
    if (st == 1)
        expect(bad, hw_u(c, 1), (uint32_t)sl->direct_spatial_mv_pred_flag);
    if (st == 0 || st == 1 || st == 3) {
        expect(bad, hw_u(c, 1), (uint32_t)sl->num_ref_idx_active_override_flag);
        if (sl->num_ref_idx_active_override_flag) {
            (void)hw_ue(c);
            if (st == 1)
                (void)hw_ue(c);
        }
    }
}

/* The rest of the header after the decoder parsed the list modification and
 * the weight table itself (parseSliceHeaderHW after 0x228f0): reference
 * marking, CABAC init, QP and deblocking.  The reader then sits on the slice data. */
static void hw_slice_tail(h264_ctx_t *c, const h264_pps_t *pps, const h264_slice_t *sl,
                          int *bad)
{
    int st = sl->slice_type % 5;
    int i;

    if (sl->nal_ref_idc) {
        if (sl->is_idr) {
            expect(bad, hw_u(c, 1), (uint32_t)sl->no_output_of_prior_pics_flag);
            expect(bad, hw_u(c, 1), (uint32_t)sl->long_term_reference_flag);
        } else {
            expect(bad, hw_u(c, 1), (uint32_t)sl->adaptive_ref_pic_marking_mode_flag);
            if (sl->adaptive_ref_pic_marking_mode_flag) {
                for (i = 0; i < sl->num_mmco; i++) {
                    int op = sl->mmco_op[i];
                    expect(bad, hw_ue(c), (uint32_t)op);
                    if (op == 1 || op == 2 || op == 3 || op == 4 || op == 6)
                        expect(bad, hw_ue(c), (uint32_t)sl->mmco_arg0[i]);
                    if (op == 3)
                        expect(bad, hw_ue(c), (uint32_t)sl->mmco_arg1[i]);
                }
                expect(bad, hw_ue(c), 0);
            }
        }
    }
    if (pps->entropy_coding_mode_flag && st != 2 && st != 4)
        expect(bad, hw_ue(c), (uint32_t)sl->cabac_init_idc);
    expect(bad, (uint32_t)hw_se(c), (uint32_t)sl->slice_qp_delta);
    if (st == 3 || st == 4) {
        if (st == 3)
            (void)hw_u(c, 1);
        (void)hw_se(c);
    }
    if (pps->deblocking_filter_control_present_flag) {
        expect(bad, hw_ue(c), (uint32_t)sl->disable_deblocking_filter_idc);
        if (sl->disable_deblocking_filter_idc != 1) {
            expect(bad, (uint32_t)hw_se(c), (uint32_t)sl->slice_alpha_c0_offset_div2);
            expect(bad, (uint32_t)hw_se(c), (uint32_t)sl->slice_beta_offset_div2);
        }
    }
}

static void write_tables32(volatile uint32_t *base, uint32_t off, uint32_t v)
{
    int i;
    for (i = 0; i < 32; i++)
        wr(base, off + (uint32_t)i * 4, v);
}

static void write_tables64(volatile uint32_t *base, uint32_t off, uint32_t v)
{
    int i;
    for (i = 0; i < 64; i++)
        wr(base, off + (uint32_t)i * 4, v);
}

static int wrap_picnum(int frame_num, int curr_frame_num, int max_fn)
{
    int v = frame_num;
    if (frame_num > curr_frame_num)
        v -= max_fn;
    return v;
}

static void write_set_pref_ref(h264_ctx_t *c, const h264_ref_t *r, int idx,
                               int picnum)
{
    uint32_t slot_v = (r->slot_index & 0xffu) << 23;

    wr(c->mc, 0x3dc + (uint32_t)idx * 4, r->fb_pa);
    if (r->is_long_term) {
        wr(c->avcvld, 0xa8 + (uint32_t)idx * 4,
           ((uint32_t)r->long_term_idx & 0x7ffffu) | 0x80000u);
        wr(c->avcmv, 0x0 + (uint32_t)idx * 8, slot_v | 0x300000u);
        wr(c->avcmv, 0x4 + (uint32_t)idx * 8, slot_v | 0x700000u);
    } else {
        wr(c->avcvld, 0xa8 + (uint32_t)idx * 4,
           (uint32_t)picnum & 0x7ffffu);
        wr(c->avcmv, 0x0 + (uint32_t)idx * 8, slot_v | 0x200000u);
        wr(c->avcmv, 0x4 + (uint32_t)idx * 8, slot_v | 0x600000u);
    }
}

static void write_set_bref_ref(h264_ctx_t *c, const h264_ref_t *r0,
                               const h264_ref_t *r1, int idx,
                               int picnum0, int picnum1)
{
    uint32_t sv0 = (r0->slot_index & 0xffu) << 23;
    uint32_t sv1 = (r1->slot_index & 0xffu) << 23;
    uint32_t p0 = (uint32_t)r0->poc & 0x3ffffu;
    uint32_t p1 = (uint32_t)r1->poc & 0x3ffffu;
    uint32_t f0, f1;
    uint32_t sm = r1->smallbuf_mva >> 4;

    if (r0->is_long_term)
        f0 = ((uint32_t)r0->long_term_idx & 0x7ffffu) | 0x80000u;
    else
        f0 = (uint32_t)picnum0 & 0x7ffffu;
    if (r1->is_long_term)
        f1 = ((uint32_t)r1->long_term_idx & 0x7ffffu) | 0x80000u;
    else
        f1 = (uint32_t)picnum1 & 0x7ffffu;
    if (r0->is_long_term)
        p0 = 0x100000u;
    if (r1->is_long_term)
        p1 = 0x100000u;

    wr(c->avcmv, 0x220, rd(c->avcmv, 0x220) | 0x20u);
    wr(c->mc, 0x45c + (uint32_t)idx * 4, r0->fb_pa);
    wr(c->avcvld, 0x128 + (uint32_t)idx * 4, f0);
    wr(c->avcmv, 0x80 + (uint32_t)idx * 8, sv0 | p0 | 0x200000u);
    wr(c->avcmv, 0x84 + (uint32_t)idx * 8, sv0 | p0 | 0x600000u);
    wr(c->mc, 0x4dc + (uint32_t)idx * 4, r1->fb_pa);
    wr(c->avcvld, 0x1a8 + (uint32_t)idx * 4, f1);
    wr(c->avcmv, 0x100 + (uint32_t)idx * 8, sv1 | p1 | 0x200000u);
    wr(c->avcmv, 0x104 + (uint32_t)idx * 8, sv1 | p1 | 0x600000u);
    wr(c->avcmv, 0x180 + (uint32_t)idx * 8, sm);
    wr(c->avcmv, 0x184 + (uint32_t)idx * 8, sm + 2);
    /* H264_HAL_SetBRefPicListReg (0x1dfde) reads two entries back at a 4-byte
     * stride to compare the lists; the result is ours already, only the reads stay. */
    (void)rd(c->avcmv, 0x80 + (uint32_t)idx * 4);
    (void)rd(c->avcmv, 0x100 + (uint32_t)idx * 4);
}

static int b_list_cmp(const h264_ref_t *a, const h264_ref_t *b,
                      int cur_poc, int list1)
{
    int ah, bh;
    if (a->is_long_term != b->is_long_term)
        return a->is_long_term ? 1 : -1;
    if (a->is_long_term)
        return a->long_term_idx < b->long_term_idx ? -1 :
               (a->long_term_idx > b->long_term_idx ? 1 : 0);
    ah = a->poc > cur_poc;
    bh = b->poc > cur_poc;
    if (!list1) {
        if (ah != bh)
            return ah ? 1 : -1;
        if (a->poc == b->poc)
            return 0;
        if (!ah)
            return a->poc > b->poc ? -1 : 1;
        return a->poc < b->poc ? -1 : 1;
    }
    if (ah != bh)
        return ah ? -1 : 1;
    if (a->poc == b->poc)
        return 0;
    if (ah)
        return a->poc < b->poc ? -1 : 1;
    return a->poc > b->poc ? -1 : 1;
}

static void sort_refs_by_picnum(h264_ref_t **arr, int n, int curr_fn,
                                int max_fn)
{
    int i, j;
    for (i = 1; i < n; i++) {
        h264_ref_t *key = arr[i];
        int kp = key->is_long_term ? key->long_term_idx :
                 wrap_picnum(key->frame_num, curr_fn, max_fn);
        j = i - 1;
        while (j >= 0) {
            h264_ref_t *a = arr[j];
            int ap = a->is_long_term ? a->long_term_idx :
                     wrap_picnum(a->frame_num, curr_fn, max_fn);
            int before;
            if (a->is_long_term != key->is_long_term)
                before = a->is_long_term; /* short-term comes first */
            else if (a->is_long_term)
                before = ap > kp;         /* long-term ascending */
            else
                before = ap < kp;         /* short-term descending */
            if (!before)
                break;
            arr[j + 1] = arr[j];
            j--;
        }
        arr[j + 1] = key;
    }
}

static void sort_refs_by_poc(h264_ref_t **arr, int n, int cur_poc, int list1)
{
    int i, j;
    for (i = 1; i < n; i++) {
        h264_ref_t *key = arr[i];
        j = i - 1;
        while (j >= 0 && b_list_cmp(arr[j], key, cur_poc, list1) > 0) {
            arr[j + 1] = arr[j];
            j--;
        }
        arr[j + 1] = key;
    }
}

static void write_b1_swap(h264_ctx_t *c)
{
    swap_reg(c->mc, 0x4dc, 0x4e0);
    swap_reg(c->avcvld, 0x1a8, 0x1ac);
    swap_reg(c->avcmv, 0x100, 0x108);
    swap_reg(c->avcmv, 0x104, 0x10c);
    swap_reg(c->avcmv, 0x180, 0x188);
    swap_reg(c->avcmv, 0x184, 0x18c);
}

/* The lock request the stock driver sends: handle, size, driver type and the
 * 1000 ms timeout field, which the kernel only uses for the encoder types
 * (D1.c:952-975) but which other blobs see in the same structure. */
static void fill_lock(VAL_HW_LOCK_T *l, h264_ctx_t *c)
{
    memset(l, 0, sizeof(*l));
    l->pvHandle = c->dummy200.va;
    l->u4HandleSize = 200;
    l->u4TimeoutMs = 1000;
    l->eDriverType = VAL_DRIVER_TYPE_H264_DEC;
}

static int hw_lock(h264_ctx_t *c)
{
    VAL_HW_LOCK_T l;
    fill_lock(&l, c);
    return ioctl(c->vfd_val, VCODEC_LOCKHW, &l);
}

static int hw_wait(h264_ctx_t *c)
{
    VAL_ISR_T s;
    memset(&s, 0, sizeof(s));
    s.pvHandle = c->dummy200.va;
    s.u4HandleSize = 200;
    s.eDriverType = VAL_DRIVER_TYPE_H264_DEC;
    s.u4TimeoutMs = 200;
    return ioctl(c->vfd_val, VCODEC_WAITISR, &s);
}

static int hw_unlock(h264_ctx_t *c)
{
    VAL_HW_LOCK_T l;
    hw_stop_if_active(c);
    fill_lock(&l, c);
    return ioctl(c->vfd_val, VCODEC_UNLOCKHW, &l);
}

/* After every lock the stock driver puts the decoder's seven M4U ports in
 * virtual mode (eVideoSetParam from H264_HAL_HWLock 0x1f7d6): the buffers'
 * addresses are MVAs, which the ports would otherwise send to memory as they
 * are.  A failure is logged there and ignored; here it is ignored. */
static void hw_config_m4u(h264_ctx_t *c)
{
    unsigned char ports[VDEC_M4U_PORT_ARRAY_LEN];
    int i;

    if (c->m4u_fd < 0)
        return;
    memset(ports, 0, sizeof(ports));
    for (i = 0; i < VDEC_M4U_PORT_COUNT; i++)
        ports[VDEC_M4U_PORT_FIRST + i] = VDEC_M4U_PORT_ATTR;
    (void)ioctl(c->m4u_fd, VDEC_M4U_T_CONFIG_PORT_ARRAY, ports);
}

/* What H264_HAL_WaitISR's command list does after the interrupt, done or
 * timed out (0x1f8b6-0x1f946): stop a busy decoder, restore the two MISC
 * words the reset set and set VDEC_SYS bit 0 again. */
static void hw_after_isr(h264_ctx_t *c)
{
    hw_stop_if_active(c);
    wr(c->misc, 0xc8, 0xf7);
    wr(c->misc, 0xcc, 0x53220180);
    wr(c->sys, 0, (rd(c->sys, 0) & ~1u) | 1u);
}

static int is_i_slice(const h264_slice_t *sl)
{
    int st = sl->slice_type % 5;
    return st == 2 || st == 4;
}

static int choose_free_slot(h264_ctx_t *c)
{
    int n = c->dpb_size + 1;
    int i;
    if (n > N_SMALL_BUF)
        n = N_SMALL_BUF;
    for (i = 0; i < n; i++)
        if (!c->slot_live[i])
            return i;
    for (i = 1; i < n; i++) {
        if (c->slot_poc[i] < c->slot_poc[0] ||
            (c->slot_poc[i] == c->slot_poc[0] &&
             c->slot_seq[i] < c->slot_seq[0]))
            return i;
    }
    return 0;
}

static int h264_parse_slice_nal(h264_ctx_t *c, const uint8_t *nal, size_t len,
                           int nal_ref_idc, int nal_type, h264_slice_t *sl)
{
    uint8_t *rbsp = NULL;
    size_t rlen = 0;
    int rc;
    if (len < 2 || !c->have_sps || !c->have_pps)
        return -1;
    if (h264_unescape_rbsp(nal + 1, len - 1, &rbsp, &rlen) != 0)
        return -1;
    rc = h264_parse_slice_rbsp(rbsp, rlen, &c->sps, &c->pps,
                               nal_ref_idc, nal_type, sl);
    free(rbsp);
    return rc;
}

void h264_pic_clear(h264_pending_t *p)
{
    free(p->vcl);
    memset(p, 0, sizeof(*p));
}

int h264_pic_start(h264_ctx_t *c, const uint8_t *nal, size_t len, int nal_ref_idc,
                   int nal_type, uint32_t fb_pa)
{
    h264_slice_t sl;
    int poc;
    if (h264_parse_slice_nal(c, nal, len, nal_ref_idc, nal_type, &sl) != 0)
        return -1;
    poc = compute_poc(c, &c->sps, &sl);
    h264_pic_clear(&c->pending);
    c->pending.sps = c->sps;
    c->pending.pps = c->pps;
    c->pending.sl = sl;
    c->pending.fb_pa = fb_pa;
    c->pending.poc = poc;
    c->has_pending = 1;
    return 0;
}

int h264_pic_flush(h264_ctx_t *c)
{
    h264_pending_t *p = &c->pending;
    const h264_sps_t *sps = &p->sps;
    const h264_pps_t *pps = &p->pps;
    const h264_slice_t *sl = &p->sl;
    uint32_t fb_pa = p->fb_pa;
    uint32_t luma = luma_size_of(sps);
    uint32_t width_px = (uint32_t)sps->width_mbs * 16;
    uint32_t height_px = (uint32_t)sps->height_map_units * 16;
    uint32_t small_mva;
    uint32_t extra_fb;
    int i, slot, non_i = !is_i_slice(sl);
    int is_b = (sl->slice_type % 5) == 1;
    int nrefs = c->nrefs;
    int max_fn = 1 << (sps->log2_max_frame_num_minus4 + 4);
    h264_ref_t *pref[16], *pb0[16], *pb1[16];
    int weighted_table;
    int bad;

    if (nrefs > 16)
        nrefs = 16;
    if (p->len + 5 > c->work0.len)
        return -1;
    slot = choose_free_slot(c);
    small_mva = c->small[slot].mva;
    extra_fb = c->have_prev_fb ? c->prev_fb_pa : fb_pa;

    for (i = 0; i < nrefs; i++) {
        pref[i] = &c->refs[i];
        pb0[i] = &c->refs[i];
        pb1[i] = &c->refs[i];
    }
    sort_refs_by_picnum(pref, nrefs, sl->frame_num, max_fn);
    sort_refs_by_poc(pb0, nrefs, p->poc, 0);
    sort_refs_by_poc(pb1, nrefs, p->poc, 1);
    if (!is_b) {
        for (i = 0; i < nrefs; i++)
            pb1[i] = pb0[i];
    }

    /*
     * The hardware reads the slice out of the work buffer: the VCL NAL units
     * exactly as they arrived, followed by an access unit delimiter that ends
     * the picture (SPEC.md 7.6).  The bytes after it are left as they were,
     * which is what the stock driver's buffer tail looks like too.
     */
    memcpy(c->work0.va, p->vcl, p->len);
    {
        static const uint8_t aud[5] = { 0, 0, 0, 1, 9 };
        memcpy((uint8_t *)c->work0.va + p->len, aud, 5);
    }

    /* The decoder may not be programmed without the hardware lock (D1.c:812),
     * so the reset, the bit reader and everything below happen under it.  The
     * order is the stock driver's (SPEC.md 7.7.1): ports, cache, reset and
     * reader (five tries), start code, then the header through the reader. */
    if (hw_lock(c) < 0)
        return -1;
    hw_config_m4u(c);
    vdec_ion_flush_all(c->ion_fd);
    for (i = 0;; i++) {
        write_hw_reset(c);
        if (write_barrel_shifter(c, c->work0.mva, (uint32_t)p->len))
            break;
        if (i == 4) {
            hw_unlock(c);
            return -1;
        }
    }
    bad = 0;
    if (hw_find_start_code(c) != 0) {
        __android_log_print(5, "mtkoss-vdec", "start code search timed out");
        bad = -1;
    } else {
        hw_slice_head(c, sps, pps, sl, &bad);
    }
    if (bad < 0) {
        hw_unlock(c);
        return -1;
    }

    /* H264_HAL_InitPRefList (0x1d23a): the list engine clears its own start bit. */
    wr(c->mc, 0x564, 0);
    wr(c->avcvld, 0x228, 1);
    for (i = 0; i < 100000 && (rd(c->avcvld, 0x228) & 1u); i++)
        ;
    wr(c->avcvld, 0xa0, 1u << (sps->log2_max_frame_num_minus4 + 4));
    wr(c->avcvld, 0xa4, (uint32_t)sl->frame_num);

    /* The reference sets: the picture buffer the hardware writes, one small
     * buffer per reference slot, then the P and B lists the hardware is given
     * instead of the bitstream's reordering commands (SPEC.md 7.7). */
    write_tables32(c->mc, 0x3dc, extra_fb);
    write_tables32(c->avcmv, 0x180, small_mva >> 4);

    for (i = 0; i < nrefs; i++) {
        int pn = wrap_picnum(pref[i]->frame_num, sl->frame_num, max_fn);
        write_set_pref_ref(c, pref[i], i, pn);
    }

    wr(c->avcmv, 0x204, (uint32_t)p->poc & 0x3ffff);
    wr(c->avcmv, 0x208, (uint32_t)p->poc & 0x3ffff);
    wr(c->avcmv, 0x200, (uint32_t)p->poc & 0x3ffff);

    wr(c->mc, 0x568, 0);
    wr(c->mc, 0x56c, 0);
    write_tables64(c->mc, 0x45c, extra_fb);
    for (i = 0; i < nrefs; i++) {
        int pn0 = wrap_picnum(pb0[i]->frame_num, sl->frame_num, max_fn);
        int pn1 = wrap_picnum(pb1[i]->frame_num, sl->frame_num, max_fn);
        write_set_bref_ref(c, pb0[i], pb1[i], i, pn0, pn1);
    }
    if (!is_b && nrefs >= 2)
        write_b1_swap(c);

    /* The sequence and slice parameters, one register each (SPEC.md 7.7). */
    wr(c->avcvld, 0x88, sps_avcvld88(sps));
    wr(c->vldtop, 0x68, ((uint32_t)(sps->height_map_units - 1) << 16) |
                       (uint32_t)(sps->width_mbs - 1));
    wr(c->avcvld, 0x90, pps_avcvld90(pps));
    wr(c->avcvld, 0x94, pps_avcvld94(pps));
    wr(c->avcvld, 0x8c, (rd(c->avcvld, 0x8c) & 0xfffe0000u) |
                        ((uint32_t)sl->first_mb_in_slice & 0x1fffu));
    wr(c->avcvld, 0x98, slice_avcvld98(c, sl));
    if (non_i)
        hw_run_parser(c, 0x22c);

    weighted_table = (pps->weighted_pred_flag &&
                      (sl->slice_type % 5 == 0 || sl->slice_type % 5 == 3)) ||
                     (pps->weighted_bipred_idc == 1 &&
                      sl->slice_type % 5 == 1);
    if (weighted_table) {
        /* The stock code writes the MISC word, bit 0 cleared, to AVCVLD+0xf0 (0x1cdea). */
        uint32_t f0 = rd(c->misc, 0xf0) | 1u;
        wr(c->misc, 0xf0, f0);
        hw_run_parser(c, 0x230);
        wr(c->avcvld, 0xf0, f0 & ~1u);
    }
    hw_slice_tail(c, pps, sl, &bad);
    if (bad < 0) {
        hw_unlock(c);
        return -1;
    }

    wr(c->avcmv, 0x220, rd(c->avcmv, 0x220) | 0x20);
    wr(c->mc, 0x90, 4);
    wr(c->vldtop, 0x58, 0xffffffff);
    /* Where the decoded picture goes: luma at the buffer's base, chroma past
     * the luma plane, and the picture's geometry in macroblocks (SPEC.md 7.7). */
    wr(c->mc, 0x208, width_px);
    wr(c->mc, 0x20c, height_px);
    wr(c->misc, 0x4, 0x10);
    wr(c->vldtop, 0x70, (height_px << 16) | width_px);
    (void)rd(c->vld, 0x120); /* only logged by H264_HAL_DecStart (0x1e8c8) */
    wr(c->avcvld, 0x280, 0xbfdfb0f7);
    wr(c->mc, 0x220, 1);
    wr(c->mc, 0x224, fb_pa >> 9);
    wr(c->mc, 0x228, (fb_pa + luma) >> 8);
    wr(c->mc, 0x250, 1);
    wr(c->mc, 0x238, 3);
    wr(c->mc, 0x260, (uint32_t)(sps->width_mbs - 1));
    wr(c->mc, 0x264, (uint32_t)(sps->height_map_units - 1));
    wr(c->mc, 0x22c, (uint32_t)sps->width_mbs);
    wr(c->mc, 0x850, (fb_pa + (3u * luma) / 2u) >> 4);
    wr(c->mc, 0x854, fb_pa >> 4);
    wr(c->mc, 0x858, 1);
    wr(c->mc, 0x5e4, 0x20000);
    wr(c->mc, 0x560, fb_pa);
    wr(c->mc, 0x55c, luma);
    wr(c->mc, 0x980, (uint32_t)sps->width_mbs);
    wr(c->avcvld, 0x2c8, 0xf9040039);
    wr(c->avcmv, 0x20c, small_mva >> 4);
    wr(c->avcvld, 0x9c, slice_avcvld9c(sl));
    /* CABAC: start the engine's initialisation and wait for AVCVLD+0x25c bit 25
     * to clear; the wait runs for CAVLC too (H264_HAL_DecStart 0x1ebc0). */
    if (pps->entropy_coding_mode_flag)
        wr(c->avcvld, 0x234, 1);
    for (i = 0; i < 100000 && (rd(c->avcvld, 0x25c) & (1u << 25)); i++)
        ;
    wr(c->mc, 0x5e4, rd(c->mc, 0x5e4) | 0x1000);
    wr(c->mc, 0x768, (rd(c->mc, 0x768) & ~7u) | 4);
    wr(c->misc, 0xf0, rd(c->misc, 0xf0) | 1);
    wr(c->vldtop, 0x6c, (uint32_t)sps->width_mbs *
                        (uint32_t)sps->height_map_units);
    wr(c->vldtop, 0x50, 0xffffffff);
    wr(c->mc, 0xa20, c->buf61k.mva);
    wr(c->mc, 0xa24, c->buf122k.mva);
    wr(c->avcvld, 0x2d0, 0x103);
    wr(c->avcvld, 0x2d4, 0xc210);
    (void)rd(c->avcvld, 0); /* a logged peek (0x1ed84) */
    wr(c->misc, 0x28, rd(c->misc, 0x28) | 1);
    wr(c->misc, 0x3c, fb_pa);
    wr(c->misc, 0x40, fb_pa + (3u * luma) / 2u);
    wr(c->misc, 0x54, c->small_min_mva);
    wr(c->misc, 0x58, c->small_max_mva + c->small_size);
    /* Start the picture and wait for the interrupt; anything the decoder left
     * set in the status word is cleared before the lock is released. */
    wr(c->avcvld, 0x84, 0xae80e007);
    wr(c->avcvld, 0x238, 1);

    if (hw_wait(c) < 0) {
        /* No interrupt: stop the decoder and release the lock, or the next
         * picture locks twice and hangs. */
        hw_after_isr(c);
        hw_unlock(c);
        return -1;
    }
    hw_after_isr(c);
    if (hw_unlock(c) < 0)
        return -1;

    c->slot_live[slot] = 1;
    c->slot_poc[slot] = p->poc;
    c->slot_seq[slot] = c->next_seq++;

    if (sl->is_idr)
        c->nrefs = 0;
    if (sl->nal_ref_idc != 0) {
        int max_refs = sps->max_num_ref_frames;
        int out = 0;
        if (max_refs < 1)
            max_refs = 1;
        if (max_refs > 16)
            max_refs = 16;
        if (!sl->is_idr && sl->adaptive_ref_pic_marking_mode_flag) {
            for (i = 0; i < sl->num_mmco && i < 64; i++) {
                if (sl->mmco_op[i] == 1) {
                    int target = sl->frame_num - (sl->mmco_arg0[i] + 1);
                    int j;
                    out = 0;
                    for (j = 0; j < c->nrefs; j++) {
                        int pn = wrap_picnum(c->refs[j].frame_num,
                                             sl->frame_num, max_fn);
                        if (pn != target)
                            c->refs[out++] = c->refs[j];
                    }
                    c->nrefs = out;
                }
            }
        }
        if (c->nrefs < 16)
            c->nrefs++;
        for (i = c->nrefs - 1; i > 0; i--)
            c->refs[i] = c->refs[i - 1];
        c->refs[0].fb_pa = fb_pa;
        c->refs[0].luma_size = luma;
        c->refs[0].smallbuf_mva = small_mva;
        c->refs[0].slot_index = (uint32_t)slot;
        c->refs[0].frame_num = sl->frame_num;
        c->refs[0].poc = p->poc;
        c->refs[0].is_long_term =
            (sl->is_idr && sl->long_term_reference_flag) ? 1 : 0;
        c->refs[0].long_term_idx = 0;
        while (c->nrefs > max_refs) {
            int drop = -1;
            for (i = c->nrefs - 1; i >= 0; i--) {
                if (!c->refs[i].is_long_term) {
                    drop = i;
                    break;
                }
            }
            if (drop < 0)
                drop = c->nrefs - 1;
            for (i = drop; i < c->nrefs - 1; i++)
                c->refs[i] = c->refs[i + 1];
            c->nrefs--;
        }
    }

    {
        int nslots = c->dpb_size + 1;
        if (nslots > N_SMALL_BUF)
            nslots = N_SMALL_BUF;
        if (sl->is_idr) {
            for (i = 0; i < nslots; i++)
                if (i != slot)
                    c->slot_live[i] = 0;
        } else {
            int all_live = 1, best = -1;
            for (i = 0; i < nslots; i++)
                if (!c->slot_live[i])
                    all_live = 0;
            if (all_live) {
                for (i = 0; i < nslots; i++) {
                    int j, is_ref = 0;
                    if (!c->slot_live[i])
                        continue;
                    for (j = 0; j < c->nrefs; j++) {
                        if (c->refs[j].slot_index == (uint32_t)i) {
                            is_ref = 1;
                            break;
                        }
                    }
                    if (is_ref)
                        continue;
                    if (best < 0 || c->slot_poc[i] < c->slot_poc[best] ||
                        (c->slot_poc[i] == c->slot_poc[best] &&
                         c->slot_seq[i] < c->slot_seq[best]))
                        best = i;
                }
                if (best < 0) {
                    for (i = 0; i < nslots; i++) {
                        if (!c->slot_live[i])
                            continue;
                        if (c->slot_poc[i] < c->slot_poc[best] ||
                            (c->slot_poc[i] == c->slot_poc[best] &&
                             c->slot_seq[i] < c->slot_seq[best]))
                            best = i;
                    }
                }
                if (best >= 0)
                    c->slot_live[best] = 0;
            }
        }
    }
    c->prev_fb_pa = fb_pa;
    c->have_prev_fb = 1;

    c->pic_index++;
    return 0;
}