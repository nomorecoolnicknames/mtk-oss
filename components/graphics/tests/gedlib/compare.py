#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Compare libged/libgpu_aux probe reports and emulator logs.

Usage: compare.py <outdir> [aux_table]

aux_table is the table produced by tools/graphics-aux-table.py from the stock
libgpu_aux.so: one "<format> <answer>" line per tested format.
"""

import os
import sys

AUX_INPUTS = {
    "gpuaux.is_support_format.yv12": "0x32315659",
    "gpuaux.is_support_format.0x14": "0x14",
    "gpuaux.is_support_format.0x23": "0x23",
    "gpuaux.is_support_format.0x5": "0x5",
    "gpuaux.is_support_format.0x22": "0x22",
    "gpuaux.is_support_format.0x100": "0x100",
    "gpuaux.is_support_format.0x10f": "0x10f",
    "gpuaux.is_support_format.null": "null",
}

RULES = {
    "ged.destroy.ret": ("SKIP", "free() leftover in the stock module"),
    "ged.log_disconnect.ret": ("SKIP", "same function as ged_destroy"),
    "gpuaux.prepare_buffer.ret": ("BLOB_FAULTS", "stock touches the synthetic buffer"),
    "gpuaux.do_conversion_if_need.ret": ("BLOB_FAULTS", "stock dereferences a NULL source"),
    "gpuaux.set_buffer_crop_size.ret": ("LOG_RET", "stock returns a log-call leftover"),
}
for key in AUX_INPUTS:
    RULES[key] = ("BLOB_TABLE", "GpuAuxIsSupportFormat (SPEC.md §9)")

WORKER_SECTIONS = ("setup.ged_swd_create", "ged.swd_create.nonnull")


def read_aux_table(path):
    table = {}
    with open(path, "r", errors="replace") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            key, _, value = line.partition(" ")
            table[key] = value
    return table


def read_report(path):
    vals = {}
    order = []
    with open(path, "r", errors="replace") as f:
        for line in f:
            line = line.rstrip("\n")
            if not line or "=" not in line:
                if line:
                    vals["dlopen"] = line
                    order.append("dlopen")
                continue
            k, _, v = line.partition("=")
            vals[k] = v
            order.append(k)
    return vals, order


def read_log(path):
    sections = {}
    order = []
    cur = None
    with open(path, "r", errors="replace") as f:
        lines = f.readlines()
    for line in lines:
        line = line.rstrip("\n")
        if line.startswith("== "):
            cur = line[3:]
            sections.setdefault(cur, [])
            order.append(cur)
    cur = None
    for line in lines:
        line = line.rstrip("\n")
        if line.startswith("== "):
            cur = line[3:]
        elif cur is not None:
            sections.setdefault(cur, []).append(line)
    return sections, order


def is_worker_line(line):
    if line == "open /proc/ged -> ok":
        return True
    return line.startswith("ioctl LOG_BUF_GET") and 'name="FENCE"' in line


def main(argv):
    if len(argv) < 3:
        print("usage: compare.py <outdir> <aux_table>", file=sys.stderr)
        return 2
    outdir = argv[1]
    aux_table = read_aux_table(argv[2])
    problems = []
    compared = 0

    for lib in ("ged", "gpuaux"):
        bl_txt = os.path.join(outdir, "stock.%s.txt" % lib)
        rp_txt = os.path.join(outdir, "repl.%s.txt" % lib)
        bl_log = os.path.join(outdir, "stock.%s.log" % lib)
        rp_log = os.path.join(outdir, "repl.%s.log" % lib)
        missing = [p for p in (bl_txt, rp_txt, bl_log, rp_log) if not os.path.exists(p)]
        if missing:
            for p in missing:
                problems.append("%s: missing %s" % (lib, os.path.basename(p)))
            continue

        bvals, border = read_report(bl_txt)
        rvals, rorder = read_report(rp_txt)
        if bvals.get("dlopen") != "1":
            problems.append("%s: stock dlopen failed (%s)" % (lib, bvals.get("dlopen")))
            continue
        if rvals.get("dlopen") != "1":
            problems.append("%s: replacement dlopen failed (%s)" % (lib, rvals.get("dlopen")))
            continue
        if border != rorder:
            problems.append("%s: the two runs do not have the same cases" % lib)

        for key in bvals:
            if key == "dlopen":
                continue
            rule = RULES.get(key, ("EQ", ""))[0]
            b = bvals.get(key)
            r = rvals.get(key)
            if r is None:
                problems.append("%s: replacement has no answer for %s" % (lib, key))
                continue
            compared += 1
            if rule == "EQ":
                if b != r:
                    problems.append("%s: %s: stock=%s replacement=%s" % (lib, key, b, r))
            elif rule == "BLOB_TABLE":
                want_b = aux_table.get(AUX_INPUTS.get(key, ""))
                if want_b != b:
                    problems.append(
                        "%s: %s: stock answered %s, extracted table says %s"
                        % (lib, key, b, want_b)
                    )
                if r != "0":
                    problems.append("%s: %s: replacement answered %s, must be 0" % (lib, key, r))
            elif rule == "BLOB_FAULTS":
                if not b.startswith("CRASH"):
                    problems.append("%s: %s: expected stock fault, got %s" % (lib, key, b))
                if r != "0":
                    problems.append("%s: %s: replacement answered %s, want 0" % (lib, key, r))
            elif rule == "LOG_RET":
                try:
                    int(b)
                except ValueError:
                    problems.append("%s: %s: stock answered %s, expected a number" % (lib, key, b))
                if r != "0":
                    problems.append("%s: %s: replacement answered %s, want 0" % (lib, key, r))
            elif rule == "SKIP":
                pass
            else:
                problems.append("%s: %s: unknown rule %s" % (lib, key, rule))

        blog, border2 = read_log(bl_log)
        rlog, rorder2 = read_log(rp_log)
        if border2 != rorder2:
            problems.append(
                "%s: emulator log sections differ: stock=%s replacement=%s"
                % (lib, [s for s in border2 if s not in rorder2], [s for s in rorder2 if s not in border2])
            )
        for sec in blog:
            bl = list(blog[sec])
            rl = list(rlog.get(sec, []))
            if sec in WORKER_SECTIONS:
                bl = [l for l in bl if not is_worker_line(l)]
            if bl != rl:
                problems.append(
                    "%s: emulator log for %r differs:\n      stock:       %s\n      replacement: %s"
                    % (lib, sec, bl, rl)
                )
            compared += 1

    if problems:
        print("gedlib: FAIL (%d differences)" % len(problems))
        for p in problems:
            print("  - %s" % p)
        return 1
    print("gedlib: PASS (%d answers and sections compared)" % compared)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
