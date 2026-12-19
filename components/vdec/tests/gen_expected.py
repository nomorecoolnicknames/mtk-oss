#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Write or check the expected per-picture register state.

The committed tests/expected/<case>.json files are our own derived data: they
are produced from this open implementation's register writes, never from a
stock run.  They are a regression lock on the register program - a change that
moves a register fails here even if the stock run moves with it - and
tests/run.sh additionally diffs stock against open for every case.
"""
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
EXPECTED = os.path.join(HERE, "expected")


def parse_reg(path):
    snaps = []
    cur = None
    for line in open(path):
        line = line.rstrip("\n")
        if line.startswith("=== "):
            tag = line.split()[1]
            if tag == "WAITISR":
                cur = {"maps": [], "registers": {}}
                snaps.append(cur)
            else:
                cur = None
        elif cur is not None:
            if line.startswith("map off="):
                m = re.match(r"map off=(0x[0-9a-f]+) len=(0x[0-9a-f]+)", line)
                if m:
                    cur["maps"].append([m.group(1), m.group(2)])
            elif line.startswith("  0x"):
                addr, val = line.strip().split(": ")
                cur["registers"][addr] = val
    return snaps


def parse_buf(path):
    out = []
    cur = None
    for line in open(path):
        line = line.rstrip("\n")
        if line.startswith("=== WAIT"):
            cur = []
            out.append(cur)
        elif cur is not None and line.startswith("BUF "):
            m = re.match(r"BUF mva=(\S+) len=(\d+) hash=(\S+)", line)
            if m:
                cur.append({"mva": m.group(1), "len": int(m.group(2)),
                            "hash": m.group(3)})
    return out


def build(rundir):
    regs = parse_reg(os.path.join(rundir, "reg.txt"))
    bufs = parse_buf(os.path.join(rundir, "buf.txt"))
    snaps = []
    for i, snap in enumerate(regs):
        entry = {
            "maps": snap["maps"],
            "registers": {k: snap["registers"][k]
                          for k in sorted(snap["registers"])},
            "buffers": bufs[i] if i < len(bufs) else [],
        }
        snaps.append(entry)
    return {"snapshots": snaps}


def main(argv):
    if len(argv) != 4 or argv[1] not in ("--make", "--check"):
        sys.stderr.write("usage: gen_expected.py --make|--check CASE RUNDIR\n")
        return 2
    mode, case, rundir = argv[1], argv[2], argv[3]
    data = build(rundir)
    os.makedirs(EXPECTED, exist_ok=True)
    path = os.path.join(EXPECTED, case + ".json")
    if mode == "--make":
        with open(path, "w") as f:
            json.dump(data, f, indent=1, sort_keys=True)
            f.write("\n")
        return 0
    try:
        want = json.load(open(path))
    except FileNotFoundError:
        sys.stderr.write("missing expected file %s\n" % path)
        return 1
    if want != data:
        sys.stderr.write("expected register state differs for %s\n" % case)
        for i, (a, b) in enumerate(zip(want.get("snapshots", []),
                                       data.get("snapshots", []))):
            if a != b:
                sys.stderr.write("first differing snapshot: %d\n" % i)
                ar = a.get("registers", {})
                br = b.get("registers", {})
                for k in sorted(set(ar) | set(br)):
                    if ar.get(k) != br.get(k):
                        sys.stderr.write("  %s want=%s got=%s\n" %
                                         (k, ar.get(k), br.get(k)))
                if a.get("buffers") != b.get("buffers"):
                    sys.stderr.write("  buffers differ\n")
                break
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
