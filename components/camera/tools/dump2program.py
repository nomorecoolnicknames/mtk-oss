#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Turn isp-dump captures into a register program for cam_pipe_start.

The dump is what the phone reported while the stock stack was streaming; a program is what
components/camera/src/program.c applies to the mapped register window. The conversion is a filter,
not a computation: same offsets, same values, comments and out-of-aperture lines dropped.

    tools/dump2program.py [-o PROGRAM] [--stable] DUMP [DUMP...]

What it keeps:

* lines "offset value" whose offset lies in the aperture the loader accepts: window offset
  0x4000..0x10000, four-byte aligned. isp-dump's -x lines carry a physical MIPI address instead and
  fall outside that range, so they are counted and dropped;
* with --stable, only the registers whose value is identical in every dump given. That is how a
  capture of several frames separates the configuration from the counters and status registers that
  change per frame. Without --stable and with several dumps, the first one is used.

What it does not do: it does not decide which registers are safe to write. That rule lives in
src/program.c (cam_reg_kernel_owned), which refuses the ones the driver owns at apply time; a
converter with a second copy of the list would disagree with it sooner or later, and the run through
cam_pipe_start is what the tests check.
"""

import argparse
import os
import re
import sys

# The window src/program.c maps: IMGSYS_BASE to ISP_REG_RANGE bytes past it (platform header,
# camera_isp.h). A program line outside it would be refused, so it is not worth emitting.
APERTURE_START = 0x4000
APERTURE_END = 0x10000

LINE = re.compile(r"^\s*(0[xX])?([0-9a-fA-F]+)\s+(0[xX])?([0-9a-fA-F]+)\s*$")


class Dump:
    """One isp-dump file: the registers it reported, in the order it reported them."""

    def __init__(self, path):
        self.path = path
        self.registers = []  # [(offset, value)] in the aperture, file order
        self.dropped = 0  # lines outside the aperture (the -x MIPI window, or a bad offset)
        self.broken = 0  # lines that are neither a comment nor "offset value"

    def read(self):
        with open(self.path, "r", encoding="utf-8", errors="replace") as handle:
            for raw in handle:
                line = raw.split("#", 1)[0]
                if not line.strip():
                    continue
                match = LINE.match(line)
                if match is None:
                    self.broken += 1
                    continue
                offset = int(match.group(2), 16)
                value = int(match.group(4), 16)
                if offset < APERTURE_START or offset + 4 > APERTURE_END or offset % 4:
                    self.dropped += 1
                    continue
                self.registers.append((offset, value & 0xFFFFFFFF))
        return self


def stable_registers(dumps):
    """The registers every dump agrees on, in the order of the first dump."""
    first = dumps[0].registers
    same = {}
    for offset, value in first:
        same.setdefault(offset, value)
    for dump in dumps[1:]:
        seen = dict(dump.registers)
        for offset in list(same):
            if seen.get(offset) != same[offset]:
                del same[offset]
    return [(offset, value) for offset, value in first if offset in same]


def main():
    parser = argparse.ArgumentParser(
        description="turn isp-dump captures into a register program for cam_pipe_start")
    parser.add_argument("dumps", nargs="+", metavar="DUMP", help="isp-dump output files")
    parser.add_argument("-o", "--output", metavar="PROGRAM", help="write here instead of stdout")
    parser.add_argument("--stable", action="store_true",
                        help="keep only the registers every dump agrees on")
    args = parser.parse_args()

    dumps = [Dump(path).read() for path in args.dumps]
    if args.stable:
        registers = stable_registers(dumps)
    else:
        registers = dumps[0].registers

    broken = sum(dump.broken for dump in dumps)
    if broken and not registers:
        sys.stderr.write("dump2program: %d lines are neither a comment nor a register\n" % broken)
        return 2
    if not registers:
        # An empty program is not a smaller program: src/program.c loads it without complaint and
        # cam_pipe_start would then run the pipe with nothing configured.
        sys.stderr.write("dump2program: no register the program loader accepts (%d lines outside"
                         " the aperture); no program written\n" % sum(d.dropped for d in dumps))
        return 1

    out = []
    out.append("# A pass-1 register program for src/program.c, made by tools/dump2program.py from\n")
    out.append("# %s\n" % " ".join(os.path.basename(dump.path) for dump in dumps))
    if args.stable:
        out.append("# %d registers, only the ones all %d dumps agree on: the counters and the status\n"
                   % (len(registers), len(dumps)))
        out.append("# registers that change per frame are gone.\n")
    else:
        out.append("# %d registers, from %s.\n"
                   % (len(registers), os.path.basename(dumps[0].path)))
        if len(dumps) > 1:
            out.append("# %d dumps were given and only the first was used; --stable keeps what all\n"
                       "# of them agree on.\n" % len(dumps))
    out.append("# The registers the driver owns are refused when the program is applied, so nothing\n")
    out.append("# has to be filtered out of this file first.\n")

    for offset, value in registers:
        out.append("0x%04x 0x%08x\n" % (offset, value))

    text = "".join(out)
    if args.output:
        with open(args.output, "w", encoding="utf-8") as handle:
            handle.write(text)
    else:
        sys.stdout.write(text)

    for dump in dumps:
        sys.stderr.write("dump2program: %s: %d registers, %d outside the aperture\n"
                         % (os.path.basename(dump.path), len(dump.registers), dump.dropped))
    sys.stderr.write("dump2program: %d registers written%s\n"
                     % (len(registers), " (stable only)" if args.stable else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
