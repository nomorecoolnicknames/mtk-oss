#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Extract stock-only audio tables from the phone's libcustom_nvram.so.

The volume range per output slot and the speech NVRAM record ids and sizes
exist only inside the stock library.  They are read from the user's own copy
at build/test time and emitted as a C header; no stock bytes are stored in
this repository.

The build names that file in BoardConfig.mk as MTKOSS_audio_NVRAM_LIB and
passes it as --nvram-lib; --sysroot keeps working for test scripts:

  tools/audio-extract.py --nvram-lib /path/to/libcustom_nvram.so --out-dir OUT
  tools/audio-extract.py --sysroot "$MTKOSS_SYSROOT" --out-dir OUT
"""

import argparse
import glob
import os
import struct
import sys

from mtkoss_elf import ELFFile

STOCK_LIB = "system/lib/libcustom_nvram.so"

# Position of the volume struct inside AudioALSAVolumeController, and the
# byte/ceiling pair each slot maps to (SPEC.md section 6): the slot range is
# (ceiling - min(byte, ceiling)) / 4, as the stock mapping helpers do.
VOLUME_SYMBOL = "audio_ver1_custom_default"
VOLUME_SIZE = 581
VOLUME_SLOT_INPUT = (
    # slot, byte offset in the NVRAM struct, ceiling
    (0, 0x21C, 160),
    (1, 0x222, 160),
    (2, 0x222, 160),
    (3, 0x228, 160),
    (4, 0x21C, 160),
    (5, 0x22E, 160),
    (6, 0x22E, 160),
    (7, 0x22F, 180),
    (8, 0x21C, 160),
    (9, 0x222, 160),
    (10, 0x222, 160),
    (11, 0x229, 180),
    (12, 0x21F, 160),
    (13, 0x225, 160),
    (14, 0x225, 160),
    (15, 0x22B, 180),
)

# The microphone gains of the same struct: one array of 15 steps per output mode
# (0 earpiece, 1 headset, 2 speaker), whose step is the use of the microphone.
# AudioALSAVolumeController::initVolumeController() reads these cells.
MIC_OFFSET = 0x78
MIC_STEPS = 15
MIC_MAX = 252
MIC_GAINS = (
    # name, output mode, step
    ("RECORD", 0, 4),
    ("RECORD_HEADSET", 1, 4),
    ("RECOGNITION", 0, 5),
    ("RECOGNITION_HEADSET", 1, 5),
    ("CAMCORDER", 0, 2),
    ("CAMCORDER_HEADSET", 1, 2),
    ("CALL", 0, 3),
    ("CALL_HEADSET", 1, 3),
    ("CALL_SPEAKER", 2, 3),
    ("VOIP", 0, 6),
    ("VOIP_HEADSET", 1, 6),
    ("VOIP_SPEAKER", 2, 6),
)

# Hearing-aid support is a build option of the stock HAL: a HAL built with it
# imports the reader of the HAC record.
STOCK_HAL_GLOB = "hw/audio.primary.*.so"
HAL_SYMBOL = "AudioALSAHardware"
HAC_SYMBOL = "GetHACSpeechParamFromNVRam"

RECORD_TABLE_SYMBOL = "g_akCFG_File_Custom"
RECORD_TABLE_LID_BASE = 49
RECORD_ENTRY_SIZE = 100
RECORD_SIZE_OFFSET = 0x4C
RECORD_NAMES = (
    ("NB", "/data/nvram/media/Audio_Sph"),
    ("WB", "/data/nvram/media/Audio_Wb_Sph"),
    ("HAC", "/data/nvram/media/Audio_HAC_Param"),
)


def load_elf(path):
    try:
        fp = open(path, "rb")
    except OSError as exc:
        sys.stderr.write("audio-extract: cannot read %s: %s\n" % (path, exc))
        raise SystemExit(2)
    try:
        return fp, ELFFile(fp)
    except Exception as exc:
        fp.close()
        sys.stderr.write("audio-extract: %s is not an ELF file: %s\n" % (path, exc))
        raise SystemExit(2)


def find_symbol(elf, name):
    for sec in elf.iter_sections():
        if sec["sh_type"] not in ("SHT_SYMTAB", "SHT_DYNSYM"):
            continue
        for sym in sec.iter_symbols():
            if sym.name == name and sym["st_value"]:
                return sym
    return None


def read_symbol_bytes(elf, sym):
    sec = elf.get_section(sym["st_shndx"])
    if sec is None:
        raise SystemExit("audio-extract: symbol has no section")
    off = sym["st_value"] - sec["sh_addr"]
    return sec.data()[off : off + sym["st_size"]]


def volume_struct(elf):
    sym = find_symbol(elf, VOLUME_SYMBOL)
    if sym is None or sym["st_size"] != VOLUME_SIZE:
        sys.stderr.write("audio-extract: %s is missing or has an unexpected size\n" % VOLUME_SYMBOL)
        raise SystemExit(2)
    return read_symbol_bytes(elf, sym)


def extract_volume_ranges(elf):
    data = volume_struct(elf)
    ranges = [0] * len(VOLUME_SLOT_INPUT)
    for slot, offset, ceiling in VOLUME_SLOT_INPUT:
        raw = data[offset]
        ranges[slot] = (ceiling - min(raw, ceiling)) // 4
    return ranges


def extract_mic_gains(elf):
    data = volume_struct(elf)
    return [min(data[MIC_OFFSET + mode * MIC_STEPS + step], MIC_MAX) for _, mode, step in MIC_GAINS]


def stock_hal_has_hac(paths):
    """Whether the stock HAL among paths was built with HAC; True without one."""
    for path in paths:
        fp, elf = load_elf(path)
        with fp:
            names = [s.name for s in elf.get_section_by_name(".dynsym").iter_symbols()]
        if any(HAL_SYMBOL in n for n in names):
            return any(HAC_SYMBOL in n for n in names)
    return True


def extract_speech_records(elf):
    sym = find_symbol(elf, RECORD_TABLE_SYMBOL)
    if sym is None:
        sys.stderr.write("audio-extract: %s is missing\n" % RECORD_TABLE_SYMBOL)
        raise SystemExit(2)
    data = read_symbol_bytes(elf, sym)
    count = len(data) // RECORD_ENTRY_SIZE
    found = {}
    for index in range(count):
        base = index * RECORD_ENTRY_SIZE
        name = data[base : base + 70].split(b"\0", 1)[0].decode("latin1")
        rec_size, rec_num = struct.unpack_from("<II", data, base + RECORD_SIZE_OFFSET)
        for key, wanted in RECORD_NAMES:
            if name == wanted:
                found[key] = (RECORD_TABLE_LID_BASE + index, rec_size, rec_num)
    for key, wanted in RECORD_NAMES:
        if key not in found:
            sys.stderr.write("audio-extract: record %s not found in %s\n" % (wanted, RECORD_TABLE_SYMBOL))
            raise SystemExit(2)
    return found


def emit_header(ranges, mic_gains, records, hac):
    lines = [
        "// SPDX-License-Identifier: Apache-2.0",
        "/* Generated by tools/audio-extract.py from the stock libcustom_nvram.so",
        " * named by MTKOSS_audio_NVRAM_LIB.  Do not edit: regenerate instead. */",
        "#ifndef MTKOSS_AUDIO_GENERATED_H",
        "#define MTKOSS_AUDIO_GENERATED_H",
        "",
        "#define AUDIO_VOL_RANGE_COUNT %d" % len(ranges),
        "static const int audio_vol_range[AUDIO_VOL_RANGE_COUNT] = {",
    ]
    for i in range(0, len(ranges), 8):
        lines.append("        " + ", ".join(str(v) for v in ranges[i : i + 8]) + ",")
    lines.append("};")
    lines.append("")
    lines.append("/* Microphone gain per use, as stored: 252 is the most, 4 per dB. */")
    lines.append("enum audio_mic_gain_use {")
    lines.extend("    AUDIO_MIC_GAIN_%s," % name for name, _, _ in MIC_GAINS)
    lines.append("    AUDIO_MIC_GAIN_COUNT")
    lines.append("};")
    lines.append("static const unsigned char audio_mic_gain[AUDIO_MIC_GAIN_COUNT] = {")
    lines.append("        " + ", ".join(str(v) for v in mic_gains) + ",")
    lines.append("};")
    lines.append("")
    lines.append("/* The stock HAL was built with hearing-aid (HAC) support. */")
    lines.append("#define AUDIO_STOCK_HAC %d" % hac)
    lines.append("")
    for key in ("NB", "WB", "HAC"):
        lid, rec_size, _ = records[key]
        lines.append("#define AUDIO_NVRAM_SPEECH_%s_LID %d" % (key, lid))
        lines.append("#define AUDIO_NVRAM_SPEECH_%s_RECORD_SIZE %d" % (key, rec_size))
    lines.append("")
    lines.append("#endif /* MTKOSS_AUDIO_GENERATED_H */")
    lines.append("")
    return "\n".join(lines)


def write_if_changed(path, text):
    try:
        with open(path, "r") as fp:
            if fp.read() == text:
                return
    except OSError:
        pass
    with open(path, "w") as fp:
        fp.write(text)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "--nvram-lib",
        default=os.environ.get("MTKOSS_audio_NVRAM_LIB"),
        help="path to the phone's libcustom_nvram.so (BoardConfig MTKOSS_audio_NVRAM_LIB)",
    )
    parser.add_argument("--sysroot", default=os.environ.get("MTKOSS_SYSROOT"))
    parser.add_argument("--out-dir", required=True)
    args = parser.parse_args()
    stock = args.nvram_lib
    if not stock and args.sysroot:
        stock = os.path.join(args.sysroot, STOCK_LIB)
    if not stock:
        sys.stderr.write(
            "audio-extract: set MTKOSS_audio_NVRAM_LIB, pass --nvram-lib or pass --sysroot\n"
        )
        return 2
    os.makedirs(args.out_dir, exist_ok=True)
    fp, elf = load_elf(stock)
    try:
        ranges = extract_volume_ranges(elf)
        mic_gains = extract_mic_gains(elf)
        records = extract_speech_records(elf)
    finally:
        fp.close()
    hac = stock_hal_has_hac(sorted(glob.glob(os.path.join(os.path.dirname(stock), STOCK_HAL_GLOB))))
    write_if_changed(
        os.path.join(args.out_dir, "audio_generated.h"),
        emit_header(ranges, mic_gains, records, hac),
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
