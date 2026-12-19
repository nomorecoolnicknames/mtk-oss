#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Extract the camera ABI facts that only the phone's own binaries hold.

    camera-extract.py --sysroot <root> --out-dir <dir>
    camera-extract.py --libcameracustom <path> --libcamhalsensor <path> --libcamdrv <path> ...

Writes three generated headers into --out-dir:

  camera_stock_list.h   the sensor table of libcameracustom.so (chip ids and driver names), as the
                        phone ships it. This is what a build compares its own configuration with.
  camera_stock_ioctls.h the _IOC words found in the .text of the three stock libraries, so a test
                        can prove the replacement sends the same commands.

Nothing is written into the source tree: the data belongs to the user's firmware.
"""

import argparse
import os
import struct
import sys

from elftools.elf.elffile import ELFFile

from mtkoss_thumb import ThumbDecoder

# The sensor table is an array of records in libcameracustom.so: u32 chip id, char driver name[36],
# four pointers. Two populated entries and a zeroed terminator in the reference library.
SENSOR_RECORD = 56
SENSOR_RECORD_MAX = 16
SENSOR_NAME_LEN = 36


def read_section_bytes(path, addr, size):
    with open(path, "rb") as f:
        elf = ELFFile(f)
        for sec in elf.iter_sections():
            base = sec["sh_addr"]
            if sec["sh_type"] == "SHT_NOBITS":
                continue
            if base <= addr and addr + size <= base + sec["sh_size"]:
                f.seek(sec["sh_offset"] + (addr - base))
                return f.read(size)
    return None


def section_of(path, addr):
    with open(path, "rb") as f:
        elf = ELFFile(f)
        for sec in elf.iter_sections():
            if sec["sh_type"] == "SHT_NOBITS":
                continue
            if sec["sh_addr"] <= addr < sec["sh_addr"] + sec["sh_size"]:
                return sec.name, sec["sh_addr"], sec["sh_offset"], sec["sh_size"]
    return None


def symbol_address(path, name):
    with open(path, "rb") as f:
        elf = ELFFile(f)
        for secname in (".symtab", ".dynsym"):
            sec = elf.get_section_by_name(secname)
            if sec is None:
                continue
            for sym in sec.iter_symbols():
                if sym.name == name and sym["st_shndx"] != "SHN_UNDEF":
                    return sym["st_value"] & ~1 if sym["st_info"]["type"] == "STT_FUNC" else sym["st_value"]
    return None


def read_sensor_list(path):
    """Return [(chip_id, driver_name)] from the library's sensor table."""
    start = symbol_address(path, "SensorList")
    if start is None:
        return None, None
    entries = []
    for i in range(SENSOR_RECORD_MAX):
        raw = read_section_bytes(path, start + i * SENSOR_RECORD, SENSOR_RECORD)
        if raw is None:
            break
        chip = struct.unpack_from("<I", raw, 0)[0]
        if chip == 0:
            break
        name = raw[4:4 + SENSOR_NAME_LEN].split(b"\x00")[0].decode("ascii", "replace")
        entries.append((chip, name))
    return start, entries


def _ioc_ok(w):
    """A plausible _IOC() command: camera magic, and a size field that matches the direction."""
    if ((w >> 8) & 0xFF) not in (0x69, 0x6B):
        return False
    direction = w >> 30
    size = (w >> 16) & 0x3FFF
    if direction == 0:
        return size == 0
    # The argument structures of this ABI are 4-byte aligned and none is larger than 256 bytes;
    # requiring both keeps ARM instruction encodings out of the set.
    return 4 <= size <= 0x100 and size % 4 == 0


def _movw_values(hw1, hw2):
    """Immediate of a Thumb-2 MOVW, or None (ARMv7 ARM A5.3.3)."""
    if (hw1 & 0xFB00) != 0xF200 or (hw1 & 0x00F0) != 0x0040:
        return None
    imm4 = hw1 & 0xF
    i = (hw1 >> 10) & 1
    imm3 = (hw2 >> 12) & 0x7
    imm8 = hw2 & 0xFF
    return (imm4 << 12) | (i << 11) | (imm3 << 8) | imm8


