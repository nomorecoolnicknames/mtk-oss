// SPDX-License-Identifier: Apache-2.0
/*
 * SPS/PPS generation, in software, as the stock driver produces them.
 *
 * The stock libvcodecdrv.so writes the sequence header with its own bit
 * writer (H264_EncodeSPS 0x37635 and callers); no lock, no register traffic
 * (SPEC.md 9).  This file reproduces those bytes field by field.  Every
 * field value below was decoded from the stock driver's output captures;
 * the reference bytes of SPEC.md 9 are reproduced exactly (verified against
 * eight captured configurations before this C version was written, and
 * re-verified by tests/run.sh against the stock driver on every run).
 */
#include "venc_header.h"

#include <string.h>

/* A bit writer, MSB first, with ue(v)/se(v) Exp-Golomb codes and the
 * rbsp_trailing_bits of the H.264 spec (7.3.2.1). */
typedef struct {
    uint8_t *buf;
    size_t cap;
    size_t nbits;
    int overflow;
} bitw_t;

static void bw_init(bitw_t *b, uint8_t *buf, size_t cap)
{
    b->buf = buf;
    b->cap = cap;
    b->nbits = 0;
    b->overflow = 0;
    memset(buf, 0, cap);
}

static void bw_bit(bitw_t *b, unsigned int v)
{
    size_t byte = b->nbits >> 3;
    unsigned int bit = 7u - (unsigned int)(b->nbits & 7u);

    if (byte >= b->cap) {
        b->overflow = 1;
        return;
    }
    if (v & 1u)
        b->buf[byte] |= (uint8_t)(1u << bit);
    b->nbits++;
}

static void bw_u(bitw_t *b, unsigned int n, uint32_t v)
{
    unsigned int i;

    for (i = n; i > 0; i--)
        bw_bit(b, (v >> (i - 1)) & 1u);
}

static void bw_ue(bitw_t *b, uint32_t v)
{
    uint32_t code = v + 1;
    unsigned int n = 0;
    uint32_t t = code;

    while (t > 1) {
        t >>= 1;
        n++;
    }
    bw_u(b, n, 0);
    bw_u(b, n + 1, code);
}

/* se(v): codeNum = 2*v-1 for v>0, -2*v for v<=0.  Only se(0) is used here,
 * whose bits are the same as ue(0). */
static void bw_se(bitw_t *b, int32_t v)
{
    uint32_t code = (v > 0) ? (uint32_t)(2 * v - 1) : (uint32_t)(-2 * v);

    bw_ue(b, code);
}

/* rbsp_trailing_bits: the stop bit and zero padding to the next byte. */
static size_t bw_trailing(bitw_t *b)
{
    bw_bit(b, 1);
    while (b->nbits & 7u)
        bw_bit(b, 0);
    return b->nbits >> 3;
}

/* The profile_idc the stock driver writes for a profile enum value
 * (SPEC.md 9): 66 for enum 1 (baseline), 77 for enum 4 (main), 100 for
 * every other value. */
static unsigned int profile_idc_of(uint32_t profile_enum)
{
    if (profile_enum == 1)
        return 66;
    if (profile_enum == 4)
        return 77;
    return 100;
}

/* Writes one NAL (start code + header byte + RBSP) at buf; returns the
 * total size in bytes, or 0 on overflow. */
static size_t write_nal(uint8_t *buf, size_t cap, uint8_t nal_header,
                        void (*rbsp)(bitw_t *, const venc_header_cfg_t *),
                        const venc_header_cfg_t *cfg)
{
    bitw_t b;

    if (cap < 5)
        return 0;
    buf[0] = 0; buf[1] = 0; buf[2] = 0; buf[3] = 1;
    buf[4] = nal_header;
    bw_init(&b, buf + 5, cap - 5);
    rbsp(&b, cfg);
    if (b.overflow)
        return 0;
    return 5 + bw_trailing(&b);
}

