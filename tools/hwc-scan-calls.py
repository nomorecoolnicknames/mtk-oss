#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""List the ioctl() call sites of an AArch64 ELF and decode each cmd word.

Usage:
    tools/hwc-scan-calls.py <file.so>

The stock hwcomposer of the mt6735-k4.9 device is an ELF64 blob, so the
k3.18-era byte-pattern extractor (tools/hwc-extract-ioctls.py, which looks
for words built from a fixed size table) cannot say which commands it
actually issues.  This scanner resolves the PLT stub of ioctl() through
the GOT slot each stub loads, finds every `bl` to that stub, and walks
backwards over the movz/movk chain that materialises w1 (the cmd
argument).  Nothing is looked up by offset: the vocabulary is found by
content, and the call-site addresses it prints are evidence citations,
not inputs.

Output, one line per call site:
    <va> <plt-symbol> cmd=0x<word> <decoded>
followed by a "unique cmd words:" summary.  Exit status 0 always; the
caller judges the vocabulary.

Requires python3 with capstone and pyelftools.
"""

import sys

from elftools.elf.elffile import ELFFile
from capstone import Cs, CS_ARCH_ARM64, CS_MODE_LITTLE_ENDIAN
from capstone.arm64 import ARM64_OP_IMM, ARM64_OP_MEM, ARM64_OP_REG


def plt_stubs(elf, md):
    """Map each PLT stub address to its symbol name via its GOT slot."""
    plt = elf.get_section_by_name('.plt')
    relplt = elf.get_section_by_name('.rela.plt') or elf.get_section_by_name('.rel.plt')
    dynsym = elf.get_section_by_name('.dynsym')
    if plt is None or relplt is None or dynsym is None:
        return {}
    got2name = {}
    for rel in relplt.iter_relocations():
        got2name[rel['r_offset']] = dynsym.get_symbol(rel['r_info_sym']).name
    stub2name = {}
    pdata, paddr = plt.data(), plt['sh_addr']
    for off in range(0, len(pdata) - 16, 16):
        ins = list(md.disasm(pdata[off:off + 16], paddr + off))
        adrp = ldr = None
        for i in ins:
            if i.mnemonic == 'adrp' and i.operands[1].type == ARM64_OP_IMM:
                adrp = i.operands[1].imm
            elif (i.mnemonic == 'ldr' and len(i.operands) >= 2
                  and i.operands[1].type == ARM64_OP_MEM
                  and i.reg_name(i.operands[1].mem.base) == 'x16'):
                ldr = i.operands[1].mem.disp
        if adrp is not None and ldr is not None and adrp + ldr in got2name:
            stub2name[paddr + off] = got2name[adrp + ldr]
    return stub2name


def cmd_at(insns, idx):
    """Reconstruct w1 (ioctl's cmd argument) at the bl in insns[idx].

    Walking backwards, the latest write to w1 wins per bit; earlier
    writes only fill bits not yet determined.  movz (capstone prints the
    shift-0 form as `mov`) writes all 32 bits, movk writes 16.
    """
    val, mask = 0, 0
    for j in range(idx - 1, max(idx - 30, -1), -1):
        p = insns[j]
        is_movz = (p.mnemonic == 'movz'
                   or (p.mnemonic == 'mov' and len(p.operands) >= 2
                       and p.operands[1].type == ARM64_OP_IMM))
        if not (is_movz or p.mnemonic == 'movk'):
            if p.mnemonic == 'mov' and p.op_str.startswith('w1,'):
                return None  # register copy: not tracked
            continue
        ops = p.operands
        if p.reg_name(ops[0].reg) not in ('w1', 'x1'):
            continue
        if ops[1].type != ARM64_OP_IMM:
            return None
        imm = ops[1].imm
        shift = ops[1].shift.value if ops[1].shift.type else 0
        m = 0xffff << shift if p.mnemonic == 'movk' else 0xffffffff
        cand = (imm & 0xffff) << shift
        fill = m & ~mask
        val = (val & ~fill) | (cand & fill)
        mask |= m
        if mask == 0xffffffff:
            return val & 0xffffffff
    return None


def decode(w):
    d = (w >> 30) & 3
    size = (w >> 16) & 0x3fff
    typ = (w >> 8) & 0xff
    nr = w & 0xff
    dname = {0: '_IO', 1: '_IOW', 2: '_IOR', 3: '_IOWR'}[d]
    if 32 <= typ < 127:
        return f"{dname}('{chr(typ)}',{nr},{size})"
    return f"{dname}(type=0x{typ:02x},{nr},{size})"


def main(path):
    with open(path, 'rb') as f:
        elf = ELFFile(f)
        if elf.elfclass != 64 or elf['e_machine'] != 'EM_AARCH64':
            sys.exit(f"{path}: not an AArch64 ELF64 file")
        md = Cs(CS_ARCH_ARM64, CS_MODE_LITTLE_ENDIAN)
        md.detail = True
        md.skipdata = True
        stub2name = plt_stubs(elf, md)
        text = elf.get_section_by_name('.text')
        insns = list(md.disasm(text.data(), text['sh_addr']))

    words = {}
    for idx, ins in enumerate(insns):
        if ins.mnemonic != 'bl':
            continue
        target = next((op.imm for op in ins.operands
                       if op.type == ARM64_OP_IMM), None)
        name = stub2name.get(target, '')
        if 'ioctl' not in name:
            continue
        w = cmd_at(insns, idx)
        if w is None:
            print(f"{ins.address:#x} {name} cmd=? (not reconstructed)")
            continue
        print(f"{ins.address:#x} {name} cmd={w:#010x} {decode(w)}")
        words.setdefault(w, decode(w))
    print("unique cmd words:")
    for w in sorted(words):
        print(f"  {w:#010x} {words[w]}")


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
