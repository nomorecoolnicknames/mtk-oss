#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Extract the stock libbwc.so profile tables from the phone's binary.

The BWC profile entries (per table: id, name, platform SMI/EMI scenario and
default SMI/EMI scenario) exist only inside the closed libbwc.so. The profile
count comes from the exported profileSetting/defaultProfileSetting data
symbols (16 bytes per entry), and the initializer is identified by checking
that its BWCProfile constructor calls write exactly those two tables in
order. The tables are generated from the user's own copy at build or test
time and never stored in this repository.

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

    # Dynamic relocations that decide what a word of memory holds at load
    # time. R_ARM_RELATIVE keeps the file content (the addend); R_ARM_GLOB_DAT
    # and R_ARM_ABS32 take the value from the named dynamic symbol, which the
    # file leaves zero. Without this a GOT slot read through a register
    # resolves to 0 and every table base pointer comes out wrong.
    R_ARM_ABS32 = 2
    R_ARM_GLOB_DAT = 21
    R_ARM_RELATIVE = 23

    def _reloc_map(self):
        if hasattr(self, "_relocs"):
            return self._relocs
        self._relocs = {}
        dynsym = self.dynamic_symbols()
        for secname in (".rel.dyn", ".rel.plt"):
            section = self.elf.get_section_by_name(secname)
            if section is None:
                continue
            for rel in section.iter_relocations():
                r_type = rel["r_info_type"]
                if r_type not in (self.R_ARM_ABS32, self.R_ARM_GLOB_DAT, self.R_ARM_RELATIVE):
                    continue
                name = None
                if r_type != self.R_ARM_RELATIVE:
                    name = dynsym.get_symbol(rel["r_info_sym"]).name
                self._relocs[rel["r_offset"]] = (r_type, name)
        return self._relocs

    def read32_reloc(self, vaddr):
        """The 32-bit word at vaddr as the loaded library would see it."""
        reloc = self._reloc_map().get(vaddr)
        try:
            raw = self.read32(vaddr)
        except ValueError:
            raw = None
        if reloc is None:
            if raw is None:
                raise ValueError("%s: address 0x%x is not file-backed" % (self.path, vaddr))
            return raw
        r_type, name = reloc
        if r_type == self.R_ARM_RELATIVE or raw is None:
            if raw is None:
                raise ValueError("%s: address 0x%x is not file-backed" % (self.path, vaddr))
            return raw
        for sym in self.dynamic_symbols().iter_symbols():
            if sym.name == name:
                if r_type == self.R_ARM_GLOB_DAT:
                    return sym["st_value"]
                return (sym["st_value"] + raw) & 0xFFFFFFFF
        return raw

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

    def read32(vaddr):
        try:
            return image.read32_reloc(vaddr)
        except ValueError:
            return 0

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
                setreg(dst, read32(literal))
            elif mem.base == ARM_REG_SP:
                off = mem.disp // 4
                value = stack[off] if 0 <= off < len(stack) else 0
                setreg(dst, value)
            else:
                base = getreg(mem.base)
                # mem.index is a register number; r0 is a valid index register,
                # so test for None, not truthiness.
                index = getreg(mem.index) * mem.scale if mem.index is not None else 0
                addr = (base + index + mem.disp) & 0xFFFFFFFF
                setreg(dst, read32(addr))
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
                        getreg(ARM_REG_R0),
                        getreg(ARM_REG_R1) & 0xFFFFFFFF,
                        getreg(ARM_REG_R2),
                        getreg(ARM_REG_R3),
                        stack[0] if stack else 0,
                    )
                )
            continue

    return calls


TABLE_SYMBOLS = ("profileSetting", "defaultProfileSetting")
PROFILE_STRUCT_SIZE = 16  # int id, char* name, int smi, char* emi


