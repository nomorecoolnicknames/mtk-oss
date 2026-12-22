# SPDX-License-Identifier: Apache-2.0
"""Small Thumb/Thumb-2 decoder for the build-time extractors.

Only the instructions the extractors in this directory decode are implemented.
Every other encoding raises UnsupportedInstruction (the generators that scan
data use skipdata=True, which keeps the stream aligned and yields a .byte
pseudo-instruction).  ARM state is not needed by any extractor and is not
decoded.

The encodings follow the ARM Architecture Reference Manual, ARMv7-A and ARMv7-R
edition (DDI 0406C):
  A7.7.2  16-bit Thumb instruction encoding
  A7.7.3  32-bit Thumb instruction encoding
  A7.7.4  Modified immediate constants in Thumb instructions
Instruction names and operand syntax match the capstone ARM/Thumb printer for
the encodings implemented here, so the extractor output is unchanged.
"""

import struct


class UnsupportedInstruction(ValueError):
    pass


# Operand types and register numbers.  The names mirror capstone.arm so the
# generators keep their existing operand checks.
ARM_OP_REG = 1
ARM_OP_IMM = 2
ARM_OP_MEM = 3

ARM_REG_R0 = 0
ARM_REG_R1 = 1
ARM_REG_R2 = 2
ARM_REG_R3 = 3
ARM_REG_R4 = 4
ARM_REG_R5 = 5
ARM_REG_R6 = 6
ARM_REG_R7 = 7
ARM_REG_R8 = 8
ARM_REG_R9 = 9
ARM_REG_R10 = 10
ARM_REG_R11 = 11
ARM_REG_R12 = 12
ARM_REG_IP = ARM_REG_R12
ARM_REG_SP = 13
ARM_REG_LR = 14
ARM_REG_PC = 15

_REG_NAMES = (
    "r0", "r1", "r2", "r3", "r4", "r5", "r6", "r7",
    "r8", "sb", "sl", "fp", "ip", "sp", "lr", "pc",
)

_COND_NAMES = (
    "eq", "ne", "hs", "lo", "mi", "pl", "vs", "vc",
    "hi", "ls", "ge", "lt", "gt", "le",
)


class Memory(object):
    __slots__ = ("base", "index", "scale", "disp")

    def __init__(self, base, index, scale, disp):
        self.base = base
        self.index = index
        self.scale = scale
        self.disp = disp


class Operand(object):
    __slots__ = ("type", "reg", "imm", "mem")

    def __init__(self, type, reg=None, imm=None, mem=None):
        self.type = type
        self.reg = reg
        self.imm = imm
        self.mem = mem


class Instruction(object):
    __slots__ = ("address", "size", "bytes", "mnemonic", "op_str", "operands")

    def __init__(self, address, raw, mnemonic, op_str, operands):
        self.address = address
        self.size = len(raw)
        self.bytes = raw
        self.mnemonic = mnemonic
        self.op_str = op_str
        self.operands = operands


def _reg(r):
    return Operand(ARM_OP_REG, reg=r)


def _imm(value):
    return Operand(ARM_OP_IMM, imm=value)


def _mem(base, index, scale, disp):
    return Operand(ARM_OP_MEM, mem=Memory(base, index, scale, disp))


def _fmt_num(value):
    if value < 0:
        if -value < 10:
            return "-%d" % -value
        return "-0x%x" % -value
    if value < 10:
        return str(value)
    return "0x%x" % value


def _fmt_target(address):
    return "#0x%x" % (address & 0xFFFFFFFF)


def _fmt_mem_disp(disp):
    if disp < 0:
        return "-0x%x" % -disp
    return _fmt_num(disp)


def _mem_text(base, index, disp):
    if index is not None:
        return "[%s, %s]" % (_REG_NAMES[base], _REG_NAMES[index])
    if disp != 0 or base == ARM_REG_PC:
        return "[%s, #%s]" % (_REG_NAMES[base], _fmt_mem_disp(disp))
    return "[%s]" % _REG_NAMES[base]


def _op_str_imm(reg, value):
    return "%s, #%s" % (_REG_NAMES[reg], _fmt_num(value))


def _op_str_mem(reg, base, index, disp):
    return "%s, %s" % (_REG_NAMES[reg], _mem_text(base, index, disp))


