// SPDX-License-Identifier: Apache-2.0
/*
 * The H.264 parser: RBSP unescaping, the two parameter sets and the slice
 * header up to the first macroblock.
 *
 * The syntax element order follows ITU-T H.264 clause 7.3; the fields this
 * driver keeps are the ones the register program writes (SPEC.md section 7).
 * Slice header parsing stops where the macroblock layer begins, because the
 * hardware reads the rest itself.
 */
#include "h264_parse.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    const uint8_t *data;
    size_t size_bits;
    size_t pos;
    int err;
} bitreader_t;

static void br_init(bitreader_t *b, const uint8_t *data, size_t len)
{
    b->data = data;
    b->size_bits = len * 8;
    b->pos = 0;
    b->err = 0;
}

static uint32_t br_bits(bitreader_t *b, int n)
{
    uint32_t v = 0;
    int i;
    if (n < 0 || n > 32) {
        b->err = 1;
        return 0;
    }
    for (i = 0; i < n; i++) {
        uint32_t bit;
        if (b->pos >= b->size_bits) {
            b->err = 1;
            return v << (n - i);
        }
        bit = (b->data[b->pos >> 3] >> (7 - (b->pos & 7))) & 1;
        b->pos++;
        v = (v << 1) | bit;
    }
    return v;
}

static uint32_t br_ue(bitreader_t *b)
{
    int zeros = 0;
    uint32_t rest;
    while (b->pos < b->size_bits) {
        if (br_bits(b, 1))
            break;
        zeros++;
        if (zeros > 31) {
            b->err = 1;
            return 0;
        }
    }
    if (zeros == 0)
        return 0;
    rest = br_bits(b, zeros);
    if (b->err)
        return 0;
    return ((uint32_t)1 << zeros) - 1 + rest;
}

static int32_t br_se(bitreader_t *b)
{
    uint32_t v = br_ue(b);
    if (b->err)
        return 0;
    if (v & 1)
        return (int32_t)((v + 1) >> 1);
    return -(int32_t)(v >> 1);
}

static int rbsp_more_data(const bitreader_t *b)
{
    size_t i;
    size_t last_one = (size_t)-1;
    for (i = 0; i < b->size_bits; i++) {
        if ((b->data[i >> 3] >> (7 - (i & 7))) & 1)
            last_one = i;
    }
    if (last_one == (size_t)-1)
        return 0;
    if (b->pos >= last_one)
        return 0;
    for (i = b->pos; i < last_one; i++) {
        if ((b->data[i >> 3] >> (7 - (i & 7))) & 1)
            return 1;
    }
    return 0;
}

int h264_unescape_rbsp(const uint8_t *src, size_t len, uint8_t **out, size_t *out_len)
{
    uint8_t *dst;
    size_t i, n = 0;
    int zeros = 0;

    dst = malloc(len + 1);
    if (!dst)
        return -1;
    for (i = 0; i < len; i++) {
        uint8_t c = src[i];
        if (zeros >= 2 && c == 3) {
            zeros = 0;
            continue;
        }
        dst[n++] = c;
        zeros = (c == 0) ? zeros + 1 : 0;
    }
    dst[n] = 0;
    *out = dst;
    *out_len = n;
    return 0;
}

static void skip_scaling_list(bitreader_t *b, int size)
{
    int last = 8, next = 8;
    int j;
    for (j = 0; j < size; j++) {
        if (next != 0) {
            int delta = br_se(b);
            next = (last + delta + 256) % 256;
        }
        last = (next == 0) ? last : next;
        if (b->err)
            return;
    }
}

static int is_high_profile(int p)
{
    return p == 100 || p == 110 || p == 122 || p == 244 || p == 44 ||
           p == 83 || p == 86 || p == 118 || p == 128 || p == 138 ||
           p == 139 || p == 134;
}

static void skip_hrd_parameters(bitreader_t *b)
{
    int cpb_cnt = (int)br_ue(b);
    int i;
    (void)br_bits(b, 4);
    (void)br_bits(b, 4);
    for (i = 0; i <= cpb_cnt && !b->err; i++) {
        (void)br_ue(b);
        (void)br_ue(b);
        (void)br_bits(b, 1);
    }
    (void)br_bits(b, 5);
    (void)br_bits(b, 5);
    (void)br_bits(b, 5);
    (void)br_bits(b, 5);
}

