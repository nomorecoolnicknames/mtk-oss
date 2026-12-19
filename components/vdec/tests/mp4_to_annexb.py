#!/usr/bin/env python3
"""Demux an AVC MP4 (progressive or fragmented) into an Annex B stream.

Only the Python standard library is used.  The script walks the ISO BMFF boxes
needed for an AVC video track, reads the SPS/PPS from the avcC decoder
configuration record, reconstructs sample offsets from stsz/stsc/stco (or from
moof/traf/tfhd/trun for fragmented files), and converts each length-prefixed
NAL unit to a 00 00 00 01 start code.  SPS/PPS are written once at the start.

With --info it prints one JSON object describing the stream instead of (or in
addition to) writing the Annex B output.
"""
import argparse
import json
import struct
import sys

START = b"\x00\x00\x00\x01"


def iter_boxes(data, start, end):
    """Yield (type, box_start, payload_start, box_end) for boxes in [start,end)."""
    pos = start
    while pos + 8 <= end:
        size, typ = struct.unpack_from(">I4s", data, pos)
        hdr = 8
        if size == 1:
            if pos + 16 > end:
                return
            size = struct.unpack_from(">Q", data, pos + 8)[0]
            hdr = 16
        elif size == 0:
            size = end - pos
        if size < hdr or pos + size > end:
            return
        yield typ, pos, pos + hdr, pos + size
        pos += size


def child_boxes(data, box_start):
    typ, _, pstart, bend = box_start
    for b in iter_boxes(data, pstart, bend):
        yield b


def find_child(data, box, typ):
    for b in child_boxes(data, box):
        if b[0] == typ:
            return b
    return None


def find_path(data, box, path):
    cur = box
    for typ in path:
        cur = find_child(data, cur, typ)
        if cur is None:
            return None
    return cur


class BitReader:
    def __init__(self, data):
        self.data = data
        self.pos = 0
        self.nbits = len(data) * 8

    def u(self, n):
        v = 0
        for _ in range(n):
            if self.pos < self.nbits:
                bit = (self.data[self.pos >> 3] >> (7 - (self.pos & 7))) & 1
            else:
                bit = 0
            self.pos += 1
            v = (v << 1) | bit
        return v

    def ue(self):
        zeros = 0
        while self.pos < self.nbits and self.u(1) == 0:
            zeros += 1
            if zeros > 31:
                raise ValueError("invalid exp-golomb code")
        return ((1 << zeros) - 1) + (self.u(zeros) if zeros else 0)

    def se(self):
        v = self.ue()
        return (v + 1) // 2 if v & 1 else -(v // 2)

    def more_rbsp_data(self):
        last = -1
        for i in range(self.pos, self.nbits):
            if (self.data[i >> 3] >> (7 - (i & 7))) & 1:
                last = i
        return last > self.pos


def unescape_rbsp(src):
    out = bytearray()
    zeros = 0
    for c in src:
        if zeros >= 2 and c == 3:
            zeros = 0
            continue
        out.append(c)
        zeros = zeros + 1 if c == 0 else 0
    return bytes(out)


def skip_scaling_list(br, size):
    last, nxt = 8, 8
    for _ in range(size):
        if nxt != 0:
            delta = br.se()
            nxt = (last + delta + 256) % 256
        last = nxt if nxt != 0 else last


HIGH_PROFILES = {100, 110, 122, 244, 44, 83, 86, 118, 128, 138, 139, 134}