def _op_str_branch(target):
    return _fmt_target(target)


def _op_str_regs(regs):
    return "{%s}" % ", ".join(_REG_NAMES[r] for r in regs)


def _sext(value, bits):
    sign = 1 << (bits - 1)
    return (value & (sign - 1)) - (value & sign)


def _signed32(value):
    value &= 0xFFFFFFFF
    return value - 0x100000000 if value & 0x80000000 else value


def _ror32(value, amount):
    amount &= 31
    if amount == 0:
        return value & 0xFFFFFFFF
    return ((value >> amount) | (value << (32 - amount))) & 0xFFFFFFFF


def _thumb_expand_imm(imm12):
    # ARM ARM A7.7.4, Modified immediate constants in Thumb instructions.
    imm12 &= 0xFFF
    if (imm12 & 0xC00) == 0:
        mode = (imm12 >> 8) & 0x3
        value = imm12 & 0xFF
        if mode == 0:
            return value
        if mode == 1:
            return (value << 16) | value
        if mode == 2:
            return (value << 24) | (value << 8)
        return (value << 24) | (value << 16) | (value << 8) | value
    unrotated = 0x80 | (imm12 & 0x7F)
    rotation = (imm12 >> 7) & 0x1F
    return _ror32(unrotated, rotation)


def _reg_list(mask):
    return [r for r in range(16) if mask & (1 << r)]


