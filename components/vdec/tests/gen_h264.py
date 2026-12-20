#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Generate simple valid Baseline H.264 Annex B streams for the vdec tests.

The streams use only I_PCM macroblocks (I slices) and P_Skip / P_L0_16x16
zero-residual macroblocks (P slices).  They are not meant to be compressed
well; they are meant to exercise SPS/PPS/slice-header parsing and picture
size, QP, slice-count and reference-list state in the decoder driver.
"""
import json
import os
import sys


class BitWriter:
    def __init__(self):
        self.bits = []

    def u(self, v, n):
        for i in range(n - 1, -1, -1):
            self.bits.append((v >> i) & 1)

    def ue(self, v):
        v += 1
        n = v.bit_length() - 1
        self.u(0, n)
        self.u(v, n + 1)

    def se(self, v):
        self.ue(2 * v - 1 if v > 0 else -2 * v)

    def align_zero(self):
        while len(self.bits) % 8:
            self.bits.append(0)

    def rbsp_trailing(self):
        self.bits.append(1)
        while len(self.bits) % 8:
            self.bits.append(0)

    def bytes(self):
        out = bytearray()
        for i in range(0, len(self.bits), 8):
            b = 0
            for j in range(8):
                b = (b << 1) | (self.bits[i + j] if i + j < len(self.bits) else 0)
            out.append(b)
        return bytes(out)


def ebsp(rbsp):
    out = bytearray()
    zeros = 0
    for b in rbsp:
        if zeros >= 2 and b <= 3:
            out.append(3)
            zeros = 0
        out.append(b)
        zeros = zeros + 1 if b == 0 else 0
    return bytes(out)


def nal_unit(nal_ref_idc, nal_type, rbsp):
    hdr = ((nal_ref_idc & 3) << 5) | (nal_type & 31)
    return b"\x00\x00\x00\x01" + bytes([hdr]) + ebsp(rbsp)


def make_sps(sps_id=0, width_mbs=4, height_mbs=4, level_idc=30,
             max_num_ref_frames=1, log2_max_frame_num_minus4=0,
             log2_max_pic_order_cnt_lsb_minus4=0, profile_idc=66,
             frame_cropping=False, crop_right=0, crop_bottom=0,
             gaps_allowed=0, direct_8x8=1, vui=0):
    w = BitWriter()
    w.u(profile_idc, 8)
    w.u(0, 8)                       # constraint_set flags
    w.u(level_idc, 8)
    w.ue(sps_id)
    if profile_idc in (100, 110, 122, 244, 44, 83, 86, 118, 128, 138, 139, 134):
        w.ue(1)                     # chroma_format_idc 4:2:0
        w.ue(0)                     # bit_depth_luma_minus8
        w.ue(0)                     # bit_depth_chroma_minus8
        w.u(0, 1)                   # qpprime_y_zero_transform_bypass_flag
        w.u(0, 1)                   # seq_scaling_matrix_present_flag
    w.ue(log2_max_frame_num_minus4)
    w.ue(0)                         # pic_order_cnt_type
    w.ue(log2_max_pic_order_cnt_lsb_minus4)
    w.ue(max_num_ref_frames)
    w.u(gaps_allowed, 1)
    w.ue(width_mbs - 1)
    w.ue(height_mbs - 1)
    w.u(1, 1)                       # frame_mbs_only_flag
    w.u(direct_8x8, 1)
    w.u(1 if frame_cropping else 0, 1)
    if frame_cropping:
        w.ue(0)
        w.ue(crop_right)
        w.ue(0)
        w.ue(crop_bottom)
    w.u(vui, 1)
    w.rbsp_trailing()
    return nal_unit(3, 7, w.bytes())


def make_pps(pps_id=0, sps_id=0, entropy_coding_mode=0, pic_init_qp_minus26=0,
             chroma_qp_index_offset=0, deblocking_present=0,
             num_ref_idx_l0_default_active_minus1=0,
             num_ref_idx_l1_default_active_minus1=0,
             weighted_pred_flag=0, weighted_bipred_idc=0,
             constrained_intra_pred=0, bottom_field_pic_order=0):
    p = BitWriter()
    p.ue(pps_id)
    p.ue(sps_id)
    p.u(entropy_coding_mode, 1)
    p.u(bottom_field_pic_order, 1)
    p.ue(0)                         # num_slice_groups_minus1
    p.ue(num_ref_idx_l0_default_active_minus1)
    p.ue(num_ref_idx_l1_default_active_minus1)
    p.u(weighted_pred_flag, 1)
    p.u(weighted_bipred_idc, 2)
    p.se(pic_init_qp_minus26)
    p.se(0)                         # pic_init_qs_minus26
    p.se(chroma_qp_index_offset)
    p.u(deblocking_present, 1)
    p.u(constrained_intra_pred, 1)
    p.u(0, 1)                       # redundant_pic_cnt_present_flag
    p.rbsp_trailing()
    return nal_unit(3, 8, p.bytes())


def mb_type_i_pcm(w, width_mbs, height_mbs, first_mb, count, seed=0):
    for k in range(count):
        w.ue(25)                    # I_PCM
        w.align_zero()
        mb = first_mb + k
        base = bytes([(mb * 37 + seed + i) & 0xff for i in range(384)])
        for b in base:
            w.u(b, 8)


def mb_type_p(w, count, mode, seed=0):
    if mode == "skip":
        w.ue(count)                 # mb_skip_run covers whole slice
        return
    if mode == "p16":
        # each MB: P_L0_16x16, ref 0, mvd (1,-1), cbp 0
        for k in range(count):
            w.ue(0)                 # mb_type P_L0_16x16
            w.se(0)                 # mvd_l0[0]
            w.se(0)                 # mvd_l0[1]
            w.ue(0)                 # coded_block_pattern = 0
        return
    raise ValueError(mode)


def slice_header(w, slice_type, pps_id, frame_num, log2_frame_num,
                 idr, idr_pic_id, poc_lsb, log2_poc,
                 num_ref_idx_override=False, num_ref_idx_l0_active_minus1=0,
                 ref_pic_list_mod=False, slice_qp_delta=0,
                 deblocking_present=False, disable_deblocking=0,
                 alpha_offset=0, beta_offset=0,
                 first_mb=0, log2_max_poc=None):
    w.ue(first_mb)
    w.ue(slice_type)                # 7 = I (all), 5 = P (all)
    w.ue(pps_id)
    w.u(frame_num, log2_frame_num)
    if idr:
        w.ue(idr_pic_id)
    if log2_poc > 0:
        w.u(poc_lsb, log2_poc)
    if slice_type in (0, 1, 3, 5, 6):
        w.u(1 if num_ref_idx_override else 0, 1)
        if num_ref_idx_override:
            w.ue(num_ref_idx_l0_active_minus1)
            w.ue(0)
        w.u(1 if ref_pic_list_mod else 0, 1)
        if ref_pic_list_mod:
            w.ue(0)                 # modification_of_pic_nums_idc = 0
            w.ue(0)                 # abs_diff_pic_num_minus1
            w.ue(3)                 # end
    if idr:
        w.u(0, 1)                   # no_output_of_prior_pics_flag
        w.u(0, 1)                   # long_term_reference_flag
    else:
        w.u(0, 1)                   # adaptive_ref_pic_marking_mode_flag
    w.se(slice_qp_delta)
    if deblocking_present:
        w.ue(disable_deblocking)
        if disable_deblocking != 1:
            w.se(alpha_offset)
            w.se(beta_offset)


def make_slice(sps, pps, slice_type, first_mb, mb_count, frame_num=0, poc_lsb=0,
               idr=True, idr_pic_id=0, slice_qp_delta=0, mb_mode="pcm",
               num_ref_idx_override=False, num_ref_idx_l0_active_minus1=0,
               ref_pic_list_mod=False, seed=0, deblocking_override=None):
    log2_fn = sps["log2_max_frame_num_minus4"] + 4
    log2_poc = sps["log2_max_pic_order_cnt_lsb_minus4"] + 4
    s = BitWriter()
    db_present = pps["deblocking_present"] if deblocking_override is None else deblocking_override
    slice_header(s, slice_type, pps["pps_id"], frame_num, log2_fn, idr,
                 idr_pic_id, poc_lsb, log2_poc,
                 num_ref_idx_override=num_ref_idx_override,
                 num_ref_idx_l0_active_minus1=num_ref_idx_l0_active_minus1,
                 ref_pic_list_mod=ref_pic_list_mod,
                 slice_qp_delta=slice_qp_delta,
                 deblocking_present=bool(db_present),
                 first_mb=first_mb)
    if slice_type in (2, 7):
        mb_type_i_pcm(s, sps["width_mbs"], sps["height_mbs"], first_mb, mb_count, seed)
    else:
        mb_type_p(s, mb_count, mb_mode, seed)
    s.rbsp_trailing()
    nal_type = 5 if idr else 1
    return nal_unit(3 if idr or slice_type in (2, 7) else 2, nal_type, s.bytes())


def build_stream(width_mbs, height_mbs, qp=26, frames=None,
                 max_num_ref_frames=1, log2_fn=0, log2_poc=0,
                 entropy=False, deblocking=False, pps_qp=0,
                 profile_idc=66, level_idc=30, sps_id=0, pps_id=0,
                 chunks=1):
    """frames: list of dicts:
       {"type": "I"/"P", "qp_delta": int, "slices": N or list of MB counts,
        "p_mode": "skip"/"p16", "idr": bool}
    Returns a dict with NAL units grouped per frame and metadata.
    """
    sps = dict(sps_id=sps_id, width_mbs=width_mbs, height_mbs=height_mbs,
               level_idc=level_idc, max_num_ref_frames=max_num_ref_frames,
               log2_max_frame_num_minus4=log2_fn,
               log2_max_pic_order_cnt_lsb_minus4=log2_poc,
               profile_idc=profile_idc)
    pps = dict(pps_id=pps_id, sps_id=sps_id, entropy_coding_mode=int(entropy),
               pic_init_qp_minus26=pps_qp, deblocking_present=deblocking)
    sps_nal = make_sps(**sps)
    pps_nal = make_pps(**pps)
    total_mbs = width_mbs * height_mbs
    out_frames = []
    frame_num = 0
    if frames is None:
        frames = [{"type": "I", "qp_delta": qp - 26 - pps_qp, "slices": 1}]
    for fi, fr in enumerate(frames):
        is_i = fr.get("type", "I") == "I"
        idr = fr.get("idr", is_i and fi == 0)
        if idr:
            frame_num = 0
        qpd = fr.get("qp_delta", qp - 26 - pps_qp)
        if isinstance(fr.get("slice_mbs"), list):
            counts = list(fr["slice_mbs"])
        else:
            n = int(fr.get("slices", 1))
            base = total_mbs // n
            counts = [base] * n
            counts[-1] += total_mbs - sum(counts)
        slices = []
        first = 0
        for si, cnt in enumerate(counts):
            sl = make_slice(sps, pps, 7 if is_i else 5, first, cnt,
                            frame_num=frame_num, poc_lsb=fr.get("poc", fi * 2),
                            idr=idr, idr_pic_id=fr.get("idr_pic_id", 0),
                            slice_qp_delta=qpd,
                            mb_mode=fr.get("p_mode", "skip"),
                            num_ref_idx_override=fr.get("num_ref_idx_override", False),
                            num_ref_idx_l0_active_minus1=fr.get("num_ref_idx_l0_active_minus1", 0),
                            ref_pic_list_mod=fr.get("ref_pic_list_mod", False),
                            seed=fi * 100 + si)
            slices.append(sl)
            first += cnt
        out_frames.append({"slices": slices})
        frame_num += 1
    return {"sps": sps_nal, "pps": pps_nal, "frames": out_frames,
            "meta": {"width_mbs": width_mbs, "height_mbs": height_mbs,
                     "width": width_mbs * 16, "height": height_mbs * 16,
                     "qp": qp, "entropy": entropy, "frames": len(out_frames)}}


def write_stream(spec, path, meta_path=None):
    data = spec["sps"] + spec["pps"]
    for fr in spec["frames"]:
        data += b"".join(fr["slices"])
    with open(path, "wb") as f:
        f.write(data)
    if meta_path:
        m = dict(spec["meta"])
        m["frames_detail"] = [{"slices": len(fr["slices"])} for fr in spec["frames"]]
        with open(meta_path, "w") as f:
            json.dump(m, f, indent=2)
    return data


CASES = {
    "i64_qp26": dict(width_mbs=4, height_mbs=4, qp=26,
                     frames=[{"type": "I", "qp_delta": 0}]),
    "i64_qp36": dict(width_mbs=4, height_mbs=4, qp=36,
                     frames=[{"type": "I", "qp_delta": 10}]),
    "i64_qp18": dict(width_mbs=4, height_mbs=4, qp=18,
                     frames=[{"type": "I", "qp_delta": -8}]),
    "i128x96_i": dict(width_mbs=8, height_mbs=6, qp=26,
                      frames=[{"type": "I", "qp_delta": 0}]),
    "i320x240_i": dict(width_mbs=20, height_mbs=15, qp=26,
                       frames=[{"type": "I", "qp_delta": 0}]),
    "i640x480_i": dict(width_mbs=40, height_mbs=30, qp=26,
                       frames=[{"type": "I", "qp_delta": 4}]),
    "i128x96_2sl": dict(width_mbs=8, height_mbs=6, qp=28,
                        frames=[{"type": "I", "qp_delta": 2,
                                 "slice_mbs": [24, 24]}]),
    "i320x240_3sl": dict(width_mbs=20, height_mbs=15, qp=30,
                         frames=[{"type": "I", "qp_delta": 4,
                                  "slice_mbs": [100, 100, 100]}]),
    "ip320x240": dict(width_mbs=20, height_mbs=15, qp=26,
                      max_num_ref_frames=2,
                      frames=[{"type": "I", "qp_delta": 0},
                              {"type": "P", "qp_delta": 10, "p_mode": "skip"}]),
    "ipip320x240": dict(width_mbs=20, height_mbs=15, qp=26,
                        max_num_ref_frames=2,
                        frames=[{"type": "I", "qp_delta": 0},
                                {"type": "P", "qp_delta": 10, "p_mode": "skip"},
                                {"type": "P", "qp_delta": 6, "p_mode": "p16"},
                                {"type": "P", "qp_delta": 2, "p_mode": "skip"}]),
    # The portrait size the phone runs failed on: height not a multiple of 32.
    "ip240x320": dict(width_mbs=15, height_mbs=20, qp=26,
                      max_num_ref_frames=1,
                      frames=[{"type": "I", "qp_delta": 0},
                              {"type": "P", "qp_delta": 2, "p_mode": "p16"}]),
    "i128x96_deblock": dict(width_mbs=8, height_mbs=6, qp=24,
                            deblocking=True,
                            frames=[{"type": "I", "qp_delta": 0,
                                     "slice_mbs": [16, 32]}]),
}


def write_case(name, outdir):
    spec = build_stream(**CASES[name])
    os.makedirs(outdir, exist_ok=True)
    return len(write_stream(spec, os.path.join(outdir, name + ".h264"),
                            os.path.join(outdir, name + ".json")))


def main(argv):
    if len(argv) >= 2 and argv[1] == "--case":
        print(write_case(argv[2], argv[3]))
        return
    if len(argv) >= 2 and argv[1] == "--all":
        outdir = argv[2]
        for name in CASES:
            write_case(name, outdir)
        return
    out = argv[1] if len(argv) > 1 else "tiny.h264"
    spec = build_stream(width_mbs=4, height_mbs=4, qp=26,
                        frames=[{"type": "I", "qp_delta": 0}])
    data = write_stream(spec, out)
    print(len(data))


if __name__ == "__main__":
    main(sys.argv)