def parse_sps(nal):
    rbsp = unescape_rbsp(nal[1:])
    br = BitReader(rbsp)
    s = {}
    s["profile_idc"] = br.u(8)
    s["constraint_flags"] = br.u(8)
    s["level_idc"] = br.u(8)
    s["sps_id"] = br.ue()
    if s["profile_idc"] in HIGH_PROFILES:
        s["chroma_format_idc"] = br.ue()
        if s["chroma_format_idc"] == 3:
            s["separate_colour_plane_flag"] = br.u(1)
        s["bit_depth_luma_minus8"] = br.ue()
        s["bit_depth_chroma_minus8"] = br.ue()
        s["qpprime_y_zero_transform_bypass_flag"] = br.u(1)
        if br.u(1):
            lists = 12 if s.get("chroma_format_idc") == 3 else 8
            for i in range(lists):
                if br.u(1):
                    skip_scaling_list(br, 16 if i < 6 else 64)
    s["log2_max_frame_num_minus4"] = br.ue()
    s["pic_order_cnt_type"] = br.ue()
    if s["pic_order_cnt_type"] == 0:
        s["log2_max_pic_order_cnt_lsb_minus4"] = br.ue()
    elif s["pic_order_cnt_type"] == 1:
        s["delta_pic_order_always_zero_flag"] = br.u(1)
        br.se()
        br.se()
        cycle = br.ue()
        for _ in range(cycle):
            br.se()
    s["max_num_ref_frames"] = br.ue()
    s["gaps_in_frame_num_value_allowed_flag"] = br.u(1)
    s["width_mbs"] = br.ue() + 1
    s["height_map_units"] = br.ue() + 1
    s["frame_mbs_only_flag"] = br.u(1)
    if not s["frame_mbs_only_flag"]:
        s["mb_adaptive_frame_field_flag"] = br.u(1)
    s["direct_8x8_inference_flag"] = br.u(1)
    crop = [0, 0, 0, 0]
    if br.u(1):
        crop = [br.ue(), br.ue(), br.ue(), br.ue()]
    s["crop"] = crop
    width = s["width_mbs"] * 16
    height = (2 - s["frame_mbs_only_flag"]) * s["height_map_units"] * 16
    # 4:2:0 progressive crop units are 2 pixels horizontally and 2*2 vertically.
    crop_unit_x = 1 if s.get("chroma_format_idc", 1) == 0 else 2
    crop_unit_y = (2 - s["frame_mbs_only_flag"]) * (1 if s.get("chroma_format_idc", 1) == 0 else 2)
    s["width"] = width - crop_unit_x * (crop[0] + crop[1])
    s["height"] = height - crop_unit_y * (crop[2] + crop[3])
    s["coded_width"] = width
    s["coded_height"] = height
    return s


def parse_pps(nal):
    rbsp = unescape_rbsp(nal[1:])
    br = BitReader(rbsp)
    p = {}
    p["pps_id"] = br.ue()
    p["sps_id"] = br.ue()
    p["entropy_coding_mode_flag"] = br.u(1)
    p["bottom_field_pic_order_in_frame_present_flag"] = br.u(1)
    p["num_slice_groups_minus1"] = br.ue()
    p["num_ref_idx_l0_default_active_minus1"] = br.ue()
    p["num_ref_idx_l1_default_active_minus1"] = br.ue()
    p["weighted_pred_flag"] = br.u(1)
    p["weighted_bipred_idc"] = br.u(2)
    p["pic_init_qp_minus26"] = br.se()
    p["pic_init_qs_minus26"] = br.se()
    p["chroma_qp_index_offset"] = br.se()
    p["deblocking_filter_control_present_flag"] = br.u(1)
    p["constrained_intra_pred_flag"] = br.u(1)
    p["redundant_pic_cnt_present_flag"] = br.u(1)
    return p


def parse_avcc(data, pstart, bend):
    pos = pstart
    cfg_version = data[pos]
    profile = data[pos + 1]
    compat = data[pos + 2]
    level = data[pos + 3]
    length_size = (data[pos + 4] & 3) + 1
    pos += 5
    nsps = data[pos] & 0x1F
    pos += 1
    sps_list = []
    for _ in range(nsps):
        n = struct.unpack_from(">H", data, pos)[0]
        pos += 2
        sps_list.append(data[pos:pos + n])
        pos += n
    npps = data[pos] if pos < bend else 0
    pos += 1
    pps_list = []
    for _ in range(npps):
        n = struct.unpack_from(">H", data, pos)[0]
        pos += 2
        pps_list.append(data[pos:pos + n])
        pos += n
    return {
        "config_version": cfg_version,
        "profile_idc": profile,
        "profile_compatibility": compat,
        "level_idc": level,
        "length_size": length_size,
        "sps": sps_list,
        "pps": pps_list,
    }


def parse_stsd(data, box):
    _, _, pstart, bend = box
    out = []
    # Version/flags (4) and entry_count (4)
    pos = pstart + 4
    count = struct.unpack_from(">I", data, pos)[0]
    pos += 4
    for _ in range(count):
        if pos + 8 > bend:
            break
        size, typ = struct.unpack_from(">I4s", data, pos)
        if size < 8 or pos + size > bend:
            break
        entry = {
            "format": typ.decode("latin1"),
            "box_start": pos,
            "payload_start": pos + 8,
            "box_end": pos + size,
        }
        # VisualSampleEntry fixed fields: 78 bytes after the 8-byte box header.
        child_off = pos + 8 + 78
        if typ in (b"avc1", b"avc2", b"avc3", b"avc4"):
            entry["width"] = struct.unpack_from(">H", data, pos + 32)[0]
            entry["height"] = struct.unpack_from(">H", data, pos + 34)[0]
            c = child_off
            while c + 8 <= pos + size:
                csz, ctyp = struct.unpack_from(">I4s", data, c)
                if csz < 8 or c + csz > pos + size:
                    break
                if ctyp == b"avcC":
                    entry["avcc"] = parse_avcc(data, c + 8, c + csz)
                c += csz
        out.append(entry)
        pos += size
    return out


