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
import re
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


# The tables are found by their content, so no phone needs to give an offset: the
# chip-id table is the only run of 19 nonzero 16-bit ids that starts with the three
# combo chips (MT6620, MT6628, MT6630), and the Bluetooth default records each start
# with a placeholder address 00:00:46:<chip id>:01. Both layouts are the same in the
# CT07 (ELF32) and Meizu M5c (ELF64) files; only their places differ.
LOADER_TABLE_COUNT = 19
LOADER_TABLE_HEAD = struct.pack("<3I", 0x6620, 0x6628, 0x6630)


def extract_loader_chips(loader, table_offset=None):
    # wmt_loader main: the 19-entry int array (SPEC.md, wmt_loader §3).
    data = read_blob(loader)
    count = LOADER_TABLE_COUNT
    if table_offset is None:
        found = [m.start() for m in re.finditer(re.escape(LOADER_TABLE_HEAD), data)
                 if m.start() % 4 == 0 and len(data) >= m.start() + count * 4]
        if len(found) != 1:
            sys.stderr.write("connectivity-extract: %d chip-id tables in wmt_loader, expected 1;"
                             " give --loader-table-offset\n" % len(found))
            raise SystemExit(2)
        table_offset = found[0]
    if len(data) < table_offset + count * 4:
        sys.stderr.write("connectivity-extract: wmt_loader is too short\n")
        raise SystemExit(2)
    ids = struct.unpack_from("<%dI" % count, data, table_offset)
    if any(v == 0 or v > 0xffff for v in ids):
        sys.stderr.write("connectivity-extract: unexpected chip-id table in wmt_loader\n")
        raise SystemExit(2)
    return ids


BT_PLACEHOLDER = re.compile(rb"\x00\x00\x46..\x01", re.S)


def extract_bt_placeholders(bt_lib, record_offsets=None):
    # libbluetooth_mtk.so default records (SPEC.md, ap_nvram_btradio_struct):
    # each record's first six bytes are the chip-id placeholder address. The
    # daemon only asks whether an address is one of them, so the distinct
    # addresses in file order are the table.
    data = read_blob(bt_lib)
    addrs = []
    if record_offsets is None:
        for m in BT_PLACEHOLDER.finditer(data):
            if m.group(0) not in addrs:
                addrs.append(m.group(0))
        if not addrs:
            sys.stderr.write("connectivity-extract: no placeholder records in libbluetooth_mtk.so\n")
            raise SystemExit(2)
        return addrs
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
    parser.add_argument("--loader-table-offset", type=lambda v: int(v, 0), default=None,
                        help="override: file offset of the chip-id table (found by content otherwise)")
    parser.add_argument("--bt-lib", required=True,
                        help="the phone's stock system/lib/libbluetooth_mtk.so")
    parser.add_argument("--bt-record-offsets", default=None,
                        help="override: comma-separated file offsets of the default records"
                             " (found by content otherwise)")
    parser.add_argument("--out-dir", required=True)
    args = parser.parse_args()
    os.makedirs(args.out_dir, exist_ok=True)
    write_if_changed(
        os.path.join(args.out_dir, "connectivity_loader_tables.h"),
        emit_loader_header(extract_loader_chips(args.loader, args.loader_table_offset)),
    )
    write_if_changed(
        os.path.join(args.out_dir, "connectivity_bt_tables.h"),
        emit_bt_header(extract_bt_placeholders(
            args.bt_lib,
            tuple(int(v, 0) for v in args.bt_record_offsets.split(","))
            if args.bt_record_offsets else None)),
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