def _decode16(hw, raw, address):
    # 16-bit Thumb encodings: ARM ARM A7.7.2.

    # Format 1 (bits 15:13 = 000): shift by immediate handled by A7.7.2
    # Format 2 (bits 15:11 = 00011): add/subtract register/immediate3.
    if (hw & 0xF800) == 0x1800:
        op = (hw >> 9) & 0x3
        rn = (hw >> 3) & 0x7
        rd = hw & 0x7
        if op & 1:
            mnemonic = "subs"
        else:
            mnemonic = "adds"
        if op < 2:
            rm = (hw >> 6) & 0x7
            return Instruction(address, raw, mnemonic,
                               "%s, %s, %s" % (_REG_NAMES[rd], _REG_NAMES[rn],
                                               _REG_NAMES[rm]),
                               [_reg(rd), _reg(rn), _reg(rm)])
        imm3 = (hw >> 6) & 0x7
        return Instruction(address, raw, mnemonic,
                           "%s, %s, #%s" % (_REG_NAMES[rd], _REG_NAMES[rn],
                                            _fmt_num(imm3)),
                           [_reg(rd), _reg(rn), _imm(imm3)])

    # Format 3 (bits 15:11 = 00100..00111): move/compare/add/subtract imm8.
    imm8 = hw & 0xFF
    if (hw & 0xF800) == 0x2000:
        rd = (hw >> 8) & 0x7
        return Instruction(address, raw, "movs", _op_str_imm(rd, imm8),
                           [_reg(rd), _imm(imm8)])
    if (hw & 0xF800) == 0x2800:
        rn = (hw >> 8) & 0x7
        return Instruction(address, raw, "cmp", _op_str_imm(rn, imm8),
                           [_reg(rn), _imm(imm8)])
    if (hw & 0xF800) == 0x3000:
        rd = (hw >> 8) & 0x7
        return Instruction(address, raw, "adds", _op_str_imm(rd, imm8),
                           [_reg(rd), _imm(imm8)])
    if (hw & 0xF800) == 0x3800:
        rd = (hw >> 8) & 0x7
        return Instruction(address, raw, "subs", _op_str_imm(rd, imm8),
                           [_reg(rd), _imm(imm8)])

    # Format 6 (bits 15:11 = 01001): load word from PC-relative literal.
    if (hw & 0xF800) == 0x4800:
        rd = (hw >> 8) & 0x7
        disp = (hw & 0xFF) << 2
        return Instruction(address, raw, "ldr",
                           "%s, [pc, #%s]" % (_REG_NAMES[rd], _fmt_num(disp)),
                           [_reg(rd), _mem(ARM_REG_PC, None, 1, disp)])

    # Format 4 (bits 15:10 = 010000): data processing (register).
    if (hw & 0xFC00) == 0x4000:
        op = (hw >> 6) & 0xF
        rn = hw & 0x7
        rm = (hw >> 3) & 0x7
        if op == 0xA:  # CMP (register) T1
            return Instruction(address, raw, "cmp",
                               "%s, %s" % (_REG_NAMES[rn], _REG_NAMES[rm]),
                               [_reg(rn), _reg(rm)])
        raise UnsupportedInstruction("unsupported data-processing register 0x%04x at 0x%x"
                                     % (hw, address))

    # Format 5 (bits 15:10 = 010001): special data processing / branch exchange.
    if (hw & 0xFC00) == 0x4400:
        subop = (hw >> 8) & 0x3
        if subop == 3:
            if (hw & 0x0007) != 0:
                raise UnsupportedInstruction("unsupported BX/BLX encoding 0x%04x at 0x%x"
                                             % (hw, address))
            rm = (hw >> 3) & 0xF
            if hw & 0x0080:
                mnemonic = "blx"
            else:
                mnemonic = "bx"
            return Instruction(address, raw, mnemonic, _REG_NAMES[rm],
                               [_reg(rm)])
        rdn = (((hw >> 7) & 0x1) << 3) | (hw & 0x7)
        rm = (hw >> 3) & 0xF
        if subop == 0:
            if rm == ARM_REG_SP:
                return Instruction(address, raw, "add",
                                   "%s, sp, %s" % (_REG_NAMES[rdn], _REG_NAMES[rdn]),
                                   [_reg(rdn), _reg(ARM_REG_SP), _reg(rdn)])
            mnemonic = "add"
        elif subop == 1:
            mnemonic = "cmp"
        else:
            mnemonic = "mov"
        return Instruction(address, raw, mnemonic,
                           "%s, %s" % (_REG_NAMES[rdn], _REG_NAMES[rm]),
                           [_reg(rdn), _reg(rm)])

    # Format 6/7/8 (bits 15:12 = 0101, 0110, 0111): load/store register offset
    # and word/byte immediate offsets.
    if (hw & 0xF000) == 0x5000:
        ops = ("str", "strh", "strb", "ldrsb", "ldr", "ldrh", "ldrb", "ldrsh")
        op = (hw >> 9) & 0x7
        rm = (hw >> 6) & 0x7
        rn = (hw >> 3) & 0x7
        rt = hw & 0x7
        return Instruction(address, raw, ops[op],
                           _op_str_mem(rt, rn, rm, 0),
                           [_reg(rt), _mem(rn, rm, 1, 0)])

    if (hw & 0xE000) == 0x6000:
        byte = (hw >> 12) & 0x1
        load = (hw >> 11) & 0x1
        imm5 = (hw >> 6) & 0x1F
        rn = (hw >> 3) & 0x7
        rt = hw & 0x7
        disp = imm5 if byte else imm5 << 2
        if byte:
            mnemonic = "ldrb" if load else "strb"
        else:
            mnemonic = "ldr" if load else "str"
        return Instruction(address, raw, mnemonic,
                           _op_str_mem(rt, rn, None, disp),
                           [_reg(rt), _mem(rn, None, 1, disp)])

    # Format 9 (bits 15:12 = 1000): load/store halfword immediate.
    if (hw & 0xF000) == 0x8000:
        load = (hw >> 11) & 0x1
        imm5 = (hw >> 6) & 0x1F
        rn = (hw >> 3) & 0x7
        rt = hw & 0x7
        disp = imm5 << 1
        mnemonic = "ldrh" if load else "strh"
        return Instruction(address, raw, mnemonic,
                           _op_str_mem(rt, rn, None, disp),
                           [_reg(rt), _mem(rn, None, 1, disp)])

    # Format 10 (bits 15:12 = 1001): load/store SP-relative.
    if (hw & 0xF000) == 0x9000:
        load = (hw >> 11) & 0x1
        rt = (hw >> 8) & 0x7
        disp = (hw & 0xFF) << 2
        mnemonic = "ldr" if load else "str"
        return Instruction(address, raw, mnemonic,
                           _op_str_mem(rt, ARM_REG_SP, None, disp),
                           [_reg(rt), _mem(ARM_REG_SP, None, 1, disp)])

    # Format 12 (bits 15:12 = 1011): miscellaneous 16-bit instructions.
    if (hw & 0xF000) == 0xB000:
        # ADD/SUB (SP plus immediate) T1/T2.
        if (hw & 0xFF00) == 0xB000:
            sub = (hw >> 7) & 0x1
            imm = (hw & 0x7F) << 2
            mnemonic = "sub" if sub else "add"
            return Instruction(address, raw, mnemonic,
                               _op_str_imm(ARM_REG_SP, imm),
                               [_reg(ARM_REG_SP), _imm(imm)])
        # CBZ/CBNZ T1.
        if (hw & 0xF500) == 0xB100:
            i = (hw >> 9) & 0x1
            imm5 = (hw >> 3) & 0x1F
            rn = hw & 0x7
            offset = (i << 6) | (imm5 << 1)
            target = (address + 4 + offset) & 0xFFFFFFFF
            mnemonic = "cbnz" if (hw & 0x0800) else "cbz"
            return Instruction(address, raw, mnemonic,
                               "%s, %s" % (_REG_NAMES[rn], _fmt_target(target)),
                               [_reg(rn), _imm(target)])
        # PUSH T1.
        if (hw & 0xFE00) == 0xB400:
            mask = hw & 0xFF
            if hw & 0x0100:
                mask |= 1 << ARM_REG_LR
            regs = _reg_list(mask)
            return Instruction(address, raw, "push", _op_str_regs(regs),
                               [_reg(r) for r in regs])
        # POP T1.
        if (hw & 0xFE00) == 0xBC00:
            mask = hw & 0xFF
            if hw & 0x0100:
                mask |= 1 << ARM_REG_PC
            regs = _reg_list(mask)
            return Instruction(address, raw, "pop", _op_str_regs(regs),
                               [_reg(r) for r in regs])
        # NOP hint (A7.7.2, hints).
        if hw == 0xBF00:
            return Instruction(address, raw, "nop", "", [])
        # IT (A7.7.2, if-then and hints): 0xBFxx with a non-zero mask.
        if (hw & 0xFF00) == 0xBF00 and (hw & 0xF) != 0:
            firstcond = (hw >> 4) & 0xF
            mask = hw & 0xF
            cond_value = firstcond if firstcond < 0xE else 0xE
            state = (cond_value << 4) | mask
            letters = ""
            first = True
            while True:
                cond = (state >> 4) & 0xF
                if not first:
                    letters += "t" if cond == cond_value else "e"
                first = False
                if (state & 0x7) == 0:
                    break
                state = (state & 0xE0) | ((state << 1) & 0x1F)
            cond_name = _COND_NAMES[cond_value] if cond_value < len(_COND_NAMES) else "al"
            return Instruction(address, raw, "it" + letters, cond_name, [])
        raise UnsupportedInstruction("unsupported miscellaneous 0x%04x at 0x%x"
                                     % (hw, address))

    # Format 15/16 (bits 15:12 = 1101, 1110): conditional and unconditional B.
    if (hw & 0xF000) == 0xD000:
        cond = (hw >> 8) & 0xF
        if cond < 0xE:
            offset = _sext(hw & 0xFF, 8) << 1
            target = (address + 4 + offset) & 0xFFFFFFFF
            return Instruction(address, raw, "b" + _COND_NAMES[cond],
                               _op_str_branch(target), [_imm(target)])
        raise UnsupportedInstruction("unsupported conditional branch 0x%04x at 0x%x"
                                     % (hw, address))

    if (hw & 0xF800) == 0xE000:
        offset = _sext(hw & 0x7FF, 11) << 1
        target = (address + 4 + offset) & 0xFFFFFFFF
        return Instruction(address, raw, "b", _op_str_branch(target),
                           [_imm(target)])

    raise UnsupportedInstruction("unsupported 16-bit encoding 0x%04x at 0x%x"
                                 % (hw, address))