int h264_parse_sps_rbsp(const uint8_t *buf, size_t len, h264_sps_t *sps)
{
    bitreader_t b;
    int i;

    memset(sps, 0, sizeof(*sps));
    sps->chroma_format_idc = 1;
    br_init(&b, buf, len);
    sps->profile_idc = (int)br_bits(&b, 8);
    (void)br_bits(&b, 8);
    sps->level_idc = (int)br_bits(&b, 8);
    sps->sps_id = (int)br_ue(&b);
    if (is_high_profile(sps->profile_idc)) {
        sps->chroma_format_idc = (int)br_ue(&b);
        if (sps->chroma_format_idc == 3)
            sps->separate_colour_plane_flag = (int)br_bits(&b, 1);
        sps->bit_depth_luma_minus8 = (int)br_ue(&b);
        sps->bit_depth_chroma_minus8 = (int)br_ue(&b);
        (void)br_bits(&b, 1);
        if (br_bits(&b, 1)) {
            int lists = (sps->chroma_format_idc != 3) ? 8 : 12;
            for (i = 0; i < lists && !b.err; i++) {
                if (br_bits(&b, 1))
                    skip_scaling_list(&b, i < 6 ? 16 : 64);
            }
        }
    }
    sps->log2_max_frame_num_minus4 = (int)br_ue(&b);
    sps->pic_order_cnt_type = (int)br_ue(&b);
    if (sps->pic_order_cnt_type == 0) {
        sps->log2_max_pic_order_cnt_lsb_minus4 = (int)br_ue(&b);
    } else if (sps->pic_order_cnt_type == 1) {
        uint32_t cycle;
        sps->delta_pic_order_always_zero_flag = (int)br_bits(&b, 1);
        sps->offset_for_non_ref_pic = br_se(&b);
        sps->offset_for_top_to_bottom_field = br_se(&b);
        cycle = br_ue(&b);
        if (cycle > 256)
            return -1;
        sps->num_ref_frames_in_pic_order_cnt_cycle = (int)cycle;
        for (i = 0; i < (int)cycle && !b.err; i++)
            sps->offset_for_ref_frame[i] = br_se(&b);
    }
    sps->max_num_ref_frames = (int)br_ue(&b);
    sps->gaps_in_frame_num_value_allowed_flag = (int)br_bits(&b, 1);
    sps->width_mbs = (int)br_ue(&b) + 1;
    sps->height_map_units = (int)br_ue(&b) + 1;
    sps->frame_mbs_only_flag = (int)br_bits(&b, 1);
    if (!sps->frame_mbs_only_flag)
        sps->mb_adaptive_frame_field_flag = (int)br_bits(&b, 1);
    sps->direct_8x8_inference_flag = (int)br_bits(&b, 1);
    sps->frame_cropping_flag = (int)br_bits(&b, 1);
    if (sps->frame_cropping_flag) {
        sps->crop_left = (int)br_ue(&b);
        sps->crop_right = (int)br_ue(&b);
        sps->crop_top = (int)br_ue(&b);
        sps->crop_bottom = (int)br_ue(&b);
    }
    /*
     * Everything the decoder needs - the geometry, the reference count, the
     * picture order type - has been read at this point.  The VUI that follows is
     * optional metadata, and a stream whose VUI is truncated or nonsense still
     * decodes: encoders do emit them, and the stock library accepts such a
     * stream too (NOTES.md, the real-stream cases).  So the mandatory part is
     * what decides success, and the two VUI values this driver uses are dropped
     * if the tail does not parse.
     */
    if (b.err)
        return -1;
    sps->vui_parameters_present_flag = (int)br_bits(&b, 1);
    if (sps->vui_parameters_present_flag) {
        if (br_bits(&b, 1)) {
            int ar = (int)br_bits(&b, 8);
            if (ar == 255) {
                (void)br_bits(&b, 16);
                (void)br_bits(&b, 16);
            }
        }
        if (br_bits(&b, 1))
            (void)br_bits(&b, 1);
        if (br_bits(&b, 1)) {
            (void)br_bits(&b, 3);
            (void)br_bits(&b, 1);
            if (br_bits(&b, 1)) {
                (void)br_bits(&b, 8);
                (void)br_bits(&b, 8);
                (void)br_bits(&b, 8);
            }
        }
        if (br_bits(&b, 1)) {
            (void)br_ue(&b);
            (void)br_ue(&b);
        }
        if (br_bits(&b, 1)) {
            (void)br_bits(&b, 32);
            (void)br_bits(&b, 32);
            (void)br_bits(&b, 1);
        }
        {
            int nal_hrd = (int)br_bits(&b, 1);
            int vcl_hrd = (int)br_bits(&b, 1);
            if (nal_hrd)
                skip_hrd_parameters(&b);
            if (vcl_hrd)
                skip_hrd_parameters(&b);
            if (nal_hrd || vcl_hrd)
                (void)br_bits(&b, 1);
        }
        (void)br_bits(&b, 1);
        sps->bitstream_restriction_flag = (int)br_bits(&b, 1);
        if (sps->bitstream_restriction_flag) {
            (void)br_bits(&b, 1);
            (void)br_ue(&b);
            (void)br_ue(&b);
            (void)br_ue(&b);
            (void)br_ue(&b);
            sps->max_num_reorder_frames = (int)br_ue(&b);
            sps->max_dec_frame_buffering = (int)br_ue(&b);
            if (b.err) {
                sps->bitstream_restriction_flag = 0;
                sps->max_num_reorder_frames = 0;
                sps->max_dec_frame_buffering = 0;
            }
        }
    }
    return 0;
}