def parse_track(data, trak_box):
    tkhd = find_child(data, trak_box, b"tkhd")
    track_id = 0
    tk_width = tk_height = 0
    if tkhd:
        _, _, ps, be = tkhd
        ver = data[ps]
        # track_ID: after version/flags(4), ctime(4 or 8), mtime, track_ID
        off = ps + 4 + (8 if ver == 1 else 4) * 2
        track_id = struct.unpack_from(">I", data, off)[0]
        # width/height are fixed 16.16 at the end of tkhd (before any extras)
        if be - ps >= 84:
            tk_width = struct.unpack_from(">I", data, be - 8)[0] >> 16
            tk_height = struct.unpack_from(">I", data, be - 4)[0] >> 16
    stbl = find_path(data, trak_box, [b"mdia", b"minf", b"stbl"])
    info = {
        "track_id": track_id,
        "tkhd_width": tk_width,
        "tkhd_height": tk_height,
        "stsd": [],
        "stbl": stbl,
    }
    if stbl:
        stsd = find_child(data, stbl, b"stsd")
        if stsd:
            info["stsd"] = parse_stsd(data, stsd)
    return info


def parse_movie_tracks(data, moov_box):
    tracks = []
    for b in child_boxes(data, moov_box):
        if b[0] == b"trak":
            tracks.append(parse_track(data, b))
    # trex defaults from mvex
    trex = {}
    mvex = find_child(data, moov_box, b"mvex")
    if mvex:
        for b in child_boxes(data, mvex):
            if b[0] == b"trex":
                _, _, ps, be = b
                if be - ps >= 24:
                    tid, sdi, dur, size, flags = struct.unpack_from(">IIIII", data, ps + 4)
                    trex[tid] = {
                        "sample_description_index": sdi,
                        "duration": dur,
                        "size": size,
                        "flags": flags,
                    }
    return tracks, trex


def read_stsz(data, box):
    _, _, ps, _ = box
    default_size, count = struct.unpack_from(">II", data, ps + 4)
    entries = []
    pos = ps + 12
    for i in range(count):
        if default_size:
            entries.append(default_size)
        else:
            entries.append(struct.unpack_from(">I", data, pos)[0])
            pos += 4
    return entries


def read_stsc(data, box):
    _, _, ps, be = box
    count = struct.unpack_from(">I", data, ps + 4)[0]
    entries = []
    pos = ps + 8
    for _ in range(count):
        if pos + 12 > be:
            break
        first_chunk, spc, sdi = struct.unpack_from(">III", data, pos)
        entries.append((first_chunk, spc, sdi))
        pos += 12
    return entries


def read_chunk_offsets(data, stbl):
    co64 = find_child(data, stbl, b"co64")
    if co64:
        _, _, ps, be = co64
        count = struct.unpack_from(">I", data, ps + 4)[0]
        return list(struct.unpack_from(">" + "Q" * count, data, ps + 8))
    stco = find_child(data, stbl, b"stco")
    if stco:
        _, _, ps, be = stco
        count = struct.unpack_from(">I", data, ps + 4)[0]
        return list(struct.unpack_from(">" + "I" * count, data, ps + 8))
    return []


def table_samples(data, stbl):
    if not stbl:
        return []
    stsz = find_child(data, stbl, b"stsz")
    stsc = find_child(data, stbl, b"stsc")
    if not stsz or not stsc:
        return []
    sizes = read_stsz(data, stsz)
    stsc_entries = read_stsc(data, stsc)
    offsets = read_chunk_offsets(data, stbl)
    if not sizes or not stsc_entries or not offsets:
        return []
    samples = []
    sample_idx = 0
    nchunks = len(offsets)
    for chunk_idx in range(1, nchunks + 1):
        if sample_idx >= len(sizes):
            break
        spc = None
        for first_chunk, count, _sdi in stsc_entries:
            if first_chunk <= chunk_idx:
                spc = count
            else:
                break
        if not spc:
            break
        off = offsets[chunk_idx - 1]
        for _ in range(spc):
            if sample_idx >= len(sizes):
                break
            sz = sizes[sample_idx]
            samples.append((off, sz))
            off += sz
            sample_idx += 1
    return samples