def _decode_branch(hw1, hw2, raw, address):
    s = (hw1 >> 10) & 1
    imm10 = hw1 & 0x3FF
    j1 = (hw2 >> 13) & 1
    j2 = (hw2 >> 11) & 1
    i1 = (~(j1 ^ s)) & 1
    i2 = (~(j2 ^ s)) & 1
    base = (s << 24) | (i1 << 23) | (i2 << 22) | (imm10 << 12)

    if (hw2 & 0xD000) == 0xD000:
        offset = _sext(base | ((hw2 & 0x7FF) << 1), 25)
        target = (address + 4 + offset) & 0xFFFFFFFF
        return Instruction(address, raw, "bl", _op_str_branch(target),
                           [_imm(target)])
    if (hw2 & 0xD000) == 0xC000:
        if hw2 & 1:
            raise UnsupportedInstruction("invalid BLX encoding at 0x%x" % address)
        offset = _sext(base | (((hw2 >> 1) & 0x3FF) << 2), 25)
        target = ((address + 4) & ~3) + offset
        target &= 0xFFFFFFFF
        return Instruction(address, raw, "blx", _op_str_branch(target),
                           [_imm(target)])
    if (hw2 & 0xC000) == 0x8000:
        if hw2 & 0x1000:
            offset = _sext(base | ((hw2 & 0x7FF) << 1), 25)
            target = (address + 4 + offset) & 0xFFFFFFFF
            return Instruction(address, raw, "b.w", _op_str_branch(target),
                               [_imm(target)])
        cond = (hw1 >> 6) & 0xF
        if cond >= 0xE:
            raise UnsupportedInstruction("invalid B<cond>.W at 0x%x" % address)
        # A7.7.3: T3 uses S:J2:J1:imm6:imm11:0 (21 bits), not the
        # inverted J1/J2 form of the unconditional branch T4.
        imm6 = hw1 & 0x3F
        offset = _sext((s << 20) | (j2 << 19) | (j1 << 18) |
                       (imm6 << 12) | ((hw2 & 0x7FF) << 1), 21)
        target = (address + 4 + offset) & 0xFFFFFFFF
        return Instruction(address, raw, "b" + _COND_NAMES[cond] + ".w",
                           _op_str_branch(target), [_imm(target)])
    raise UnsupportedInstruction("unsupported branch encoding at 0x%x" % address)