def find_table_symbols(image):
    """The two profile tables are exported data symbols; their sizes give the
    profile count (16 bytes per BWCProfile)."""
    tables = {}
    for sym in image.dynamic_symbols().iter_symbols():
        if sym.name in TABLE_SYMBOLS:
            tables[sym.name] = (sym["st_value"], sym["st_size"])
    missing = [n for n in TABLE_SYMBOLS if n not in tables]
    if missing:
        raise ValueError("%s: no dynamic symbol %s" % (image.path, " or ".join(missing)))
    (plat_addr, plat_size), (def_addr, def_size) = (
        tables["profileSetting"],
        tables["defaultProfileSetting"],
    )
    if plat_size != def_size or plat_size % PROFILE_STRUCT_SIZE or plat_size == 0:
        raise ValueError(
            "%s: profile table sizes %d and %d are not equal multiples of %d"
            % (image.path, plat_size, def_size, PROFILE_STRUCT_SIZE)
        )
    return (plat_addr, def_addr), plat_size // PROFILE_STRUCT_SIZE


def extract_profiles(image):
    ctor_sym = image.find_symbol(CTOR_NAMES)
    ctor_targets = {ctor_sym["st_value"] & ~1}
    plt = plt_symbols(image)
    ctor_plt = {addr for addr, name in plt.items() if name in CTOR_NAMES}
    if not ctor_plt:
        raise ValueError("%s: BWCProfile constructor is not called through .plt" % image.path)

    (plat_addr, def_addr), count = find_table_symbols(image)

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
        if len(calls) != 2 * count:
            continue
        # The initializer must construct profileSetting[0..count) and then
        # defaultProfileSetting[0..count), in order, 16 bytes per entry. This
        # identifies the right init function by the exported symbols, not by
        # a per-phone call count or offset.
        ok = True
        for i, call in enumerate(calls):
            base = plat_addr if i < count else def_addr
            if call[0] != base + PROFILE_STRUCT_SIZE * (i % count):
                ok = False
                break
        if ok:
            tables.append(calls)

    if len(tables) != 1:
        raise ValueError(
            "%s: expected one BWC profile initializer for %d profiles, found %d"
            % (image.path, count, len(tables))
        )
    calls = tables[0]
    profiles = []
    for i in range(count):
        plat = calls[i]
        default = calls[count + i]
        entry = {"index": i}
        for tag, call in (("platform", plat), ("default", default)):
            _, rec_id, name_addr, smi, emi_addr = call
            if not 0 <= rec_id < count:
                raise ValueError(
                    "%s: %s table entry %d has out-of-range profile id %d"
                    % (image.path, tag, i, rec_id)
                )
            try:
                name = image.cstring(name_addr) if name_addr else None
            except ValueError:
                name = None
            if not name:
                raise ValueError(
                    "%s: %s table entry %d has no readable name" % (image.path, tag, i)
                )
            emi = None
            if emi_addr:
                try:
                    emi = image.cstring(emi_addr)
                except ValueError:
                    raise ValueError(
                        "%s: %s table entry %d has an unreadable EMI string at 0x%x"
                        % (image.path, tag, i, emi_addr)
                    )
            entry[tag + "_id"] = rec_id
            entry[tag + "_name"] = name
            entry[tag + "_smi"] = struct.unpack("<i", struct.pack("<I", smi))[0]
            entry[tag + "_emi"] = emi
        profiles.append(entry)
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
        "    int platform_id;",
        "    const char *platform_name;",
        "    int platform_smi;",
        "    const char *platform_emi;",
        "    int default_id;",
        "    const char *default_name;",
        "    int default_smi;",
        "    const char *default_emi;",
        "};",
        "",
        "static const struct media_bwc_profile media_bwc_profiles[] = {",
    ]
    for p in profiles:
        lines.append(
            "    {%d, %s, %d, %s, %d, %s, %d, %s},"
            % (
                p["platform_id"],
                c_string(p["platform_name"]),
                p["platform_smi"],
                c_string(p["platform_emi"]),
                p["default_id"],
                c_string(p["default_name"]),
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
