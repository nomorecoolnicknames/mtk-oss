#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check an isp-dump file against the emulated kernel's register model.

The emulator answers every register with a value that carries its own offset (tests/emu.c,
EMU_APERTURE_PATTERN for the ISP aperture and the mmap pattern for the other windows), so a dump
taken from the wrong address shows up as a mismatch instead of as a plausible number. This checks
that, plus the offsets an operator would look for:

    tests/check_dump.py DUMP [--analog]

Exit 0 if every line is well formed, every value belongs to its offset and the offsets are present.
"""

import re
import sys

LINE = re.compile(r"^0x([0-9a-f]{4,8}) 0x([0-9a-f]{8})$")

APERTURE_WINDOW = 0x4000  # window offset of ISP_ADDR, camera_isp_D1.c:225
APERTURE_END = 0x14000  # window offset one ISP_RANGE past it

# What every dump must contain: the ISP block's first and last register, the pass-1 DMA block, the
# TG's viewfinder enable, the first SENINF register and the first MIPI receiver config register.
REQUIRED = [0x4000, 0x4414, 0x7300, 0x731C, 0x8000, 0xC000]

# The MIPI analog registers -x adds, which are physical addresses outside the aperture.
ANALOG_REQUIRED = [0x10215800, 0x1021583C, 0x10215C00, 0x10215C3C]


def main():
    if len(sys.argv) < 2:
        sys.stderr.write("usage: check_dump.py DUMP [--analog]\n")
        return 2
    path = sys.argv[1]
    want_analog = "--analog" in sys.argv[2:]

    seen = {}
    bad = 0
    lines = 0
    with open(path, "r", encoding="utf-8") as handle:
        for raw in handle:
            if raw.startswith("#") or not raw.strip():
                continue
            match = LINE.match(raw.rstrip("\n"))
            if match is None:
                sys.stderr.write("malformed line: %r\n" % raw)
                bad += 1
                continue
            offset = int(match.group(1), 16)
            value = int(match.group(2), 16)
            lines += 1
            seen.setdefault(offset, value)
            if APERTURE_WINDOW <= offset < APERTURE_END:
                expect = (offset - APERTURE_WINDOW) & 0xFFFF
            else:
                expect = offset & 0xFFFF
            if (value & 0xFFFF) != expect:
                sys.stderr.write("offset 0x%04x carries 0x%08x, which is not its own offset\n"
                                 % (offset, value))
                bad += 1

    for offset in REQUIRED:
        if offset not in seen:
            sys.stderr.write("expected offset 0x%04x is missing\n" % offset)
            bad += 1
    if want_analog:
        for offset in ANALOG_REQUIRED:
            if offset not in seen:
                sys.stderr.write("expected analog offset 0x%08x is missing\n" % offset)
                bad += 1
    elif any(offset >= 0x10000000 for offset in seen):
        sys.stderr.write("a physical address appeared without -x\n")
        bad += 1

    if bad:
        return 1
    print("dump ok: %d registers, %d offsets" % (lines, len(seen)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