int h264_parse_pps_rbsp(const uint8_t *buf, size_t len, const h264_sps_t *sps, h264_pps_t *pps)
{
    bitreader_t b;
    int groups;

    memset(pps, 0, sizeof(*pps));
    br_init(&b, buf, len);
    pps->pps_id = (int)br_ue(&b);
    pps->sps_id = (int)br_ue(&b);
    pps->entropy_coding_mode_flag = (int)br_bits(&b, 1);
    pps->bottom_field_pic_order_in_frame_present_flag = (int)br_bits(&b, 1);
    groups = (int)br_ue(&b);
    if (groups != 0)
        return -1;
    pps->num_ref_idx_l0_default_active_minus1 = (int)br_ue(&b);
    pps->num_ref_idx_l1_default_active_minus1 = (int)br_ue(&b);
    pps->weighted_pred_flag = (int)br_bits(&b, 1);
    pps->weighted_bipred_idc = (int)br_bits(&b, 2);
    pps->pic_init_qp_minus26 = br_se(&b);
    pps->pic_init_qs_minus26 = br_se(&b);
    pps->chroma_qp_index_offset = br_se(&b);
    pps->deblocking_filter_control_present_flag = (int)br_bits(&b, 1);
    pps->constrained_intra_pred_flag = (int)br_bits(&b, 1);
    pps->redundant_pic_cnt_present_flag = (int)br_bits(&b, 1);
    if (rbsp_more_data(&b)) {
        pps->transform_8x8_mode_flag = (int)br_bits(&b, 1);
        if (br_bits(&b, 1)) {
            int lists = (sps && sps->chroma_format_idc != 3) ? 6 : 12;
            int i;
            for (i = 0; i < lists && !b.err; i++) {
                if (br_bits(&b, 1))
                    skip_scaling_list(&b, i < 6 ? 16 : 64);
            }
        }
        pps->second_chroma_qp_index_offset = br_se(&b);
    } else {
        pps->second_chroma_qp_index_offset = pps->chroma_qp_index_offset;
    }
    return b.err ? -1 : 0;
}

static void skip_ref_pic_list_modification(bitreader_t *b)
{
    int n;
    if (br_bits(b, 1)) {
        for (n = 0; n < 64; n++) {
            uint32_t idc = br_ue(b);
            if (idc == 3 || b->err)
                break;
            if (idc == 0 || idc == 1)
                (void)br_ue(b);
            else if (idc == 2)
                (void)br_ue(b);
            else
                break;
        }
    }
}

static void parse_pred_weight_table(bitreader_t *b, int has_b, int n0, int n1)
{
    int i, j;
    (void)br_ue(b);
    (void)br_ue(b);
    for (i = 0; i <= n0 && !b->err; i++) {
        if (br_bits(b, 1)) {
            (void)br_se(b);
            (void)br_se(b);
        }
        if (br_bits(b, 1)) {
            for (j = 0; j < 2; j++) {
                (void)br_se(b);
                (void)br_se(b);
            }
        }
    }
    if (has_b) {
        for (i = 0; i <= n1 && !b->err; i++) {
            if (br_bits(b, 1)) {
                (void)br_se(b);
                (void)br_se(b);
            }
            if (br_bits(b, 1)) {
                for (j = 0; j < 2; j++) {
                    (void)br_se(b);
                    (void)br_se(b);
                }
            }
        }
    }
}

static void parse_dec_ref_pic_marking(bitreader_t *b, int idr, h264_slice_t *sl)
{
    int n;
    sl->adaptive_ref_pic_marking_mode_flag = 0;
    sl->num_mmco = 0;
    if (idr) {
        sl->no_output_of_prior_pics_flag = (int)br_bits(b, 1);
        sl->long_term_reference_flag = (int)br_bits(b, 1);
    } else {
        sl->adaptive_ref_pic_marking_mode_flag = (int)br_bits(b, 1);
        if (sl->adaptive_ref_pic_marking_mode_flag) {
            for (n = 0; n < 64; n++) {
                uint32_t op = br_ue(b);
                int idx = sl->num_mmco;
                if (op == 0 || b->err)
                    break;
                sl->mmco_op[idx] = (int)op;
                sl->mmco_arg0[idx] = 0;
                sl->mmco_arg1[idx] = 0;
                if (op == 1 || op == 2)
                    sl->mmco_arg0[idx] = (int)br_ue(b);
                else if (op == 3) {
                    sl->mmco_arg0[idx] = (int)br_ue(b);
                    sl->mmco_arg1[idx] = (int)br_ue(b);
                } else if (op == 4 || op == 6)
                    sl->mmco_arg0[idx] = (int)br_ue(b);
                else {
                    sl->mmco_op[idx] = 0;
                    break;
                }
                sl->num_mmco++;
            }
        }
    }
}

