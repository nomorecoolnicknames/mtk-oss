#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Extract the GpuAuxIsSupportFormat answer table from a stock libgpu_aux.so.

Usage:
    graphics-aux-table.py [<libgpu_aux.so>] <format> ...

The table exists only inside the phone's stock libgpu_aux.so.  The file comes
from the path the device names in BoardConfig.mk as MTKOSS_graphics_GPU_AUX_LIB
(components/graphics/Android.mk reads it at build time, and the tests pass it
from MTKOSS_SYSROOT when the variable is not exported).  Without a library
argument the script checks $MTKOSS_graphics_GPU_AUX_LIB and then
$MTKOSS_SYSROOT/system/lib/libgpu_aux.so.  Each format is a number (0x..
accepted) or "null".  One "<format> <answer>" line is printed per input.  The
function is decoded from the ELF with tools/mtkoss_thumb.py and executed for
the requested buffer format values, so no vendor table is stored in the
repository.
"""

import os
import struct
import sys

from mtkoss_elf import ELFFile
from mtkoss_thumb import (
    ARM_OP_IMM,
    ARM_OP_MEM,
    ARM_OP_REG,
    ARM_REG_IP,
    ARM_REG_LR,
    ARM_REG_PC,
    ARM_REG_R0,
    ARM_REG_R1,
    ARM_REG_R2,
    ARM_REG_R3,
    ARM_REG_R4,
    ThumbDecoder,
)


def load_image(path):
    with open(path, "rb") as f:
        elf = ELFFile(f)
        sections = []
        for sec in elf.iter_sections():
            if sec["sh_type"] == "SHT_NOBITS":
                continue
            if sec["sh_addr"]:
                sections.append((sec["sh_addr"], sec["sh_addr"] + sec["sh_size"], sec.data()))
        dynsym = elf.get_section_by_name(".dynsym")
        func = None
        for sym in dynsym.iter_symbols():
            if sym.name == "GuiExtAuxIsSupportFormat":
                func = sym["st_value"] & ~1
                break
        if func is None:
            raise SystemExit("GuiExtAuxIsSupportFormat not found")
        return sections, func


def read_u32(sections, addr):
    for lo, hi, data in sections:
        if lo <= addr and addr + 4 <= hi:
            off = addr - lo
            return struct.unpack_from("<I", data, off)[0]
        if lo <= addr < hi:
            off = addr - lo
            return struct.unpack_from("<I", data, off - (off % 4))[0]
    raise ValueError("unmapped address 0x%x" % addr)


def get_reg(i, reg):
    return i.regs[reg] if reg in i.regs else 0


def set_reg(i, reg, val):
    if reg != ARM_REG_PC:
        i.regs[reg] = val & 0xFFFFFFFF


def operand_value(i, op, addr):
    if op.type == ARM_OP_IMM:
        return op.imm & 0xFFFFFFFF
    if op.type == ARM_OP_REG:
        if op.reg == ARM_REG_PC:
            return addr + 4
        return get_reg(i, op.reg)
    if op.type == ARM_OP_MEM:
        base = 0
        if op.mem.base == ARM_REG_PC:
            base = (addr + 4) & ~3
        else:
            base = get_reg(i, op.mem.base)
        idx = 0
        if op.mem.index:
            idx = get_reg(i, op.mem.index) * op.mem.scale
        return (base + idx + op.mem.disp) & 0xFFFFFFFF
    return 0


def set_flags_sub(i, a, b):
    r = (a - b) & 0xFFFFFFFF
    i.c = a >= b
    i.z = r == 0
    i.n = bool(r & 0x80000000)
    i.v = bool((((a ^ b) & (a ^ r)) & 0x80000000))


def set_flags_add(i, a, b, carry=0):
    full = a + b + carry
    r = full & 0xFFFFFFFF
    i.c = full > 0xFFFFFFFF
    i.z = r == 0
    i.n = bool(r & 0x80000000)
    i.v = bool((((a ^ r) & (b ^ r)) & 0x80000000))


def cond_true(i, cond):
    if cond == "eq":
        return i.z
    if cond == "ne":
        return not i.z
    if cond == "ls":
        return (not i.c) or i.z
    if cond == "hi":
        return i.c and not i.z
    if cond == "lo" or cond == "cc":
        return not i.c
    if cond == "hs" or cond == "cs":
        return i.c
    if cond == "mi":
        return i.n
    if cond == "pl":
        return not i.n
    if cond == "vs":
        return i.v
    if cond == "vc":
        return not i.v
    if cond == "ge":
        return i.n == i.v
    if cond == "lt":
        return i.n != i.v
    if cond == "gt":
        return (not i.z) and (i.n == i.v)
    if cond == "le":
        return i.z or (i.n != i.v)
    if cond == "al":
        return True
    raise ValueError("unsupported condition " + cond)


# Condition suffixes the decoder appends to mnemonics inside IT blocks
# (mtkoss_thumb._COND_NAMES plus "al").
COND_SUFFIXES = ("eq", "ne", "hs", "lo", "mi", "pl", "vs", "vc",
                 "hi", "ls", "ge", "lt", "gt", "le", "al")

# Base mnemonics this emulator dispatches on.  A condition suffix is only
# stripped when what remains is one of these, so that plain mnemonics that
# happen to end in condition letters (e.g. "movs" ending in "vs") are not
# misread as conditional.
KNOWN_BASES = frozenset((
    "ldr", "str", "mov", "movs", "movw", "movt", "cmp", "add", "adds",
    "sub", "subs", "rsb", "rsbs", "adc", "adcs", "orr", "orrs", "mvn",
    "mvns", "bic", "bics", "and", "ands", "orn", "orns", "eor", "eors",
    "sbc", "sbcs", "tst", "teq", "b", "bx", "cbz", "cbnz", "nop", "push",
    "pop",
))


def split_mnemonic(mn):
    """Split a decoder mnemonic into (base, condition or None).

    Inside an IT block the decoder inserts the condition into the mnemonic
    (before a ".w" width suffix), e.g. "orrne.w", "movtne", "bxlo", "bls".
    The width suffix carries no meaning for this emulator and is dropped.
    """
    core = mn
    if core.endswith(".w") or core.endswith(".n"):
        core = core[:-2]
    for cond in COND_SUFFIXES:
        if core.endswith(cond) and core[:-len(cond)] in KNOWN_BASES:
            return core[:-len(cond)], cond
    return core, None


def decode_span(sections, start, span=0x1000):
    """Decode one continuous stream from start into {address: Instruction}.

    The decoder only tracks IT-block state within a single disasm stream, so
    the whole span must be decoded in one call; decoding one instruction at
    a time would lose the conditions of the instructions inside IT blocks.
    """
    for lo, hi, data in sections:
        if lo <= start < hi:
            off = start - lo
            end = min(hi, start + span)
            code = data[off:off + (end - start)]
            break
    else:
        raise SystemExit("start 0x%x not in image" % start)
    md = ThumbDecoder(skipdata=True, detail=True)
    insns = {}
    for ins in md.disasm(code, start):
        insns[ins.address] = ins
    return insns


class Machine:
    pass


def run(sections, start, fmt):
    insns = decode_span(sections, start)
    m = Machine()
    m.regs = {ARM_REG_R0: 0 if fmt is None else 0x1000, ARM_REG_R1: 0, ARM_REG_R2: 0,
              ARM_REG_R3: 0, ARM_REG_R4: 0, ARM_REG_IP: 0, ARM_REG_LR: 0xFFFFFFFF,
              ARM_REG_PC: start}
    m.c = m.z = m.n = m.v = False
    m.mem = {}
    if fmt is not None:
        m.mem[0x1000 + 0x2C] = fmt & 0xFFFFFFFF

    pc = start
    for _ in range(200):
        ins = insns.get(pc)
        if ins is None:
            raise SystemExit("pc 0x%x outside the decoded span" % pc)
        mn = ins.mnemonic
        ops = ins.operands
        nxt = pc + ins.size
        if mn == ".byte":
            raise ValueError("data byte executed at 0x%x" % pc)
        if mn.startswith("it"):
            # The IT instruction itself; the conditions of the block's
            # instructions are already in their mnemonics.
            pc = nxt
            continue
        base, cond = split_mnemonic(mn)
        if cond is not None and not cond_true(m, cond):
            # Skipped instruction: no register, memory or flag update.
            pc = nxt
            continue
        if base in ("cbz", "cbnz"):
            reg = ops[0].reg
            imm = ops[1].imm if ops[1].type == ARM_OP_IMM else ops[1].mem.disp
            zero = get_reg(m, reg) == 0
            if zero == (base == "cbz"):
                nxt = imm
        elif base == "b":
            if ops:
                nxt = ops[0].imm
        elif base == "bx":
            reg = ops[0].reg
            if reg == ARM_REG_LR:
                return get_reg(m, ARM_REG_R0)
            raise ValueError("unsupported bx reg")
        elif base == "ldr":
            dst = ops[0].reg
            addr = operand_value(m, ops[1], pc)
            if ops[1].type == ARM_OP_MEM and ops[1].mem.base != ARM_REG_PC:
                val = m.mem.get(addr, 0)
            else:
                val = read_u32(sections, addr)
            set_reg(m, dst, val)
        elif base == "bic" or base == "bics":
            dst = ops[0].reg
            a = get_reg(m, ops[1].reg)
            b = operand_value(m, ops[2], pc)
            set_reg(m, dst, a & (~b & 0xFFFFFFFF))
        elif base in ("movw", "movs", "mov"):
            dst = ops[0].reg
            if len(ops) == 2:
                val = operand_value(m, ops[1], pc)
            else:
                val = get_reg(m, ops[1].reg)
                if len(ops) > 2 and ops[1].type == ARM_OP_REG and ops[2].type == ARM_OP_IMM:
                    val = get_reg(m, ops[2].reg) if ops[2].type == ARM_OP_REG else ops[2].imm
            set_reg(m, dst, val)
        elif base == "movt":
            dst = ops[0].reg
            imm = operand_value(m, ops[1], pc)
            set_reg(m, dst, (get_reg(m, dst) & 0xFFFF) | ((imm & 0xFFFF) << 16))
        elif base == "cmp":
            a = operand_value(m, ops[0], pc)
            b = operand_value(m, ops[1], pc)
            set_flags_sub(m, a, b)
        elif base in ("add", "adds"):
            dst = ops[0].reg
            if len(ops) == 2:
                a = get_reg(m, dst)
                b = operand_value(m, ops[1], pc)
            else:
                a = operand_value(m, ops[1], pc)
                b = operand_value(m, ops[2], pc)
            r = (a + b) & 0xFFFFFFFF
            set_reg(m, dst, r)
            if base == "adds":
                set_flags_add(m, a, b)
        elif base in ("sub", "subs"):
            dst = ops[0].reg
            if len(ops) == 2:
                a = get_reg(m, dst)
                b = operand_value(m, ops[1], pc)
            else:
                a = operand_value(m, ops[1], pc)
                b = operand_value(m, ops[2], pc)
            r = (a - b) & 0xFFFFFFFF
            set_reg(m, dst, r)
            if base == "subs":
                set_flags_sub(m, a, b)
        elif base in ("rsb", "rsbs"):
            dst = ops[0].reg
            if len(ops) == 2:
                a = 0
                b = get_reg(m, ops[1].reg)
            else:
                a = operand_value(m, ops[1], pc)
                b = operand_value(m, ops[2], pc)
            r = (b - a) & 0xFFFFFFFF
            set_reg(m, dst, r)
            if base == "rsbs":
                set_flags_sub(m, b, a)
        elif base in ("adc", "adcs"):
            dst = ops[0].reg
            if len(ops) == 2:
                a = get_reg(m, dst)
                b = operand_value(m, ops[1], pc)
            else:
                a = operand_value(m, ops[1], pc)
                b = operand_value(m, ops[2], pc)
            r = (a + b + (1 if m.c else 0)) & 0xFFFFFFFF
            set_reg(m, dst, r)
            if base == "adcs":
                set_flags_add(m, a, b, 1 if m.c else 0)
        elif base in ("orr", "orrs"):
            dst = ops[0].reg
            if len(ops) == 2:
                a = get_reg(m, dst)
                b = operand_value(m, ops[1], pc)
            else:
                a = operand_value(m, ops[1], pc)
                b = operand_value(m, ops[2], pc)
            set_reg(m, dst, (a | b) & 0xFFFFFFFF)
        elif base in ("mvn", "mvns"):
            dst = ops[0].reg
            b = operand_value(m, ops[1], pc)
            set_reg(m, dst, (~b) & 0xFFFFFFFF)
        elif base == "nop":
            pass
        else:
            raise ValueError("unsupported instruction %s %s at 0x%x" % (mn, ins.op_str, pc))
        pc = nxt
    raise SystemExit("function did not return")


def main(argv):
    if len(argv) < 2:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    if os.path.isfile(argv[1]) or argv[1].endswith(".so"):
        lib = argv[1]
        formats = argv[2:]
    else:
        lib = os.environ.get("MTKOSS_graphics_GPU_AUX_LIB")
        if not lib:
            root = os.environ.get("MTKOSS_SYSROOT")
            if not root:
                print("set MTKOSS_graphics_GPU_AUX_LIB or MTKOSS_SYSROOT or pass libgpu_aux.so",
                      file=sys.stderr)
                return 2
            lib = os.path.join(root, "system/lib/libgpu_aux.so")
        formats = argv[1:]
    if not formats:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    sections, start = load_image(lib)
    for arg in formats:
        if arg == "null":
            value = 0
        else:
            value = int(arg, 0)
        ans = run(sections, start, value)
        print("%s %d" % (arg, ans & 0xFFFFFFFF))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