def _decode32(hw1, hw2, raw, address):
    # 32-bit Thumb encodings: ARM ARM A7.7.3.

    # Branch, BL, BLX immediate and B<cond>.W (hw2 bits 15:14 are 10 or 11).
    if (hw1 & 0xF800) == 0xF000 and (hw2 & 0x8000):
        return _decode_branch(hw1, hw2, raw, address)

    # MOVW / MOVT: A7.7.3, data processing (plain binary immediate).
    if (hw1 & 0xFBF0) == 0xF240 or (hw1 & 0xFBF0) == 0xF2C0:
        i = (hw1 >> 10) & 1
        imm4 = hw1 & 0xF
        imm3 = (hw2 >> 12) & 0x7
        rd = (hw2 >> 8) & 0xF
        imm8 = hw2 & 0xFF
        value = (imm4 << 12) | (i << 11) | (imm3 << 8) | imm8
        if (hw1 & 0xFBF0) == 0xF240:
            mnemonic = "movw"
        else:
            mnemonic = "movt"
        return Instruction(address, raw, mnemonic, _op_str_imm(rd, value),
                           [_reg(rd), _imm(value)])

    # Data processing (modified immediate) T2: A7.7.3 and A7.7.4.
    if (hw1 & 0xFA00) == 0xF000 and not (hw2 & 0x8000):
        op = (hw1 >> 5) & 0xF
        s = (hw1 >> 4) & 1
        rn = hw1 & 0xF
        i = (hw1 >> 10) & 1
        imm3 = (hw2 >> 12) & 0x7
        rd = (hw2 >> 8) & 0xF
        imm8 = hw2 & 0xFF
        imm12 = (i << 11) | (imm3 << 8) | imm8
        value = _thumb_expand_imm(imm12)

        if op == 0:  # AND; ANDS.W with Rd=PC prints as TST.W.
            val = _signed32(value)
            if s and rd == ARM_REG_PC:
                return Instruction(address, raw, "tst.w",
                                   "%s, #%s" % (_REG_NAMES[rn], _fmt_num(val)),
                                   [_reg(rn), _imm(val)])
            mnemonic = "ands.w" if s else "and.w"
            return Instruction(address, raw, mnemonic,
                               "%s, %s, #%s" % (_REG_NAMES[rd], _REG_NAMES[rn],
                                                _fmt_num(val)),
                               [_reg(rd), _reg(rn), _imm(val)])
        if op == 1:  # BIC
            mnemonic = "bics" if s else "bic"
            return Instruction(address, raw, mnemonic,
                               "%s, %s, #%s" % (_REG_NAMES[rd], _REG_NAMES[rn],
                                                _fmt_num(value)),
                               [_reg(rd), _reg(rn), _imm(_signed32(value))])
        if op == 2:  # ORR; the Rn=PC form is the MOV.W alias.
            val = _signed32(value)
            if rn == 0xF:
                mnemonic = "movs.w" if s else "mov.w"
                return Instruction(address, raw, mnemonic, _op_str_imm(rd, val),
                                   [_reg(rd), _imm(val)])
            mnemonic = "orrs.w" if s else "orr.w"
            return Instruction(address, raw, mnemonic,
                               "%s, %s, #%s" % (_REG_NAMES[rd], _REG_NAMES[rn],
                                                _fmt_num(val)),
                               [_reg(rd), _reg(rn), _imm(val)])
        if op == 3:  # ORN; the Rn=PC form is the MVN alias.
            val = _signed32(value)
            if rn == 0xF:
                mnemonic = "mvns" if s else "mvn"
                return Instruction(address, raw, mnemonic, _op_str_imm(rd, val),
                                   [_reg(rd), _imm(val)])
            mnemonic = "orns.w" if s else "orn.w"
            return Instruction(address, raw, mnemonic,
                               "%s, %s, #%s" % (_REG_NAMES[rd], _REG_NAMES[rn],
                                                _fmt_num(val)),
                               [_reg(rd), _reg(rn), _imm(val)])
        if op == 4:  # EOR; EORS.W with Rd=PC prints as TEQ.W.
            val = _signed32(value)
            if s and rd == ARM_REG_PC:
                return Instruction(address, raw, "teq.w",
                                   "%s, #%s" % (_REG_NAMES[rn], _fmt_num(val)),
                                   [_reg(rn), _imm(val)])
            mnemonic = "eors.w" if s else "eor.w"
            return Instruction(address, raw, mnemonic,
                               "%s, %s, #%s" % (_REG_NAMES[rd], _REG_NAMES[rn],
                                                _fmt_num(val)),
                               [_reg(rd), _reg(rn), _imm(val)])
        if op == 8:  # ADD; ADDS.W with Rd=PC prints as CMN.W.
            val = _signed32(value)
            if s and rd == ARM_REG_PC:
                return Instruction(address, raw, "cmn.w",
                                   "%s, #%s" % (_REG_NAMES[rn], _fmt_num(val)),
                                   [_reg(rn), _imm(val)])
            mnemonic = "adds.w" if s else "add.w"
            return Instruction(address, raw, mnemonic,
                               "%s, %s, #%s" % (_REG_NAMES[rd], _REG_NAMES[rn],
                                                _fmt_num(val)),
                               [_reg(rd), _reg(rn), _imm(val)])
        if op == 9:  # ADC
            val = _signed32(value)
            mnemonic = "adcs.w" if s else "adc.w"
            return Instruction(address, raw, mnemonic,
                               "%s, %s, #%s" % (_REG_NAMES[rd], _REG_NAMES[rn],
                                                _fmt_num(val)),
                               [_reg(rd), _reg(rn), _imm(val)])
        if op == 0xA:  # SBC
            val = _signed32(value)
            mnemonic = "sbcs.w" if s else "sbc.w"
            return Instruction(address, raw, mnemonic,
                               "%s, %s, #%s" % (_REG_NAMES[rd], _REG_NAMES[rn],
                                                _fmt_num(val)),
                               [_reg(rd), _reg(rn), _imm(val)])
        if op == 0xD:  # SUB; SUBS.W with Rd=PC prints as CMP.W.
            val = _signed32(value)
            if s and rd == ARM_REG_PC:
                return Instruction(address, raw, "cmp.w",
                                   "%s, #%s" % (_REG_NAMES[rn], _fmt_num(val)),
                                   [_reg(rn), _imm(val)])
            mnemonic = "subs.w" if s else "sub.w"
            return Instruction(address, raw, mnemonic,
                               "%s, %s, #%s" % (_REG_NAMES[rd], _REG_NAMES[rn],
                                                _fmt_num(val)),
                               [_reg(rd), _reg(rn), _imm(val)])
        if op == 0xE:  # RSB
            mnemonic = "rsbs.w" if s else "rsb.w"
            return Instruction(address, raw, mnemonic,
                               "%s, %s, #%s" % (_REG_NAMES[rd], _REG_NAMES[rn],
                                                _fmt_num(_signed32(value))),
                               [_reg(rd), _reg(rn), _imm(_signed32(value))])
        raise UnsupportedInstruction("unsupported modified-immediate op %d at 0x%x"
                                     % (op, address))

    # Data processing (register) T2: ADC.W with no shift, used by the GPU aux table.
    if (hw1 & 0xFFF0) == 0xEB40 and (hw2 & 0xF0F0) == 0:
        rn = hw1 & 0xF
        rd = (hw2 >> 8) & 0xF
        rm = hw2 & 0xF
        return Instruction(address, raw, "adc.w",
                           "%s, %s, %s" % (_REG_NAMES[rd], _REG_NAMES[rn],
                                           _REG_NAMES[rm]),
                           [_reg(rd), _reg(rn), _reg(rm)])

    # Load/store immediate 12-bit (positive offset): A7.7.3.
    base = hw1 & 0xFFF0
    if base in (0xF8D0, 0xF8C0, 0xF890, 0xF880, 0xF8B0, 0xF8A0,
                0xF9B0, 0xF990):
        rn = hw1 & 0xF
        rt = (hw2 >> 12) & 0xF
        disp = hw2 & 0xFFF
        names = {
            0xF8D0: "ldr.w",
            0xF8C0: "str.w",
            0xF890: "ldrb.w",
            0xF880: "strb.w",
            0xF8B0: "ldrh.w",
            0xF8A0: "strh.w",
            0xF9B0: "ldrsh.w",
            0xF990: "ldrsb.w",
        }
        mnemonic = names[base]
        return Instruction(address, raw, mnemonic,
                           _op_str_mem(rt, rn, None, disp),
                           [_reg(rt), _mem(rn, None, 1, disp)])

    # Load/store register offset, LSL #imm2 (A7.7.5).  hw2 bits 11:6 are
    # zero in this encoding; imm2 (bits 5:4) is the shift.  The M5c
    # libbwc.so profile initializer uses ldr.w with a high register offset
    # (ldr.w r3, [r7, fp]), which the 16-bit forms cannot encode.
    base = hw1 & 0xFFF0
    if base in (0xF850, 0xF840, 0xF810, 0xF800, 0xF830, 0xF820,
                0xF950, 0xF930) and (hw2 & 0xFC0) == 0:
        rn = hw1 & 0xF
        rt = (hw2 >> 12) & 0xF
        rm = hw2 & 0xF
        shift = (hw2 >> 4) & 3
        names = {
            0xF850: "ldr.w",
            0xF840: "str.w",
            0xF810: "ldrb.w",
            0xF800: "strb.w",
            0xF830: "ldrh.w",
            0xF820: "strh.w",
            0xF950: "ldrsb.w",
            0xF930: "ldrsh.w",
        }
        mnemonic = names[base]
        if shift:
            text = "%s, [%s, %s, lsl #%d]" % (_REG_NAMES[rt], _REG_NAMES[rn],
                                             _REG_NAMES[rm], shift)
        else:
            text = _op_str_mem(rt, rn, rm, 0)
        return Instruction(address, raw, mnemonic, text,
                           [_reg(rt), _mem(rn, rm, 1 << shift, 0)])

    # PUSH.W / POP.W aliases for STMDB/LDM (A7.7.3, load/store multiple).
    if hw1 == 0xE92D:
        # PUSH.W: pc and sp are not allowed in the register list.  capstone
        # only uses the PUSH.W alias when LR is in the list.
        if (hw2 & ((1 << ARM_REG_SP) | (1 << ARM_REG_PC))) or not (
                hw2 & (1 << ARM_REG_LR)):
            raise UnsupportedInstruction("unsupported STMDB/PUSH.W at 0x%x" % address)
        regs = _reg_list(hw2)
        return Instruction(address, raw, "push.w", _op_str_regs(regs),
                           [_reg(r) for r in regs])
    if hw1 == 0xE8BD:
        if not (hw2 & ((1 << ARM_REG_LR) | (1 << ARM_REG_PC))):
            raise UnsupportedInstruction("unsupported LDM/POP.W at 0x%x" % address)
        regs = _reg_list(hw2)
        return Instruction(address, raw, "pop.w", _op_str_regs(regs),
                           [_reg(r) for r in regs])

    raise UnsupportedInstruction("unsupported 32-bit encoding 0x%04x 0x%04x at 0x%x"
                                 % (hw1, hw2, address))


