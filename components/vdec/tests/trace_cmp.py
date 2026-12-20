#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Compare the stock and open drivers' hardware programs (EMU_TRACE files).

usage: trace_cmp.py [--pictures N] stock.trace ours.trace

A trace has one line per register access ("R|W <phys addr> <value>"), ioctl,
ION cache operation and M4U port configuration, in program order (tests/emu.c).
Both are cut to the first N pictures (a picture ends at its UNLOCKHW) and
normalised before they are compared:

  * values of writes that are buffer addresses (the emulated ION and frame
    buffer MVAs, and the same shifted right by 4 or 6) become ADDR, because the
    two drivers allocate their buffers in a different order;
  * values of reads are dropped: they are the emulator's model, not either
    driver's choice;
  * reads that only feed the stock driver's log are dropped: the decoded
    macroblock position (MC+0x28/+0x2c, H264_HAL_GetMbxMby) and the status
    block it reads after the interrupt (checksums, error counters).  The reads
    after the interrupt that decide what is written (VDEC_SYS, the MISC
    stop handshake) are kept;
  * comment lines (#) are dropped.

Exit status 0 when the normalised programs are identical; otherwise the first
difference is printed with some context.
"""
import argparse
import re
import sys

MC = 0x16022000
SYS = 0x16000000
MISC = 0x16020000
LINE = re.compile(r'([RW]) 0x([0-9a-f]+) 0x([0-9a-f]+)$')

# Emulated buffer addresses (tests/emu.c: ION from 0x20000000, frame buffers
# from 0x1b000000, M4U from 0x30000000), and their shifted register forms.
ADDR_LO, ADDR_HI = 0x1b000000, 0x40000000
# Registers that hold an address shifted right: the VLD bitstream window (>> 6)
# and the AVCMV small buffers (>> 4), as both drivers program them.
SHIFTED = {0x160210b4: 6, 0x160210b8: 6}
AVCMV_SMALL = range(0x16024180, 0x16024200)

KEEP_AFTER_ISR = {SYS, MISC + 0x100, MISC + 0x104}


def is_addr(addr, v):
    if ADDR_LO <= v < ADDR_HI:
        return True
    sh = SHIFTED.get(addr)
    if sh is not None:
        return ADDR_LO <= (v << sh) < ADDR_HI
    if addr in AVCMV_SMALL:
        return ADDR_LO <= (v << 4) < ADDR_HI
    return False


def normalise(path, pictures):
    out = []
    after_isr = False
    done = 0
    with open(path) as f:
        for raw in f:
            line = raw.rstrip('\n')
            if not line or line.startswith('#'):
                continue
            m = LINE.match(line)
            if not m:
                out.append(line)
                if line.startswith('IOCTL WAITISR'):
                    after_isr = True
                elif line.startswith('IOCTL UNLOCKHW'):
                    after_isr = False
                    done += 1
                    if pictures and done >= pictures:
                        break
                continue
            kind, a, v = m.group(1), int(m.group(2), 16), int(m.group(3), 16)
            if kind == 'R':
                if a in (MC + 0x28, MC + 0x2c):
                    continue
                if after_isr and a not in KEEP_AFTER_ISR:
                    continue
                out.append('R 0x%08x' % a)
            else:
                out.append('W 0x%08x %s' % (a, 'ADDR' if is_addr(a, v) else '0x%08x' % v))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--pictures', type=int, default=0, help='compare only the first N pictures')
    ap.add_argument('stock')
    ap.add_argument('ours')
    args = ap.parse_args()
    s = normalise(args.stock, args.pictures)
    o = normalise(args.ours, args.pictures)
    if not s:
        print('empty stock trace', file=sys.stderr)
        return 1
    for i in range(max(len(s), len(o))):
        a = s[i] if i < len(s) else '<end>'
        b = o[i] if i < len(o) else '<end>'
        if a != b:
            print('program differs at line %d: stock "%s", ours "%s"' % (i + 1, a, b))
            for j in range(max(0, i - 6), min(i + 6, max(len(s), len(o)))):
                print('  %5d  %-34s %s' % (j + 1, s[j] if j < len(s) else '', o[j] if j < len(o) else ''))
            return 1
    print('%d lines identical' % len(s))
    return 0


if __name__ == '__main__':
    sys.exit(main())