def parse_trun(data, box, start_offset, defaults):
    _, _, ps, be = box
    version = data[ps]
    flags = int.from_bytes(data[ps + 1:ps + 4], "big")
    pos = ps + 4
    count = struct.unpack_from(">I", data, pos)[0]
    pos += 4
    data_offset = None
    if flags & 0x000001:
        data_offset = struct.unpack_from(">i", data, pos)[0]
        pos += 4
    first_flags = None
    if flags & 0x000004:
        first_flags = struct.unpack_from(">I", data, pos)[0]
        pos += 4
    samples = []
    offset = start_offset
    for i in range(count):
        dur = defaults["duration"]
        size = defaults["size"]
        sflags = first_flags if (i == 0 and first_flags is not None) else defaults["flags"]
        if flags & 0x000100:
            dur = struct.unpack_from(">I", data, pos)[0]
            pos += 4
        if flags & 0x000200:
            size = struct.unpack_from(">I", data, pos)[0]
            pos += 4
        if flags & 0x000400:
            sflags = struct.unpack_from(">I", data, pos)[0]
            pos += 4
        if flags & 0x000800:
            if version == 0:
                struct.unpack_from(">I", data, pos)[0]
                pos += 4
            else:
                struct.unpack_from(">i", data, pos)[0]
                pos += 4
        samples.append((offset, size, dur, sflags))
        offset += size
    return samples, data_offset, offset


def fragment_samples(data, track_id, trex, top_boxes):
    samples = []
    defaults_base = trex.get(track_id, {"duration": 0, "size": 0, "flags": 0})
    moofs = [(i, b) for i, b in enumerate(top_boxes) if b[0] == b"moof"]
    for _, moof in moofs:
        _, moof_start, _, _ = moof
        prev_traf_end = None
        for traf in child_boxes(data, moof):
            if traf[0] != b"traf":
                continue
            tfhd = find_child(data, traf, b"tfhd")
            if not tfhd:
                continue
            _, _, ps, be = tfhd
            flags = int.from_bytes(data[ps + 1:ps + 4], "big")
            pos = ps + 4
            tid = struct.unpack_from(">I", data, pos)[0]
            pos += 4
            base_data_offset = None
            if flags & 0x000001:
                base_data_offset = struct.unpack_from(">Q", data, pos)[0]
                pos += 8
            if flags & 0x000002:
                pos += 4  # sample_description_index
            d = dict(defaults_base)
            if flags & 0x000008:
                d["duration"] = struct.unpack_from(">I", data, pos)[0]
                pos += 4
            if flags & 0x000010:
                d["size"] = struct.unpack_from(">I", data, pos)[0]
                pos += 4
            if flags & 0x000020:
                d["flags"] = struct.unpack_from(">I", data, pos)[0]
                pos += 4
            default_base_is_moof = bool(flags & 0x020000)
            if base_data_offset is not None:
                base = base_data_offset
            elif default_base_is_moof:
                base = moof_start
            elif prev_traf_end is not None:
                base = prev_traf_end
            else:
                base = moof_start
            cursor = base
            for trun in child_boxes(data, traf):
                if trun[0] != b"trun":
                    continue
                tr, data_offset, end = parse_trun(data, trun, cursor, d)
                if data_offset is not None:
                    # rebase this trun's samples if it specified an explicit offset
                    shift = (base + data_offset) - cursor
                    tr = [(off + shift, sz, dur, fl) for off, sz, dur, fl in tr]
                    cursor = base + data_offset
                if tid == track_id:
                    samples.extend((off, sz) for off, sz, _dur, _fl in tr)
                cursor = end
            if tid == track_id or prev_traf_end is None:
                prev_traf_end = cursor
    return samples


def split_sample_nals(sample, length_size):
    pos = 0
    nals = []
    n = len(sample)
    while pos + length_size <= n:
        l = int.from_bytes(sample[pos:pos + length_size], "big")
        pos += length_size
        if l == 0:
            continue
        if pos + l > n:
            break
        nals.append(sample[pos:pos + l])
        pos += l
    return nals


