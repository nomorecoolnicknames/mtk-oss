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
function is decoded from the ELF with capstone and executed for the requested
buffer format values, so no vendor table is stored in the repository.
"""

import os
import struct
import sys

from capstone import CS_ARCH_ARM, CS_MODE_THUMB, Cs
from capstone.arm import (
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
)
from mtkoss_elf import ELFFile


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
    if cond == "ge":
        return i.n == i.v
    if cond == "lt":
        return i.n != i.v
    raise ValueError("unsupported condition " + cond)


class Machine:
    pass


def run(sections, start, fmt):
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    md.detail = True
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
        code = b""
        for lo, hi, data in sections:
            if lo <= pc < hi:
                code = data[pc - lo : pc - lo + 4]
                break
        if len(code) < 2:
            raise SystemExit("pc 0x%x not in image" % pc)
        insns = list(md.disasm(code, pc, 1))
        if not insns:
            raise SystemExit("cannot decode at 0x%x" % pc)
        ins = insns[0]
        mn = ins.mnemonic
        ops = ins.operands
        nxt = pc + ins.size
        if mn.startswith("cb"):
            reg = ops[0].reg
            imm = ops[1].imm if ops[1].type == ARM_OP_IMM else ops[1].mem.disp
            if get_reg(m, reg) == 0:
                nxt = imm
        elif mn.startswith("b") and mn != "bic":
            if mn == "b" or mn == "bx":
                if mn == "bx":
                    reg = ops[0].reg
                    if reg == ARM_REG_LR:
                        return get_reg(m, ARM_REG_R0)
                    raise ValueError("unsupported bx reg")
                if ops:
                    nxt = ops[0].imm
            else:
                cond = mn.lstrip("b")
                if cond_true(m, cond) and ops:
                    nxt = ops[0].imm
        elif mn == "ldr":
            dst = ops[0].reg
            addr = operand_value(m, ops[1], pc)
            if ops[1].type == ARM_OP_MEM and ops[1].mem.base != ARM_REG_PC:
                val = m.mem.get(addr, 0)
            else:
                val = read_u32(sections, addr)
            set_reg(m, dst, val)
        elif mn == "bic":
            dst = ops[0].reg
            a = get_reg(m, ops[1].reg)
            b = operand_value(m, ops[2], pc)
            set_reg(m, dst, a & (~b & 0xFFFFFFFF))
        elif mn == "movw" or mn == "movs" or mn == "mov":
            dst = ops[0].reg
            if len(ops) == 2:
                val = operand_value(m, ops[1], pc)
            else:
                val = get_reg(m, ops[1].reg)
                if len(ops) > 2 and ops[1].type == ARM_OP_REG and ops[2].type == ARM_OP_IMM:
                    val = get_reg(m, ops[2].reg) if ops[2].type == ARM_OP_REG else ops[2].imm
            set_reg(m, dst, val)
        elif mn == "cmp":
            a = operand_value(m, ops[0], pc)
            b = operand_value(m, ops[1], pc)
            set_flags_sub(m, a, b)
        elif mn in ("add", "adds", "add.w", "adds.w"):
            dst = ops[0].reg
            if len(ops) == 2:
                a = get_reg(m, dst)
                b = operand_value(m, ops[1], pc)
            else:
                a = operand_value(m, ops[1], pc)
                b = operand_value(m, ops[2], pc)
            r = (a + b) & 0xFFFFFFFF
            set_reg(m, dst, r)
            if mn.endswith("s") or mn.endswith("s.w"):
                set_flags_add(m, a, b)
        elif mn in ("sub", "subs", "sub.w", "subs.w"):
            dst = ops[0].reg
            if len(ops) == 2:
                a = get_reg(m, dst)
                b = operand_value(m, ops[1], pc)
            else:
                a = operand_value(m, ops[1], pc)
                b = operand_value(m, ops[2], pc)
            r = (a - b) & 0xFFFFFFFF
            set_reg(m, dst, r)
            if mn.endswith("s") or mn.endswith("s.w"):
                set_flags_sub(m, a, b)
        elif mn in ("rsb", "rsbs", "rsb.w", "rsbs.w"):
            dst = ops[0].reg
            if len(ops) == 2:
                a = 0
                b = get_reg(m, ops[1].reg)
            else:
                a = operand_value(m, ops[1], pc)
                b = operand_value(m, ops[2], pc)
            r = (b - a) & 0xFFFFFFFF
            set_reg(m, dst, r)
            if mn.endswith("s") or mn.endswith("s.w"):
                set_flags_sub(m, b, a)
        elif mn in ("adc", "adc.w"):
            dst = ops[0].reg
            if len(ops) == 2:
                a = get_reg(m, dst)
                b = operand_value(m, ops[1], pc)
            else:
                a = operand_value(m, ops[1], pc)
                b = operand_value(m, ops[2], pc)
            r = (a + b + (1 if m.c else 0)) & 0xFFFFFFFF
            set_reg(m, dst, r)
            if mn.endswith("s") or mn.endswith("s.w"):
                set_flags_add(m, a, b, 1 if m.c else 0)
        elif mn in ("nop", "movs"):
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