def ioctl_words(path):
    """Every camera ioctl value the executable sections hold.

    Two forms are collected because the compiler uses both: a 32-bit literal (a full _IOC word) and
    an immediate loaded by an instruction (a whole _IO('i',nr) command, or the low half of a _IOWR
    word that a following MOVT completes). The instruction pass decodes the code, because the
    compiler emits both MOVW and the 32-bit modified-immediate MOV for the same value - libcamdrv
    loads the pass-1 reset as a 32-bit MOV, so a raw MOVW scan misses it. Values are reported as
    32-bit numbers so a test can ask whether the stock library contains a given command at all; a
    value appearing here is not proof that the library sends it, only that the constant is in its
    code.
    """
    found = {}
    with open(path, "rb") as f:
        elf = ELFFile(f)
        for sec in elf.iter_sections():
            if not (sec["sh_flags"] & 0x4) or sec["sh_type"] == "SHT_NOBITS":
                continue
            data = sec.data()
            base = sec["sh_addr"]
            for off in range(0, len(data) - 3, 4):
                word = struct.unpack_from("<I", data, off)[0]
                if _ioc_ok(word):
                    found.setdefault(word, base + off)
                imm = _movw_values(word & 0xFFFF, word >> 16)
                if imm is not None and ((imm >> 8) & 0xFF) in (0x69, 0x6B):
                    found.setdefault(imm, base + off)
            md = ThumbDecoder(skipdata=True, detail=True)
            for ins in md.disasm(data, base):
                for op in getattr(ins, "operands", []):
                    if getattr(op, "type", None) != 2:
                        continue
                    if ((op.imm >> 8) & 0xFF) not in (0x69, 0x6B) or op.imm > 0xFFFFFFFF:
                        continue
                    if _ioc_ok(op.imm):
                        found.setdefault(op.imm, ins.address)
    return sorted((addr, word) for word, addr in found.items())


# The sensor-interface driver of the stock stack writes the TG registers of one sensor's mode from
# constants; these are the functions that do it for the first TG. Their immediates are the only
# statement anywhere in the phone's software about which registers a mode needs.
TG_FUNCTIONS = ("setTg1Cfg", "setTg1GrabRange", "setTg1ViewFinderMode")


def tg_offsets(path):
    """Register offsets, inside the 0x15000000 window, that the stock TG programming addresses.

    The driver stores through a base pointer held in the object, adding a MOVW immediate, so the
    immediates in these functions are the register offsets. Offsets below 0x4000 are excluded: those
    are the IMGSYS block, not the ISP.
    """
    found = {}
    with open(path, "rb") as f:
        elf = ELFFile(f)
        text = elf.get_section_by_name(".text")
        if text is None:
            return []
        data = text.data()
        base = text["sh_addr"]
        for secname in (".dynsym", ".symtab"):
            sec = elf.get_section_by_name(secname)
            if sec is None:
                continue
            for sym in sec.iter_symbols():
                name = sym.name
                if sym["st_info"]["type"] != "STT_FUNC" or sym["st_size"] == 0:
                    continue
                if not any(fn in name for fn in TG_FUNCTIONS):
                    continue
                addr = sym["st_value"] & ~1
                code = data[addr - base: addr - base + sym["st_size"]]
                md = ThumbDecoder(skipdata=True, detail=True)
                for ins in md.disasm(code, addr):
                    for op in getattr(ins, "operands", []):
                        if getattr(op, "type", None) != 2:
                            continue
                        if 0x4000 <= op.imm < 0xA000:
                            found.setdefault(op.imm, (name, ins.address))
            break
    return sorted((off, where[0], where[1]) for off, where in found.items())


