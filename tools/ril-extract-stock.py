#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Extract the channel-node table from a stock mtk-ril.so.

The vendor RIL carries the table of multiplexer device paths as strings in
its read-only data.  That table is vendor data, so it is generated from the
user's own system tree at build or test time and never stored in the
repository.

At build time the device names the stock binary in BoardConfig.mk as
MTKOSS_ril_STOCK_LIB (components/ril/CONFIG.md); tests fall back to
$MTKOSS_SYSROOT/system/lib/mtk-ril.so.

Usage:
    tools/ril-extract-stock.py --stock-lib "$MTKOSS_ril_STOCK_LIB" --out-dir OUT
    tools/ril-extract-stock.py --sysroot "$MTKOSS_SYSROOT" --out-dir OUT
"""
import argparse
import os
import sys

PREFIX = b"/dev/radio/"


def extract_paths(data):
    paths = []
    seen = set()
    start = 0
    while True:
        pos = data.find(PREFIX, start)
        if pos < 0:
            break
        end = data.find(b"\0", pos)
        if end < 0:
            break
        raw = data[pos:end]
        start = end + 1
        try:
            text = raw.decode("ascii")
        except UnicodeDecodeError:
            continue
        if not text.startswith("/dev/radio/"):
            continue
        if any(ord(ch) < 0x20 or ord(ch) > 0x7E for ch in text):
            continue
        if text in seen:
            continue
        seen.add(text)
        paths.append(text)
    return paths


def c_string(text):
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


def emit_header(paths, outpath):
    lines = [
        "// SPDX-License-Identifier: Apache-2.0",
        "/* Generated from the stock RIL by tools/ril-extract-stock.py; do not edit. */",
        "#ifndef RIL_STOCK_GENERATED_H",
        "#define RIL_STOCK_GENERATED_H",
        "#define RIL_STOCK_CHANNEL_COUNT %d" % len(paths),
        "#define RIL_STOCK_CHANNELS(X) \\",
    ]
    for index, path in enumerate(paths):
        basename = path[len(PREFIX) :]
        suffix = " \\" if index + 1 < len(paths) else ""
        lines.append(
            "    X(%d, %s, %s)%s" % (index, c_string(path), c_string(basename), suffix)
        )
    lines += ["", "#endif /* RIL_STOCK_GENERATED_H */", ""]
    text = "\n".join(lines)
    try:
        with open(outpath, "r") as fh:
            if fh.read() == text:
                return
    except OSError:
        pass
    with open(outpath, "w") as fh:
        fh.write(text)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--stock-lib", "--module", dest="stock_lib",
                        default=os.environ.get("MTKOSS_ril_STOCK_LIB"))
    parser.add_argument("--sysroot", default=os.environ.get("MTKOSS_SYSROOT"))
    parser.add_argument("--out-dir", required=True)
    args = parser.parse_args()

    module = args.stock_lib
    if not module:
        if not args.sysroot:
            sys.stderr.write("ril-extract-stock: set MTKOSS_ril_STOCK_LIB or "
                             "MTKOSS_SYSROOT, or pass --stock-lib\n")
            return 2
        module = os.path.join(args.sysroot, "system", "lib", "mtk-ril.so")
    try:
        with open(module, "rb") as fh:
            paths = extract_paths(fh.read())
    except OSError as exc:
        sys.stderr.write("ril-extract-stock: %s\n" % exc)
        return 2
    if not paths:
        sys.stderr.write("ril-extract-stock: %s: no /dev/radio channel paths found\n" % module)
        return 2
    os.makedirs(args.out_dir, exist_ok=True)
    emit_header(paths, os.path.join(args.out_dir, "ril_stock_generated.h"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