def _decode_one(code, offset, address):
    if len(code) - offset < 2:
        raise UnsupportedInstruction("short instruction at 0x%x" % address)
    hw = struct.unpack_from("<H", code, offset)[0]
    if (hw >> 11) in (0x1D, 0x1E, 0x1F):
        if len(code) - offset < 4:
            raise UnsupportedInstruction("short 32-bit instruction at 0x%x" % address)
        hw2 = struct.unpack_from("<H", code, offset + 2)[0]
        raw = bytes(code[offset:offset + 4])
        return _decode32(hw, hw2, raw, address)
    raw = bytes(code[offset:offset + 2])
    return _decode16(hw, raw, address)


def _conditional_mnemonic(mnemonic, cond):
    # Capstone's printer for instructions inside an IT block (ARM ARM A7.3.1,
    # conditional execution) drops the flag-setting 's' suffix on the narrow
    # forms and inserts the condition before a ".w" width suffix.
    if mnemonic.endswith(".w"):
        return mnemonic[:-2] + cond + ".w"
    if mnemonic in ("movs", "adds", "subs"):
        return mnemonic[:-1] + cond
    if mnemonic in ("cbz", "cbnz"):
        return mnemonic
    return mnemonic + cond


class ThumbDecoder(object):
    """Decoder with the small slice of the capstone Cs interface we use."""

    def __init__(self, skipdata=False, detail=False):
        self.skipdata = skipdata
        self.detail = detail

    def disasm(self, code, address, count=0):
        offset = 0
        emitted = 0
        itstate = 0
        while offset + 2 <= len(code):
            if count and emitted >= count:
                break
            addr = address + offset
            try:
                insn = _decode_one(code, offset, addr)
            except UnsupportedInstruction:
                if not self.skipdata:
                    raise
                hw = struct.unpack_from("<H", code, offset)[0]
                # Unsupported 32-bit-looking encodings advance four bytes,
                # except patterns that are not valid Thumb-2 at all (undefined
                # 0xFFxx and the invalid PUSH.W/POP.W register lists), which
                # capstone's skipdata also splits into 2-byte .byte entries.
                invalid32 = ((hw >> 8) == 0xFF)
                if offset + 4 <= len(code):
                    hw2 = struct.unpack_from("<H", code, offset + 2)[0]
                    if hw == 0xE92D and (hw2 & ((1 << ARM_REG_SP) | (1 << ARM_REG_PC))):
                        invalid32 = True
                    if hw == 0xE8BD and hw2 == 0:
                        invalid32 = True
                if (hw >> 11) in (0x1D, 0x1E, 0x1F) and not invalid32 \
                        and offset + 4 <= len(code):
                    size = 4
                else:
                    size = 2
                raw = bytes(code[offset:offset + size])
                text = ", ".join("0x%02x" % b for b in raw)
                insn = Instruction(addr, raw, ".byte", text, [])
            hw0 = struct.unpack_from("<H", code, offset)[0]
            is_it = (insn.size == 2 and (hw0 & 0xFF00) == 0xBF00 and
                     (hw0 & 0xF) != 0)
            if itstate and not is_it:
                cond = (itstate >> 4) & 0xF
                cond_name = _COND_NAMES[cond] if cond < len(_COND_NAMES) else "al"
                if insn.mnemonic != ".byte":
                    insn.mnemonic = _conditional_mnemonic(insn.mnemonic, cond_name)
                if (itstate & 0x7) == 0:
                    itstate = 0
                else:
                    itstate = (itstate & 0xE0) | ((itstate << 1) & 0x1F)
            if is_it:
                firstcond = (hw0 >> 4) & 0xF
                mask = hw0 & 0xF
                cond_value = firstcond if firstcond < 0xE else 0xE
                itstate = (cond_value << 4) | mask
            yield insn
            offset += insn.size
            emitted += 1


def disasm(code, address, skipdata=False, detail=False, count=0):
    return ThumbDecoder(skipdata=skipdata, detail=detail).disasm(code, address, count)
