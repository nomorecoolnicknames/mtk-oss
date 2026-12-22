#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Extract the stock libfmcust.so customer tables from the phone's binary.

The combo-chip property table (the 16 property values the stock library maps
to FM chip ids) and the severe de-sense channel table exist only inside the
closed libfmcust.so, so they are generated from the user's own copy at build
or test time and never stored in this repository.

    tools/fm-extract.py --stock-lib /path/to/libfmcust.so --out-dir OUT
    tools/fm-extract.py --sysroot "$MTKOSS_SYSROOT" --out-dir OUT

The device names the stock library in BoardConfig.mk as MTKOSS_fm_STOCK_LIB;
the tests fall back to $MTKOSS_SYSROOT/system/lib/libfmcust.so.
"""

import argparse
import os
import re
import struct
import sys

from mtkoss_elf import ELFFile
from mtkoss_thumb import ThumbDecoder

CUST_SYMBOL = "CUST_get_cfg"


class Image:
    def __init__(self, path):
        self.path = path
        self.fp = open(path, "rb")
        self.elf = ELFFile(self.fp)
        if self.elf.elfclass != 32 or not self.elf.little_endian:
            raise ValueError("%s: not a 32-bit little-endian ELF" % path)
        self.segments = []
        for seg in self.elf.iter_segments():
            if seg["p_type"] != "PT_LOAD" or seg["p_filesz"] == 0:
                continue
            start = seg["p_vaddr"]
            self.segments.append((start, start + seg["p_filesz"], seg["p_offset"]))

    def close(self):
        self.fp.close()

    def read(self, vaddr, size):
        for start, end, offset in self.segments:
            if start <= vaddr and vaddr + size <= end:
                self.fp.seek(offset + (vaddr - start))
                data = self.fp.read(size)
                if len(data) != size:
                    raise ValueError("%s: short read at 0x%x" % (self.path, vaddr))
                return data
        raise ValueError("%s: address 0x%x is not file-backed" % (self.path, vaddr))

    def cstring(self, vaddr):
        for start, end, offset in self.segments:
            if start <= vaddr < end:
                self.fp.seek(offset + (vaddr - start))
                data = self.fp.read(end - vaddr)
                nul = data.find(b"\0")
                if nul < 0:
                    raise ValueError("%s: unterminated string at 0x%x" % (self.path, vaddr))
                return data[:nul].decode("latin1")
        raise ValueError("%s: string address 0x%x is not file-backed" % (self.path, vaddr))

    def dynamic_symbol(self, name):
        section = self.elf.get_section_by_name(".dynsym")
        if section is None:
            raise ValueError("%s: no .dynsym section" % self.path)
        for sym in section.iter_symbols():
            if sym.name == name:
                return sym
        raise ValueError("%s: symbol %s not found" % (self.path, name))


def parse_imm(text):
    m = re.search(r"#(-?0x[0-9a-fA-F]+|-?\d+)", text)
    if not m:
        return None
    return int(m.group(1), 0)


def parse_target(text):
    m = re.search(r"#(0x[0-9a-fA-F]+|\d+)", text)
    return int(m.group(1), 0) if m else None


def plt_symbols(image):
    plt = image.elf.get_section_by_name(".plt")
    relplt = image.elf.get_section_by_name(".rel.plt")
    dynsym = image.elf.get_section_by_name(".dynsym")
    if plt is None or relplt is None or dynsym is None:
        return {}
    relocs = list(relplt.iter_relocations())
    if not relocs:
        return {}
    header = 20
    stub_size = (plt["sh_size"] - header) // len(relocs)
    if stub_size <= 0 or header + stub_size * len(relocs) != plt["sh_size"]:
        stub_size = 12
    symbols = {}
    for index, rel in enumerate(relocs):
        sym = dynsym.get_symbol(rel["r_info_sym"])
        symbols[plt["sh_addr"] + header + index * stub_size] = sym.name
    return symbols


def extract_function(image, sym):
    code = sym["st_value"] & ~1
    size = sym["st_size"]
    md = ThumbDecoder()
    instructions = []
    for insn in md.disasm(image.read(code, size), code):
        instructions.append(insn)
        if insn.mnemonic == "pop" and "pc" in insn.op_str:
            break
    if not instructions:
        raise ValueError("%s: cannot disassemble %s" % (image.path, CUST_SYMBOL))
    return instructions


def literal_address(insn):
    return ((insn.address + 4) & ~3) + parse_imm(insn.op_str)


def find_chip(instructions, by_addr, plt, addr, depth=0):
    if addr is None or depth > 4 or addr not in by_addr:
        return None
    index = by_addr[addr]
    values = {}
    steps = 0
    while index < len(instructions) and steps < 40:
        insn = instructions[index]
        mnemonic = insn.mnemonic
        op_str = insn.op_str
        if mnemonic in ("movw", "mov", "movs", "mov.w") and "#" in op_str:
            reg = op_str.split(",")[0].strip()
            imm = parse_imm(op_str)
            if imm is not None:
                values[reg] = imm & 0xFFFFFFFF
        elif mnemonic in ("mvn", "mvn.w") and "#" in op_str:
            reg = op_str.split(",")[0].strip()
            imm = parse_imm(op_str)
            if imm is not None:
                values[reg] = (~imm) & 0xFFFFFFFF
        elif mnemonic in ("strh", "strh.w") and "[r5]" in op_str:
            reg = op_str.split(",")[0].strip()
            if reg in values:
                return values[reg] & 0xFFFF
        elif mnemonic == "b":
            target = parse_target(op_str)
            if target is None:
                return None
            return find_chip(instructions, by_addr, plt, target, depth + 1)
        elif mnemonic in ("bl", "blx"):
            if plt.get(parse_target(op_str)) == "strcmp":
                return None
        index += 1
        steps += 1
    return None


def extract_chip_table(image):
    insns = extract_function(image, image.dynamic_symbol(CUST_SYMBOL))
    by_addr = {insn.address: i for i, insn in enumerate(insns)}
    plt = plt_symbols(image)
    if "strcmp" not in plt.values():
        raise ValueError("%s: no strcmp PLT entry in %s" % (image.path, CUST_SYMBOL))
    regs = {}
    compares = []
    for index, insn in enumerate(insns):
        mnemonic = insn.mnemonic
        op_str = insn.op_str
        if mnemonic == "ldr" and "[pc" in op_str:
            reg = op_str.split(",")[0].strip()
            imm = parse_imm(op_str)
            if imm is not None:
                try:
                    literal = literal_address(insn)
                    regs[reg] = struct.unpack("<I", image.read(literal, 4))[0]
                except (ValueError, KeyError):
                    pass
        elif mnemonic == "add" and op_str.strip().endswith(", pc"):
            reg = op_str.split(",")[0].strip()
            if reg in regs:
                regs[reg] = (regs[reg] + insn.address + 4) & 0xFFFFFFFF
        elif mnemonic in ("movw", "mov", "movs", "mov.w") and "#" in op_str:
            reg = op_str.split(",")[0].strip()
            imm = parse_imm(op_str)
            if imm is not None:
                regs[reg] = imm & 0xFFFFFFFF
        elif mnemonic in ("mvn", "mvn.w") and "#" in op_str:
            reg = op_str.split(",")[0].strip()
            imm = parse_imm(op_str)
            if imm is not None:
                regs[reg] = (~imm) & 0xFFFFFFFF
        elif mnemonic in ("bl", "blx"):
            called = plt.get(parse_target(op_str))
            if called != "strcmp":
                continue
            value = regs.get("r1")
            name = None
            if isinstance(value, int):
                try:
                    name = image.cstring(value)
                except ValueError:
                    name = None
            equal_target = None
            j = index + 1
            while j < len(insns) and j < index + 8:
                jm = insns[j].mnemonic
                jo = insns[j].op_str
                if jm == "cbnz" and jo.startswith("r0,"):
                    if j + 1 < len(insns):
                        equal_target = insns[j + 1].address
                    break
                if jm == "cbz" and jo.startswith("r0,"):
                    equal_target = parse_target(jo)
                    break
                if jm == "cmp" and jo.replace(" ", "") in ("r0,#0", "r0,#0x0"):
                    if j + 1 < len(insns):
                        nm = insns[j + 1].mnemonic
                        no = insns[j + 1].op_str
                        if nm in ("beq", "beq.w"):
                            equal_target = parse_target(no)
                        elif nm == "bne":
                            equal_target = insns[j + 1].address + 4
                    break
                j += 1
            if name is not None:
                compares.append((name, equal_target))
    table = []
    for name, target in compares:
        chip = find_chip(insns, by_addr, plt, target)
        if chip is None:
            raise ValueError("%s: no chip id for property value %s" % (image.path, name))
        table.append((name, chip & 0xFFFF))
    if not table:
        raise ValueError("%s: no property mapping found in %s" % (image.path, CUST_SYMBOL))
    return table


# struct CUST_cfg_ds (components/fm/src/fm_cust.h): offset of each constant the
# stock CUST_get_cfg stores, and the name it gets in the generated header.
CUSTOMER_FIELDS = (
    (4, "BAND"),
    (8, "LOW_BAND"),
    (12, "HIGH_BAND"),
    (16, "SEEK_SPACE"),
    (20, "MAX_SCAN_NUM"),
    (24, "SEEK_LEV"),
    (28, "SCAN_SORT"),
    (32, "SHORT_ANA_SUP"),
    (36, "RSSI_TH_L2"),
)


def extract_customer_values(image):
    """The function ends with one straight block that stores the constants
    through the structure pointer (r5, as in find_chip)."""
    regs = {}
    stored = {}
    for insn in extract_function(image, image.dynamic_symbol(CUST_SYMBOL)):
        mnemonic = insn.mnemonic
        op_str = insn.op_str
        reg = op_str.split(",")[0].strip()
        if mnemonic.startswith("str"):
            m = re.search(r"\[r5(?:, #(0x[0-9a-fA-F]+|\d+))?\]", op_str)
            if m and mnemonic in ("str", "str.w"):
                stored[int(m.group(1) or "0", 0)] = regs.get(reg)
        elif mnemonic in ("movw", "mov", "movs", "mov.w") and "#" in op_str:
            regs[reg] = parse_imm(op_str)
        elif mnemonic in ("mvn", "mvn.w") and "#" in op_str:
            regs[reg] = ~parse_imm(op_str)
        elif mnemonic in ("bl", "blx"):
            for name in ("r0", "r1", "r2", "r3", "ip", "r12", "lr"):
                regs.pop(name, None)
        elif not mnemonic.startswith(("b", "cb", "cmp", "push")):
            regs.pop(reg, None)
    values = []
    for offset, name in CUSTOMER_FIELDS:
        value = stored.get(offset)
        if value is None:
            raise ValueError("%s: %s does not store a constant at offset %d (%s)"
                             % (image.path, CUST_SYMBOL, offset, name))
        values.append((name, value))
    return values


def extract_fake_channels(image):
    best = []
    for section in image.elf.iter_sections():
        if section["sh_type"] != "SHT_PROGBITS":
            continue
        flags = section["sh_flags"]
        if not (flags & 0x1) or not (flags & 0x2):
            continue
        data = section.data()
        base = section["sh_addr"]
        records = []
        for offset in range(0, max(0, len(data) - 11), 4):
            freq, rssi, reserve = struct.unpack_from("<iii", data, offset)
            if reserve == -1 and 1000 <= freq <= 12000 and -2000 <= rssi <= 0:
                records.append((base + offset, freq, rssi, reserve))
        if not records:
            continue
        run = [records[0]]
        for prev, cur in zip(records, records[1:]):
            if cur[0] == prev[0] + 12:
                run.append(cur)
            else:
                if len(run) > len(best):
                    best = run
                run = [cur]
        if len(run) > len(best):
            best = run
    if not best:
        raise ValueError("%s: no fake-channel table found" % image.path)
    return [(freq, rssi, reserve) for _, freq, rssi, reserve in best]


def c_string(text):
    out = ['"']
    for ch in text:
        if ch == '"':
            out.append('\\"')
        elif ch == "\\":
            out.append("\\\\")
        elif 0x20 <= ord(ch) < 0x7F:
            out.append(ch)
        else:
            out.append("\\%03o" % ord(ch))
    out.append('"')
    return "".join(out)


def emit_header(chip_table, fake_channels, customer):
    lines = [
        "// SPDX-License-Identifier: Apache-2.0",
        "/* Generated from the phone's stock libfmcust.so by tools/fm-extract.py. */",
        "#ifndef MTKOSS_FM_STOCK_GENERATED_H",
        "#define MTKOSS_FM_STOCK_GENERATED_H",
        "",
        "struct fm_stock_chip_entry {",
        "    const char *property_value;",
        "    int16_t chip;",
        "};",
        "",
        "static const struct fm_stock_chip_entry fm_stock_chip_table[] = {",
    ]
    for name, chip in chip_table:
        lines.append("    {%s, 0x%04x}," % (c_string(name), chip))
    lines += [
        "};",
        "#define FM_STOCK_CHIP_TABLE_COUNT %d" % len(chip_table),
        "",
        "/* struct fm_fake_channel comes from components/fm/src/fm_cust.h. */",
        "static struct fm_fake_channel fm_stock_fake_channels[] = {",
    ]
    for freq, rssi, reserve in fake_channels:
        lines.append("    {%d, %d, %d}," % (freq, rssi, reserve))
    lines += [
        "};",
        "#define FM_STOCK_FAKE_CHANNEL_COUNT %d" % len(fake_channels),
        "",
        "/* Customer constants of the stock CUST_get_cfg. */",
    ]
    for name, value in customer:
        lines.append("#define FM_STOCK_%s (%d)" % (name, value))
    lines += [
        "",
        "#endif /* MTKOSS_FM_STOCK_GENERATED_H */",
        "",
    ]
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
    parser.add_argument("--stock-lib", default=os.environ.get("MTKOSS_fm_STOCK_LIB"))
    parser.add_argument("--sysroot", default=os.environ.get("MTKOSS_SYSROOT"))
    parser.add_argument("--out-dir", required=True)
    args = parser.parse_args()

    if args.stock_lib:
        stock = args.stock_lib
    elif args.sysroot:
        stock = os.path.join(args.sysroot, "system/lib/libfmcust.so")
    else:
        sys.stderr.write(
            "fm-extract: set MTKOSS_fm_STOCK_LIB, MTKOSS_SYSROOT or pass --stock-lib\n"
        )
        return 2

    try:
        image = Image(stock)
        try:
            chip_table = extract_chip_table(image)
            fake_channels = extract_fake_channels(image)
            customer = extract_customer_values(image)
        finally:
            image.close()
        os.makedirs(args.out_dir, exist_ok=True)
        write_if_changed(
            os.path.join(args.out_dir, "fm_stock_generated.h"),
            emit_header(chip_table, fake_channels, customer),
        )
    except (OSError, ValueError) as exc:
        sys.stderr.write("fm-extract: %s\n" % exc)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