def extract(path, track_index=0):
    with open(path, "rb") as f:
        data = f.read()
    top = list(iter_boxes(data, 0, len(data)))
    moov = next((b for b in top if b[0] == b"moov"), None)
    if moov is None:
        raise ValueError("no moov box")
    tracks, trex = parse_movie_tracks(data, moov)
    video = []
    for tr in tracks:
        for entry in tr["stsd"]:
            if entry["format"] in ("avc1", "avc2", "avc3", "avc4") and "avcc" in entry:
                video.append((tr, entry))
    if not video:
        raise ValueError("no AVC video track")
    if track_index < 0 or track_index >= len(video):
        raise ValueError("video track index out of range")
    tr, entry = video[track_index]
    avcc = entry["avcc"]
    samples = table_samples(data, tr["stbl"])
    samples += fragment_samples(data, tr["track_id"], trex, top)
    sample_data = []
    for off, sz in samples:
        if off < 0 or off + sz > len(data):
            raise ValueError("sample outside file")
        sample_data.append(data[off:off + sz])

    sps = list(avcc["sps"])
    pps = list(avcc["pps"])
    # avc3 may carry parameter sets in-band; gather any that appear in samples.
    for s in sample_data:
        for nal in split_sample_nals(s, avcc["length_size"]):
            if not nal:
                continue
            nt = nal[0] & 0x1F
            if nt == 7 and nal not in sps:
                sps.append(nal)
            elif nt == 8 and nal not in pps:
                pps.append(nal)

    info = {
        "file": path,
        "format": entry["format"],
        "fragmented": any(b[0] == b"moof" for b in top),
        "samples": len(sample_data),
        "avcc_profile_idc": avcc["profile_idc"],
        "avcc_level_idc": avcc["level_idc"],
        "nal_length_size": avcc["length_size"],
        "sps_nal": len(avcc["sps"]),
        "pps_nal": len(avcc["pps"]),
        "track_width": entry.get("width", 0),
        "track_height": entry.get("height", 0),
    }
    if sps:
        s = parse_sps(sps[0])
        info["sps"] = s
        info["profile_idc"] = s["profile_idc"]
        info["level_idc"] = s["level_idc"]
        info["resolution"] = "%dx%d" % (s["width"], s["height"])
        info["coded_resolution"] = "%dx%d" % (s["coded_width"], s["coded_height"])
    if pps:
        p = parse_pps(pps[0])
        info["pps"] = p
        info["entropy"] = "CABAC" if p["entropy_coding_mode_flag"] else "CAVLC"
    counts = {"I": 0, "P": 0, "B": 0, "other": 0}
    for s in sample_data:
        st = None
        for nal in split_sample_nals(s, avcc["length_size"]):
            if not nal:
                continue
            nt = nal[0] & 0x1F
            if nt in (1, 5):
                try:
                    br = BitReader(unescape_rbsp(nal[1:]))
                    br.ue()
                    st = br.ue()
                except Exception:
                    st = None
                break
        if st is None:
            counts["other"] += 1
        elif st % 5 == 0:
            counts["P"] += 1
        elif st % 5 == 1:
            counts["B"] += 1
        elif st % 5 in (2, 4):
            counts["I"] += 1
        else:
            counts["other"] += 1
    info["slice_counts"] = counts
    info["b_slices"] = counts["B"] > 0
    return info, sps, pps, sample_data, avcc


def write_annexb(out_path, sps, pps, sample_data, length_size, include_ps=True):
    with open(out_path, "wb") as f:
        if include_ps:
            for nal in sps:
                f.write(START + nal)
            for nal in pps:
                f.write(START + nal)
        for s in sample_data:
            for nal in split_sample_nals(s, length_size):
                f.write(START + nal)


PROFILE_NAMES = {
    66: "Baseline", 77: "Main", 88: "Extended", 100: "High",
    110: "High 10", 122: "High 4:2:2", 244: "High 4:4:4 Predictive",
}


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("input", help="MP4 file")
    ap.add_argument("output", nargs="?", help="Annex B output file")
    ap.add_argument("--info", action="store_true", help="print stream info as JSON")
    ap.add_argument("--track", type=int, default=0, help="AVC video track index")
    args = ap.parse_args(argv)
    info, sps, pps, samples, avcc = extract(args.input, args.track)
    if args.output:
        write_annexb(args.output, sps, pps, samples, avcc["length_size"])
    if args.info:
        out = dict(info)
        out["profile"] = PROFILE_NAMES.get(info.get("profile_idc"), "profile_%s" % info.get("profile_idc"))
        out.pop("sps", None)
        out.pop("pps", None)
        print(json.dumps(out, sort_keys=True))
    elif not args.output:
        print("samples=%d resolution=%s entropy=%s b_slices=%s" %
              (info.get("samples"), info.get("resolution", "?"),
               info.get("entropy", "?"), info.get("b_slices")))
    return 0


if __name__ == "__main__":
    sys.exit(main())
