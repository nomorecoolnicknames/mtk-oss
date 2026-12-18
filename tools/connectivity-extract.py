#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Extract stock-binary tables for the connectivity component.

The chip-id list accepted by the loader and the Bluetooth default-table
placeholder addresses exist only inside the stock binaries.  They are read
from files the device names in BoardConfig.mk (CONFIG.md) at build/test time
and emitted as C headers; none of those bytes are stored in this repository.

  tools/connectivity-extract.py --loader PATH --bt-lib PATH --out-dir OUT
"""

import argparse
import os
import struct
import sys


def read_blob(path):
    try:
        with open(path, "rb") as fp:
            return fp.read()
    except OSError as exc:
        sys.stderr.write("connectivity-extract: cannot read %s: %s\n" % (path, exc))
        raise SystemExit(2)


def extract_loader_chips(loader):
    # wmt_loader main: the 19-entry int array at 0x3600 (SPEC.md, wmt_loader §3).
    data = read_blob(loader)
    offset = 0x3600
    count = 19
    if len(data) < offset + count * 4:
        sys.stderr.write("connectivity-extract: wmt_loader is too short\n")
        raise SystemExit(2)
    ids = struct.unpack_from("<%dI" % count, data, offset)
    if any(v == 0 or v > 0xffff for v in ids):
        sys.stderr.write("connectivity-extract: unexpected chip-id table in wmt_loader\n")
        raise SystemExit(2)
    return ids


def extract_bt_placeholders(bt_lib):
    # libbluetooth_mtk.so default records (SPEC.md, ap_nvram_btradio_struct):
    # each entry's first six bytes are the chip-id placeholder address.
    data = read_blob(bt_lib)
    record_offsets = (
        0x4338,
        0x4398,
        0x43E8,
        0x5398,
        0x53E8,
        0x5428,
        0x5468,
        0x54A8,
        0x54E8,
        0x5528,
    )
    addrs = []
    for offset in record_offsets:
        if offset + 6 > len(data):
            sys.stderr.write("connectivity-extract: libbluetooth_mtk.so is too short\n")
            raise SystemExit(2)
        addrs.append(data[offset : offset + 6])
    return addrs


def write_if_changed(path, text):
    try:
        with open(path, "r") as fp:
            if fp.read() == text:
                return
    except OSError:
        pass
    with open(path, "w") as fp:
        fp.write(text)


def emit_loader_header(ids):
    lines = [
        "// SPDX-License-Identifier: Apache-2.0",
        "/* Generated from the stock wmt_loader at build/test time; do not edit. */",
        "#pragma once",
        "",
        "#include <stdint.h>",
        "",
        "#define CONNECTIVITY_KNOWN_CHIP_ID_COUNT %d" % len(ids),
        "static const uint32_t connectivity_known_chip_ids[CONNECTIVITY_KNOWN_CHIP_ID_COUNT] = {",
    ]
    for i in range(0, len(ids), 5):
        chunk = ", ".join("0x%04x" % v for v in ids[i : i + 5])
        lines.append("        %s," % chunk)
    lines.append("};")
    lines.append("")
    return "\n".join(lines)


def emit_bt_header(addrs):
    lines = [
        "// SPDX-License-Identifier: Apache-2.0",
        "/* Generated from the stock libbluetooth_mtk.so at build/test time; do not edit. */",
        "#pragma once",
        "",
        "#include <stdint.h>",
        "",
        "#define CONNECTIVITY_BT_PLACEHOLDER_COUNT %d" % len(addrs),
        "static const uint8_t",
        "        connectivity_bt_placeholder_addrs[CONNECTIVITY_BT_PLACEHOLDER_COUNT][6] = {",
    ]
    for addr in addrs:
        lines.append("        {%s}," % ", ".join("0x%02x" % b for b in addr))
    lines.append("};")
    lines.append("")
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--loader", required=True,
                        help="the phone's stock system/bin/wmt_loader")
    parser.add_argument("--bt-lib", required=True,
                        help="the phone's stock system/lib/libbluetooth_mtk.so")
    parser.add_argument("--out-dir", required=True)
    args = parser.parse_args()
    os.makedirs(args.out_dir, exist_ok=True)
    write_if_changed(
        os.path.join(args.out_dir, "connectivity_loader_tables.h"),
        emit_loader_header(extract_loader_chips(args.loader)),
    )
    write_if_changed(
        os.path.join(args.out_dir, "connectivity_bt_tables.h"),
        emit_bt_header(extract_bt_placeholders(args.bt_lib)),
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