int h264_parse_slice_rbsp(const uint8_t *buf, size_t len,
                          const h264_sps_t *sps, const h264_pps_t *pps,
                          int nal_ref_idc, int nal_unit_type, h264_slice_t *sl)
{
    bitreader_t b;
    int raw_st, st;
    int is_p, is_b, is_i;

    memset(sl, 0, sizeof(*sl));
    sl->nal_ref_idc = nal_ref_idc & 3;
    sl->nal_unit_type = nal_unit_type;
    sl->is_idr = (nal_unit_type == 5);
    br_init(&b, buf, len);
    sl->first_mb_in_slice = (int)br_ue(&b);
    raw_st = (int)br_ue(&b);
    sl->slice_type = raw_st;
    st = raw_st % 5;
    is_p = (st == 0);
    is_b = (st == 1);
    is_i = (st == 2);
    sl->pps_id = (int)br_ue(&b);
    sl->frame_num = (int)br_bits(&b, sps->log2_max_frame_num_minus4 + 4);
    if (!sps->frame_mbs_only_flag) {
        sl->field_pic_flag = (int)br_bits(&b, 1);
        if (sl->field_pic_flag)
            sl->bottom_field_flag = (int)br_bits(&b, 1);
    }
    if (sl->is_idr)
        sl->idr_pic_id = (int)br_ue(&b);
    if (sps->pic_order_cnt_type == 0) {
        int bits = sps->log2_max_pic_order_cnt_lsb_minus4 + 4;
        sl->pic_order_cnt_lsb = (int)br_bits(&b, bits);
        if (pps->bottom_field_pic_order_in_frame_present_flag && !sl->field_pic_flag)
            sl->delta_pic_order_cnt_bottom = br_se(&b);
    } else if (sps->pic_order_cnt_type == 1) {
        if (!sps->delta_pic_order_always_zero_flag)
            sl->delta_pic_order_cnt[0] = br_se(&b);
        if (pps->bottom_field_pic_order_in_frame_present_flag && !sl->field_pic_flag)
            sl->delta_pic_order_cnt[1] = br_se(&b);
    }
    if (is_b)
        sl->direct_spatial_mv_pred_flag = (int)br_bits(&b, 1);
    sl->num_ref_idx_l0_active_minus1 = pps->num_ref_idx_l0_default_active_minus1;
    sl->num_ref_idx_l1_active_minus1 = pps->num_ref_idx_l1_default_active_minus1;
    if (is_p || is_b || st == 3) {
        sl->num_ref_idx_active_override_flag = (int)br_bits(&b, 1);
        if (sl->num_ref_idx_active_override_flag) {
            sl->num_ref_idx_l0_active_minus1 = (int)br_ue(&b);
            if (is_b)
                sl->num_ref_idx_l1_active_minus1 = (int)br_ue(&b);
        }
    }
    if (sl->num_ref_idx_l0_active_minus1 > 31)
        sl->num_ref_idx_l0_active_minus1 = 31;
    if (sl->num_ref_idx_l1_active_minus1 > 31)
        sl->num_ref_idx_l1_active_minus1 = 31;
    if (!is_b)
        sl->num_ref_idx_l1_active_minus1 = 0;
    if (!is_i) {
        skip_ref_pic_list_modification(&b);
        if (is_b)
            skip_ref_pic_list_modification(&b);
    }
    if ((pps->weighted_pred_flag && (is_p || st == 3)) ||
        (pps->weighted_bipred_idc == 1 && is_b))
        parse_pred_weight_table(&b, is_b, sl->num_ref_idx_l0_active_minus1,
                                sl->num_ref_idx_l1_active_minus1);
    if (sl->nal_ref_idc != 0)
        parse_dec_ref_pic_marking(&b, sl->is_idr, sl);
    if (pps->entropy_coding_mode_flag && !is_i)
        sl->cabac_init_idc = (int)br_ue(&b);
    sl->slice_qp_delta = br_se(&b);
    if (st == 3) {
        (void)br_bits(&b, 1);
        (void)br_se(&b);
    } else if (st == 4) {
        (void)br_se(&b);
    }
    if (pps->deblocking_filter_control_present_flag) {
        sl->disable_deblocking_filter_idc = (int)br_ue(&b);
        if (sl->disable_deblocking_filter_idc != 1) {
            sl->slice_alpha_c0_offset_div2 = br_se(&b);
            sl->slice_beta_offset_div2 = br_se(&b);
        }
    }
    return b.err ? -1 : 0;
}
