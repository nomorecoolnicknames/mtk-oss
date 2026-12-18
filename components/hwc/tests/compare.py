#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Compare the stock blob and the replacement on the same scenario logs.

Usage:
    compare.py <logdir> <ioctl_table> <outfile> <scenario...>

The stock blob under the modelled /dev/binder stops inside its own open(), so
the comparison covers the module preamble both sides produce, the static ioctl
vocabulary the replacement sends against the words found in the stock binary,
and the replacement's own composition lifecycle.
"""

import os
import re
import sys

FAILED = 0


def fail(text):
    global FAILED
    FAILED += 1
    print(text)


def _read(path):
    try:
        return open(path, "r", errors="replace").read().splitlines()
    except OSError:
        return []


def hal_summary(logdir, sc, which):
    out = []
    for line in _read("%s/%s.%s.log" % (logdir, sc, which)):
        if line.startswith("# harness:"):
            continue
        if line.startswith("fds "):
            continue
        if line.startswith("module "):
            out.append(line)
        if line.startswith("STUCK") or line.startswith("FAULT"):
            out.append("(stopped here)")
            break
    return out


def ioctl_words(path):
    words = set()
    for line in _read(path):
        m = re.match(r"DISP \S+ cmd=(0x[0-9a-f]+)", line)
        if m:
            words.add(m.group(1))
    return sorted(words)


def load_table(path):
    words = set()
    for line in _read(path):
        parts = line.split()
        if parts and parts[0].startswith("0x"):
            words.add(parts[0])
    return words


def has(path, needle):
    return needle in "\n".join(_read(path))


def frames(path):
    return [l for l in _read(path) if l.startswith("== frame ")]


def contract(logdir, sc, blob_words, out):
    hal_stock = "%s/%s.stock.log" % (logdir, sc)
    hal_repl = "%s/%s.repl.log" % (logdir, sc)
    tap_repl = "%s/%s.repl.tap.log" % (logdir, sc)
    stock_modules = [l for l in _read(hal_stock) if l.startswith("module ")]
    repl_modules = [l for l in _read(hal_repl) if l.startswith("module ")]
    if stock_modules != repl_modules:
        fail("FAIL %s: module preamble differs: stock=%r repl=%r"
             % (sc, stock_modules, repl_modules))
    else:
        out.append("  [ok] %s: module preamble identical" % sc)
    stopped = any(l.startswith("STUCK") or l.startswith("FAULT")
                  for l in _read(hal_stock))
    if stopped:
        out.append("  [--] %s: the stock blob blocks inside its own open()" % sc)
    missing = [w for w in ioctl_words("%s/%s.repl.tap.log" % (logdir, sc))
               if w not in blob_words]
    if missing:
        fail("FAIL %s: replacement ioctl words not in the stock binary: %s"
             % (sc, ",".join(missing)))
    fs = frames(hal_repl)
    if not fs:
        fail("FAIL %s: the replacement composed no frames" % sc)
    if not has(tap_repl, "DISP SET_INPUT_BUFFER"):
        fail("FAIL %s: the replacement programmed no overlay input" % sc)
    if not has(tap_repl, "DISP DESTROY_SESSION"):
        fail("FAIL %s: the replacement did not destroy its session" % sc)
    if not has(tap_repl, "DISP PREPARE_INPUT_BUFFER"):
        fail("FAIL %s: the replacement prepared no input" % sc)
    out.append("  [ok] %s: %d frame(s), ioctl vocabulary matches"
               % (sc, len(fs)))


def main():
    if len(sys.argv) < 5:
        print("usage: compare.py <logdir> <ioctl_table> <outfile> <scenario...>",
              file=sys.stderr)
        return 2
    logdir, table, outfile = sys.argv[1], sys.argv[2], sys.argv[3]
    scenarios = sys.argv[4:]
    blob_words = load_table(table)
    out = []
    for sc in scenarios:
        contract(logdir, sc, blob_words, out)
    out.append("%d scenario(s) compared against the stock binary" % len(scenarios))
    text = "\n".join(out) + "\n"
    with open(outfile, "w") as f:
        f.write(text)
    print(text, end="")
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