MAGIC_NAME = {0x69: "sensor", 0x6B: "isp"}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sysroot")
    ap.add_argument("--libcameracustom")
    ap.add_argument("--libcamhalsensor")
    ap.add_argument("--libcamdrv")
    ap.add_argument("--libimageio")
    ap.add_argument("--out-dir", required=True)
    args = ap.parse_args()

    def pick(explicit, name):
        if explicit:
            return explicit
        if args.sysroot:
            p = os.path.join(args.sysroot, "system/lib", name)
            if os.path.exists(p):
                return p
        return None

    custom = pick(args.libcameracustom, "libcameracustom.so")
    halsensor = pick(args.libcamhalsensor, "libcam.halsensor.so")
    camdrv = pick(args.libcamdrv, "libcamdrv.so")
    imageio = pick(args.libimageio, "libimageio_plat_drv.so")
    if not custom or not halsensor or not camdrv:
        sys.exit("camera-extract: need libcameracustom.so, libcam.halsensor.so and libcamdrv.so")

    os.makedirs(args.out_dir, exist_ok=True)

    start, entries = read_sensor_list(custom)
    if start is None or not entries:
        sys.exit("camera-extract: no SensorList table in %s" % custom)
    with open(os.path.join(args.out_dir, "camera_stock_list.h"), "w") as f:
        f.write("/* Generated from the user's own libcameracustom.so; not part of the source. */\n")
        f.write("#ifndef MTKOSS_CAMERA_STOCK_LIST_H\n#define MTKOSS_CAMERA_STOCK_LIST_H\n\n")
        f.write("/* SensorList at 0x%x, record size %d. */\n" % (start, SENSOR_RECORD))
        f.write("#define CAMERA_STOCK_SENSOR_COUNT %d\n" % len(entries))
        f.write("static const struct { unsigned int chip_id; const char *drvname; } "
                "camera_stock_sensors[] = {\n")
        for chip, name in entries:
            f.write('    { 0x%04x, "%s" },\n' % (chip, name))
        f.write("};\n\n#endif\n")

    with open(os.path.join(args.out_dir, "camera_stock_ioctls.h"), "w") as f:
        f.write("/* Generated from the user's own camera libraries; not part of the source. */\n")
        f.write("#ifndef MTKOSS_CAMERA_STOCK_IOCTLS_H\n#define MTKOSS_CAMERA_STOCK_IOCTLS_H\n\n")
        for path, name in ((halsensor, "halsensor"), (camdrv, "camdrv"), (imageio, "imageio")):
            if not path:
                continue
            words = ioctl_words(path)
            f.write("/* %s */\n" % os.path.basename(path))
            f.write("static const unsigned int camera_stock_ioctls_%s[] = {\n" % name)
            line = "    "
            for _, w in words:
                item = "0x%08x, " % w
                if len(line) + len(item) > 96:
                    f.write(line.rstrip() + "\n")
                    line = "    "
                line += item
            if line.strip():
                f.write(line.rstrip() + "\n")
            f.write("};\n\n")
        f.write("#endif\n")

    tg = tg_offsets(halsensor)
    with open(os.path.join(args.out_dir, "camera_stock_tg.h"), "w") as f:
        f.write("/* Generated from the user's own libcam.halsensor.so; not part of the source. */\n")
        f.write("#ifndef MTKOSS_CAMERA_STOCK_TG_H\n#define MTKOSS_CAMERA_STOCK_TG_H\n\n")
        f.write("/* Register offsets the stock TG programming addresses, and the function that does it. */\n")
        f.write("static const struct {\n    unsigned int offset;\n    const char *function;\n}")
        f.write(" camera_stock_tg_registers[] = {\n")
        for off, function, _ in tg:
            f.write('    { 0x%04x, "%s" },\n' % (off, function))
        f.write("};\n")
        f.write("#define CAMERA_STOCK_TG_COUNT %d\n\n#endif\n" % len(tg))

    print("sensor table: %s, %d entries" % (hex(start), len(entries)))
    print("tg registers: %d offsets" % len(tg))
    for chip, name in entries:
        print("  0x%04x %s" % (chip, name))
    for path, name in ((halsensor, "halsensor"), (camdrv, "camdrv"), (imageio, "imageio")):
        if path:
            print("%-10s %d camera ioctl words" % (name, len(ioctl_words(path))))


if __name__ == "__main__":
    main()
