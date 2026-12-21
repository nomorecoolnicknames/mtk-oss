#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Extract the stock libbwc.so profile tables from the phone's binary.

The sixteen BWC profile entries (id, name, platform SMI/EMI scenario and
default SMI/EMI scenario) exist only inside the closed libbwc.so.  They are
generated from the user's own copy at build or test time and never stored in
this repository.

    tools/media-extract.py --stock-lib /path/to/libbwc.so --out-dir OUT
    tools/media-extract.py --sysroot "$MTKOSS_SYSROOT" --out-dir OUT

The device names the stock library in BoardConfig.mk as
MTKOSS_media_STOCK_BWC_LIB; the tests fall back to
$MTKOSS_SYSROOT/system/lib/libbwc.so.
"""

import argparse
import os
import struct
import sys

from mtkoss_elf import ELFFile
from mtkoss_thumb import (
    ARM_OP_IMM,
    ARM_OP_MEM,
    ARM_OP_REG,
    ARM_REG_PC,
    ARM_REG_R0,
    ARM_REG_R1,
    ARM_REG_R2,
    ARM_REG_R3,
    ARM_REG_SP,
    ThumbDecoder,
)

PROFILE_COUNT = 16
# The MT6735 stock libbwc.so mangles the BWCProfile constructor with
# char* parameters; the MT6757 stock library uses const char* (PKc/S1).
CTOR_NAMES = (
    "_ZN10BWCProfileC1EiPciS0_",
    "_ZN10BWCProfileC2EiPciS0_",
    "_ZN10BWCProfileC1EiPKciS1_",
    "_ZN10BWCProfileC2EiPKciS1_",
)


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

    def read32(self, vaddr):
        return struct.unpack("<I", self.read(vaddr, 4))[0]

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

    def section_data(self, name):
        section = self.elf.get_section_by_name(name)
        if section is None:
            raise ValueError("%s: no %s section" % (self.path, name))
        return section

    def dynamic_symbols(self):
        section = self.elf.get_section_by_name(".dynsym")
        if section is None:
            raise ValueError("%s: no .dynsym section" % self.path)
        return section

    def find_symbol(self, names):
        for sym in self.dynamic_symbols().iter_symbols():
            if sym.name in names:
                return sym
        raise ValueError("%s: none of %s found in .dynsym" % (self.path, ", ".join(names)))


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


def disassemble_init(image, address, max_bytes=0x1000):
    code = image.read(address, max_bytes)
    md = ThumbDecoder(detail=True)
    instructions = []
    for insn in md.disasm(code, address):
        instructions.append(insn)
        if insn.mnemonic.startswith("pop") and "pc" in insn.op_str:
            break
        if insn.mnemonic in ("bx", "bx.w") and "lr" in insn.op_str:
            break
        if insn.mnemonic in ("b", "b.w"):
            break
    return instructions


def run_ctor_calls(image, instructions, ctor_plt):
    regs = {}
    stack = []
    calls = []

    def getreg(reg):
        return regs.get(reg, 0)

    def setreg(reg, value):
        regs[reg] = value & 0xFFFFFFFF

    for insn in instructions:
        regs[ARM_REG_PC] = (insn.address + 4) & ~1
        mnemonic = insn.mnemonic
        ops = insn.operands
        if not ops:
            continue
        if mnemonic in ("push", "push.w", "nop", "nop.w"):
            continue
        if mnemonic in ("sub", "sub.w", "subs") and ops[0].type == ARM_OP_REG:
            if ops[0].reg == ARM_REG_SP and len(ops) > 1 and ops[1].type == ARM_OP_IMM:
                stack.extend([0] * (max(0, ops[1].imm) // 4))
            continue
        if mnemonic in ("mov", "movs", "mov.w") and ops[0].type == ARM_OP_REG:
            if len(ops) > 1 and ops[1].type == ARM_OP_IMM:
                setreg(ops[0].reg, ops[1].imm)
            elif len(ops) > 1 and ops[1].type == ARM_OP_REG:
                setreg(ops[0].reg, getreg(ops[1].reg))
            continue
        if mnemonic in ("mvn", "mvn.w") and len(ops) > 1 and ops[1].type == ARM_OP_IMM:
            setreg(ops[0].reg, ~ops[1].imm)
            continue
        if mnemonic in ("add", "adds", "add.w") and ops[0].type == ARM_OP_REG:
            if len(ops) == 2 and ops[1].type == ARM_OP_REG:
                if ops[1].reg == ARM_REG_PC:
                    setreg(ops[0].reg, getreg(ops[0].reg) + ((insn.address + 4) & ~1))
                else:
                    setreg(ops[0].reg, getreg(ops[0].reg) + getreg(ops[1].reg))
                continue
            if len(ops) == 3 and ops[1].type == ARM_OP_REG and ops[2].type == ARM_OP_REG:
                if ops[2].reg == ARM_REG_PC:
                    setreg(ops[0].reg, getreg(ops[1].reg) + ((insn.address + 4) & ~1))
                else:
                    setreg(ops[0].reg, getreg(ops[1].reg) + getreg(ops[2].reg))
                continue
            if len(ops) == 3 and ops[1].type == ARM_OP_REG and ops[2].type == ARM_OP_IMM:
                setreg(ops[0].reg, getreg(ops[1].reg) + ops[2].imm)
                continue
        if mnemonic in ("ldr", "ldr.w") and len(ops) == 2 and ops[0].type == ARM_OP_REG:
            dst = ops[0].reg
            if ops[1].type != ARM_OP_MEM:
                continue
            mem = ops[1].mem
            if mem.base == ARM_REG_PC:
                literal = ((insn.address + 4) & ~3) + mem.disp
                try:
                    value = image.read32(literal)
                except ValueError:
                    value = 0
                setreg(dst, value)
            elif mem.base == ARM_REG_SP:
                off = mem.disp // 4
                value = stack[off] if 0 <= off < len(stack) else 0
                setreg(dst, value)
            else:
                base = getreg(mem.base)
                index = getreg(mem.index) * mem.scale if mem.index else 0
                addr = (base + index + mem.disp) & 0xFFFFFFFF
                try:
                    value = image.read32(addr)
                except ValueError:
                    value = 0
                setreg(dst, value)
            continue
        if mnemonic in ("str", "str.w") and len(ops) == 2 and ops[0].type == ARM_OP_REG:
            if ops[1].type != ARM_OP_MEM or ops[1].mem.base != ARM_REG_SP:
                continue
            off = ops[1].mem.disp // 4
            if off < 0:
                continue
            if off >= len(stack):
                stack.extend([0] * (off - len(stack) + 1))
            stack[off] = getreg(ops[0].reg)
            continue
        if mnemonic in ("bl", "blx") and ops[0].type == ARM_OP_IMM:
            target = ops[0].imm
            if target in ctor_plt:
                calls.append(
                    (
                        getreg(ARM_REG_R1) & 0xFFFFFFFF,
                        getreg(ARM_REG_R2),
                        getreg(ARM_REG_R3),
                        stack[0] if stack else 0,
                    )
                )
            continue

    return calls


def extract_profiles(image):
    ctor_sym = image.find_symbol(CTOR_NAMES)
    ctor_targets = {ctor_sym["st_value"] & ~1}
    plt = plt_symbols(image)
    ctor_plt = {addr for addr, name in plt.items() if name in CTOR_NAMES}
    if not ctor_plt:
        raise ValueError("%s: BWCProfile constructor is not called through .plt" % image.path)

    init_array = image.section_data(".init_array")
    data = init_array.data()
    entries = [struct.unpack("<I", data[i : i + 4])[0] for i in range(0, len(data), 4)]

    tables = []
    for entry in entries:
        address = entry & ~1
        if address in ctor_targets:
            continue
        try:
            instructions = disassemble_init(image, address)
        except ValueError:
            continue
        calls = run_ctor_calls(image, instructions, ctor_plt)
        if len(calls) != 2 * PROFILE_COUNT:
            continue
        platform = calls[:PROFILE_COUNT]
        default = calls[PROFILE_COUNT:]
        if [c[0] for c in platform] != list(range(PROFILE_COUNT)):
            continue
        if [c[0] for c in default] != list(range(PROFILE_COUNT)):
            continue
        tables.append((platform, default))

    if len(tables) != 1:
        raise ValueError(
            "%s: expected one BWC profile initializer, found %d" % (image.path, len(tables))
        )
    platform, default = tables[0]
    profiles = []
    for i in range(PROFILE_COUNT):
        plat_id, plat_name_addr, plat_smi, plat_emi_addr = platform[i]
        def_id, def_name_addr, def_smi, def_emi_addr = default[i]
        if plat_id != i or def_id != i:
            raise ValueError("%s: profile table id mismatch at %d" % (image.path, i))
        name = image.cstring(plat_name_addr)
        default_name = image.cstring(def_name_addr)
        if not name or name != default_name:
            raise ValueError("%s: profile %d name differs or is empty" % (image.path, i))
        plat_emi = image.cstring(plat_emi_addr) if plat_emi_addr else None
        def_emi = image.cstring(def_emi_addr) if def_emi_addr else None
        profiles.append(
            {
                "id": i,
                "name": name,
                "platform_smi": struct.unpack("<i", struct.pack("<I", plat_smi))[0],
                "platform_emi": plat_emi,
                "default_smi": struct.unpack("<i", struct.pack("<I", def_smi))[0],
                "default_emi": def_emi,
            }
        )
    return profiles


def c_string(text):
    if text is None:
        return "0"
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


def emit_header(profiles):
    lines = [
        "// SPDX-License-Identifier: Apache-2.0",
        "/* Generated from the phone's stock libbwc.so by tools/media-extract.py. */",
        "#ifndef MTKOSS_MEDIA_STOCK_GENERATED_H",
        "#define MTKOSS_MEDIA_STOCK_GENERATED_H",
        "",
        "struct media_bwc_profile {",
        "    int id;",
        "    const char *name;",
        "    int platform_smi;",
        "    const char *platform_emi;",
        "    int default_smi;",
        "    const char *default_emi;",
        "};",
        "",
        "static const struct media_bwc_profile media_bwc_profiles[] = {",
    ]
    for p in profiles:
        lines.append(
            "    {%d, %s, %d, %s, %d, %s},"
            % (
                p["id"],
                c_string(p["name"]),
                p["platform_smi"],
                c_string(p["platform_emi"]),
                p["default_smi"],
                c_string(p["default_emi"]),
            )
        )
    lines += [
        "};",
        "#define MEDIA_BWC_PROFILE_COUNT %d" % len(profiles),
        "",
        "#endif /* MTKOSS_MEDIA_STOCK_GENERATED_H */",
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
    parser.add_argument("--stock-lib", default=os.environ.get("MTKOSS_media_STOCK_BWC_LIB"))
    parser.add_argument("--sysroot", default=os.environ.get("MTKOSS_SYSROOT"))
    parser.add_argument("--out-dir", required=True)
    args = parser.parse_args()

    if args.stock_lib:
        stock = args.stock_lib
    elif args.sysroot:
        stock = os.path.join(args.sysroot, "system/lib/libbwc.so")
        if not os.path.exists(stock):
            stock = os.path.join(args.sysroot, "system/vendor/lib/libbwc.so")
    else:
        sys.stderr.write(
            "media-extract: set MTKOSS_media_STOCK_BWC_LIB, MTKOSS_SYSROOT or pass --stock-lib\n"
        )
        return 2

    try:
        image = Image(stock)
        try:
            profiles = extract_profiles(image)
        finally:
            image.close()
        os.makedirs(args.out_dir, exist_ok=True)
        write_if_changed(
            os.path.join(args.out_dir, "media_stock_generated.h"),
            emit_header(profiles),
        )
    except (OSError, ValueError) as exc:
        sys.stderr.write("media-extract: %s\n" % exc)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
