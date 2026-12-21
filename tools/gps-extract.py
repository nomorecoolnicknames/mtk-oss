#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Extract the stock GPS HAL's known combo-chip id table from the phone's binary.

The table exists only inside the closed gps.<platform>.so, so it is generated
from the user's own copy at build or test time and never stored in this
repository.

    tools/gps-extract.py --stock-module /path/to/gps.mt6737t.so --out-dir OUT
    tools/gps-extract.py --sysroot "$MTKOSS_SYSROOT" --platform mt6737t \
        --out-dir OUT

The device names the stock module in BoardConfig.mk as
MTKOSS_gps_STOCK_MODULE; the tests fall back to
$MTKOSS_SYSROOT/system/lib/hw/gps.<platform>.so.
"""

import argparse
import os
import re
import struct
import sys

from mtkoss_elf import ELFFile
from mtkoss_thumb import ThumbDecoder

CHIP_RE = re.compile(r"^0x[0-9a-fA-F]{4}$")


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
        raise ValueError("%s: no .plt/.rel.plt/.dynsym sections" % image.path)
    relocs = list(relplt.iter_relocations())
    if not relocs:
        raise ValueError("%s: empty .rel.plt" % image.path)
    header = 20
    stub_size = (plt["sh_size"] - header) // len(relocs)
    if stub_size <= 0 or header + stub_size * len(relocs) != plt["sh_size"]:
        raise ValueError("%s: unexpected PLT layout" % image.path)
    out = {}
    for index, reloc in enumerate(relocs):
        sym = dynsym.get_symbol(reloc["r_info_sym"])
        out[plt["sh_addr"] + header + index * stub_size] = sym.name
    return out


def thumb_pc(addr):
    return (addr + 4) & ~3


def resolve_strcmp_arg(insns, index, image):
    """Resolve the string passed in r1 to the strcmp call at insns[index]."""
    add_index = None
    for j in range(index - 1, max(index - 10, -1), -1):
        mnemonic = insns[j].mnemonic
        op_str = insns[j].op_str
        if mnemonic in ("add", "add.w") and op_str.replace(" ", "").startswith("r1,pc"):
            add_index = j
            break
    if add_index is None:
        return None
    for k in range(add_index - 1, max(add_index - 10, -1), -1):
        mnemonic = insns[k].mnemonic
        op_str = insns[k].op_str
        if mnemonic not in ("ldr", "ldr.w"):
            continue
        fields = [part.strip() for part in op_str.split(",")]
        if len(fields) < 2 or fields[0] != "r1" or "[pc" not in op_str:
            continue
        imm = parse_imm(op_str)
        if imm is None:
            return None
        literal = thumb_pc(insns[k].address) + imm
        try:
            offset = struct.unpack("<I", image.read(literal, 4))[0]
            target = (offset + thumb_pc(insns[add_index].address)) & 0xFFFFFFFF
            return image.cstring(target)
        except ValueError:
            return None
    return None


def extract_chipids(image):
    text = image.elf.get_section_by_name(".text")
    if text is None:
        raise ValueError("%s: no .text section" % image.path)
    plt = plt_symbols(image)
    wanted = {}
    for addr, name in plt.items():
        if name in ("property_get", "strcmp"):
            wanted[name] = addr
    if "property_get" not in wanted:
        # The stock HAL does not import property_get at all, so it cannot
        # read the combo-chip property and has no chip-id table to extract
        # (the M5c gps.mt6737m.so is like this: no property imports and no
        # 0xXXXX-shaped strings).  An empty table is the faithful
        # extraction.  A blob that DOES import property_get but yields no
        # strings below still fails loudly, so a heuristic miss cannot be
        # mistaken for an absent table.
        return []
    if "strcmp" not in wanted:
        raise ValueError("%s: strcmp PLT entry missing" % image.path)
    prop_plt = wanted["property_get"]
    strcmp_plt = wanted["strcmp"]

    md = ThumbDecoder(skipdata=True)
    insns = list(md.disasm(text.data(), text["sh_addr"]))
    prop_calls = [
        index
        for index, insn in enumerate(insns)
        if insn.mnemonic in ("bl", "blx") and parse_target(insn.op_str) == prop_plt
    ]
    if not prop_calls:
        raise ValueError("%s: no property_get call found" % image.path)

    found = []
    for index, insn in enumerate(insns):
        if insn.mnemonic not in ("bl", "blx") or parse_target(insn.op_str) != strcmp_plt:
            continue
        if not any(
            call - 0x40 <= insn.address <= call + 0x600
            for call in (insns[c].address for c in prop_calls)
        ):
            continue
        value = resolve_strcmp_arg(insns, index, image)
        if value is not None and CHIP_RE.match(value) and value not in found:
            found.append(value)
    if not found:
        raise ValueError("%s: no known chip id strings found near property_get" % image.path)
    return found


def emit_header(chipids):
    lines = [
        "// SPDX-License-Identifier: Apache-2.0",
        "/* Generated from the phone's stock GPS HAL by tools/gps-extract.py. */",
        "#ifndef MTKOSS_GPS_STOCK_GENERATED_H",
        "#define MTKOSS_GPS_STOCK_GENERATED_H",
        "",
        "static const char *const gps_stock_chipid_table[] = {",
    ]
    for value in chipids:
        lines.append('    "%s",' % value)
    if not chipids:
        # C has no zero-length arrays; GPS_STOCK_CHIPID_COUNT below is 0,
        # so the table is never indexed.
        lines.append("    0,")
    lines += [
        "};",
        "#define GPS_STOCK_CHIPID_COUNT %d" % len(chipids),
        "",
        "#endif /* MTKOSS_GPS_STOCK_GENERATED_H */",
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
    parser.add_argument("--stock-module", default=os.environ.get("MTKOSS_gps_STOCK_MODULE"))
    parser.add_argument("--sysroot", default=os.environ.get("MTKOSS_SYSROOT"))
    parser.add_argument("--platform", default=os.environ.get("MTKOSS_PLATFORM"))
    parser.add_argument("--out-dir", required=True)
    args = parser.parse_args()

    if args.stock_module:
        stock = args.stock_module
    elif args.sysroot and args.platform:
        stock = os.path.join(args.sysroot, "system/lib/hw/gps.%s.so" % args.platform)
    else:
        sys.stderr.write(
            "gps-extract: set MTKOSS_gps_STOCK_MODULE or --stock-module, "
            "or set MTKOSS_SYSROOT/MTKOSS_PLATFORM\n"
        )
        return 2

    try:
        image = Image(stock)
        try:
            chipids = extract_chipids(image)
        finally:
            image.close()
        os.makedirs(args.out_dir, exist_ok=True)
        write_if_changed(
            os.path.join(args.out_dir, "gps_stock_generated.h"),
            emit_header(chipids),
        )
    except (OSError, ValueError) as exc:
        sys.stderr.write("gps-extract: %s\n" % exc)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
