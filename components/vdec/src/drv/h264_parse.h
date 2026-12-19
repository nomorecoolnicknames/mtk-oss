/* SPDX-License-Identifier: Apache-2.0 */
/*
 * The H.264 parameter sets and slice header, as the decoder driver needs them.
 *
 * The parser reads the syntax the register program depends on and nothing
 * else: the macroblock payload stays in the bitstream for the hardware.  Every
 * field here has a consumer in h264_drv.c (a register, an allocation size or a
 * decision about the picture buffer); see SPEC.md section 7 for the mapping.
 *
 * The structures are ours, not an interface to another binary.
 */
#ifndef MTKOSS_H264_PARSE_H
#define MTKOSS_H264_PARSE_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    int profile_idc;
    int level_idc;
    int sps_id;
    int chroma_format_idc;
    int separate_colour_plane_flag;
    int bit_depth_luma_minus8;
    int bit_depth_chroma_minus8;
    int log2_max_frame_num_minus4;
    int pic_order_cnt_type;
    int log2_max_pic_order_cnt_lsb_minus4;
    int delta_pic_order_always_zero_flag;
    int offset_for_non_ref_pic;
    int offset_for_top_to_bottom_field;
    int num_ref_frames_in_pic_order_cnt_cycle;
    int offset_for_ref_frame[256];
    int max_num_ref_frames;
    int gaps_in_frame_num_value_allowed_flag;
    int width_mbs;
    int height_map_units;
    int frame_mbs_only_flag;
    int mb_adaptive_frame_field_flag;
    int direct_8x8_inference_flag;
    int frame_cropping_flag;
    int crop_left;
    int crop_right;
    int crop_top;
    int crop_bottom;
    int vui_parameters_present_flag;
    int bitstream_restriction_flag;
    int max_num_reorder_frames;
    int max_dec_frame_buffering;
} h264_sps_t;

typedef struct {
    int pps_id;
    int sps_id;
    int entropy_coding_mode_flag;
    int bottom_field_pic_order_in_frame_present_flag;
    int num_ref_idx_l0_default_active_minus1;
    int num_ref_idx_l1_default_active_minus1;
    int weighted_pred_flag;
    int weighted_bipred_idc;
    int pic_init_qp_minus26;
    int pic_init_qs_minus26;
    int chroma_qp_index_offset;
    int deblocking_filter_control_present_flag;
    int constrained_intra_pred_flag;
    int redundant_pic_cnt_present_flag;
    int transform_8x8_mode_flag;
    int second_chroma_qp_index_offset;
} h264_pps_t;

typedef struct {
    int first_mb_in_slice;
    int slice_type;
    int pps_id;
    int frame_num;
    int field_pic_flag;
    int bottom_field_flag;
    int idr_pic_id;
    int pic_order_cnt_lsb;
    int delta_pic_order_cnt_bottom;
    int delta_pic_order_cnt[2];
    int redundant_pic_cnt;
    int direct_spatial_mv_pred_flag;
    int num_ref_idx_active_override_flag;
    int num_ref_idx_l0_active_minus1;
    int num_ref_idx_l1_active_minus1;
    int no_output_of_prior_pics_flag;
    int long_term_reference_flag;
    int adaptive_ref_pic_marking_mode_flag;
    int num_mmco;
    int mmco_op[64];
    int mmco_arg0[64];
    int mmco_arg1[64];
    int cabac_init_idc;
    int slice_qp_delta;
    int disable_deblocking_filter_idc;
    int slice_alpha_c0_offset_div2;
    int slice_beta_offset_div2;
    int nal_ref_idc;
    int nal_unit_type;
    int is_idr;
} h264_slice_t;

int h264_unescape_rbsp(const uint8_t *src, size_t len, uint8_t **out, size_t *out_len);
int h264_parse_sps_rbsp(const uint8_t *buf, size_t len, h264_sps_t *sps);
int h264_parse_pps_rbsp(const uint8_t *buf, size_t len, const h264_sps_t *sps, h264_pps_t *pps);
int h264_parse_slice_rbsp(const uint8_t *buf, size_t len,
                          const h264_sps_t *sps, const h264_pps_t *pps,
                          int nal_ref_idc, int nal_unit_type, h264_slice_t *slice);

#endif /* MTKOSS_H264_PARSE_H */