static void sps_rbsp(bitw_t *b, const venc_header_cfg_t *cfg)
{
    unsigned int profile_idc = profile_idc_of(cfg->profile_enum);
    unsigned int w_mbs = (cfg->width + 15u) / 16u;
    unsigned int h_mbs = (cfg->height + 15u) / 16u;
    /* Cropping in both directions: the stock SPS carries
     * frame_crop_right_offset = (w_mbs*16 - width)/2 whenever the width is
     * not a multiple of 16, next to the bottom crop (proven at 200x180:
     * crop_right 4, crop_bottom 6; SPEC.md 9).  The offsets are in chroma
     * samples, hence the /2 for 4:2:0. */
    int crop = (cfg->width % 16u) != 0 || (cfg->height % 16u) != 0;
    int i;

    bw_u(b, 8, profile_idc);
    bw_u(b, 8, 0);                          /* constraint flags */
    bw_u(b, 8, 31);                         /* level_idc: 31 in every captured run */
    bw_ue(b, 0);                            /* seq_parameter_set_id */
    if (profile_idc == 100) {
        /* high-profile fields, inserted after sps_id (SPEC.md 9, sps_p16) */
        bw_ue(b, 1);                        /* chroma_format_idc = 4:2:0 */
        bw_ue(b, 0);                        /* bit_depth_luma_minus8 */
        bw_ue(b, 0);                        /* bit_depth_chroma_minus8 */
        bw_u(b, 1, 0);                      /* qpprime_y_zero_transform_bypass_flag */
        bw_u(b, 1, 0);                      /* seq_scaling_matrix_present_flag */
    }
    bw_ue(b, 12);                           /* log2_max_frame_num_minus4 */
    bw_ue(b, 0);                            /* pic_order_cnt_type */
    bw_ue(b, 12);                           /* log2_max_pic_order_cnt_lsb_minus4 */
    bw_ue(b, 1);                            /* max_num_ref_frames */
    bw_u(b, 1, 0);                          /* gaps_in_frame_num_value_allowed_flag */
    bw_ue(b, w_mbs - 1);                    /* pic_width_in_mbs_minus1 */
    bw_ue(b, h_mbs - 1);                    /* pic_height_in_map_units_minus1 */
    bw_u(b, 1, 1);                          /* frame_mbs_only_flag */
    bw_u(b, 1, 1);                          /* direct_8x8_inference_flag */
    bw_u(b, 1, crop ? 1 : 0);               /* frame_cropping_flag */
    if (crop) {
        bw_ue(b, 0);                        /* frame_crop_left_offset */
        bw_ue(b, (w_mbs * 16u - cfg->width) / 2u);  /* frame_crop_right_offset */
        bw_ue(b, 0);                        /* frame_crop_top_offset */
        bw_ue(b, (h_mbs * 16u - cfg->height) / 2u); /* frame_crop_bottom_offset */
    }
    bw_u(b, 1, 1);                          /* vui_parameters_present_flag */
    /* The VUI the stock driver writes is constant: every presence flag 0
     * except bitstream_restriction_flag (SPEC.md 9). */
    for (i = 0; i < 8; i++)
        bw_u(b, 1, 0);                      /* aspect_ratio .. pic_struct_present */
    bw_u(b, 1, 1);                          /* bitstream_restriction_flag */
    bw_u(b, 1, 1);                          /* motion_vectors_over_pic_boundaries_flag */
    bw_ue(b, 0);                            /* max_bytes_per_pic_denom */
    bw_ue(b, 0);                            /* max_bits_per_mb_denom */
    bw_ue(b, 16);                           /* log2_max_mv_length_horizontal */
    bw_ue(b, 16);                           /* log2_max_mv_length_vertical */
    bw_ue(b, 1);                            /* max_num_reorder_frames */
    bw_ue(b, 2);                            /* max_dec_frame_buffering */
}

static void pps_rbsp(bitw_t *b, const venc_header_cfg_t *cfg)
{
    unsigned int profile_idc = profile_idc_of(cfg->profile_enum);

    bw_ue(b, 0);                            /* pic_parameter_set_id */
    bw_ue(b, 0);                            /* seq_parameter_set_id */
    bw_u(b, 1, profile_idc == 66 ? 0 : 1);  /* entropy_coding_mode_flag: CAVLC
                                               baseline, CABAC otherwise */
    bw_u(b, 1, 0);                          /* bottom_field_pic_order_in_frame_present_flag */
    bw_ue(b, 0);                            /* num_slice_groups_minus1 */
    bw_ue(b, 1);                            /* num_ref_idx_l0_default_active_minus1 */
    bw_ue(b, 1);                            /* num_ref_idx_l1_default_active_minus1 */
    bw_u(b, 1, 0);                          /* weighted_pred_flag */
    bw_u(b, 2, 0);                          /* weighted_bipred_idc */
    bw_se(b, 0);                            /* pic_init_qp_minus26 */
    bw_se(b, 0);                            /* pic_init_qs_minus26 */
    bw_se(b, 0);                            /* chroma_qp_index_offset */
    bw_u(b, 1, 1);                          /* deblocking_filter_control_present_flag */
    bw_u(b, 1, 0);                          /* constrained_intra_pred_flag */
    bw_u(b, 1, 0);                          /* redundant_pic_cnt_present_flag */
    if (profile_idc != 66) {
        /* The stock driver emits the more_rbsp_data() branch of the PPS
         * syntax for every non-baseline profile; decoded from the captured
         * bytes 68 ea 43 cb (SPEC.md 9). */
        bw_u(b, 1, 1);                      /* transform_8x8_mode_flag */
        bw_u(b, 1, 0);                      /* pic_scaling_matrix_present_flag */
        bw_se(b, 0);                        /* second_chroma_qp_index_offset */
    }
}

size_t venc_write_sps(uint8_t *buf, size_t cap, const venc_header_cfg_t *cfg)
{
    return write_nal(buf, cap, 0x67, sps_rbsp, cfg);
}

size_t venc_write_pps(uint8_t *buf, size_t cap, const venc_header_cfg_t *cfg)
{
    return write_nal(buf, cap, 0x68, pps_rbsp, cfg);
}

size_t venc_write_sps_pps(uint8_t *buf, size_t cap, const venc_header_cfg_t *cfg)
{
    size_t n = venc_write_sps(buf, cap, cfg);

    if (n == 0 || n >= cap)
        return 0;
    {
        size_t m = venc_write_pps(buf + n, cap - n, cfg);
        if (m == 0)
            return 0;
        return n + m;
    }
}
