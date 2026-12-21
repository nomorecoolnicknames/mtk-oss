#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Extract the CCCI port-name table from a stock muxreport binary.

The table is 38 rows of {int id; char name[7][32];} in the binary's .data
section.  It is vendor data, so it is generated at build or test time from the
phone's own stock file and never committed to the repository.

At build time the device names STOCK_BINARY in BoardConfig.mk as
MTKOSS_ccci_MUXREPORT (see components/ccci/CONFIG.md).

Usage:
    tools/ccci-port-table.py [--header OUT.h] STOCK_BINARY
    tools/ccci-port-table.py [--header OUT.h]   # uses $MTKOSS_ccci_MUXREPORT or $MTKOSS_SYSROOT
"""
import argparse
import os
import struct
import sys

ROW_SIZE = 4 + 7 * 32
ROWS = 38
COLS = 7


def read_elf_section(data, name):
    if data[:4] != b"\x7fELF" or data[5] != 1:
        raise ValueError("not a little-endian ELF file")
    if data[4] == 1:  # ELF32
        e_shoff = struct.unpack_from("<I", data, 0x20)[0]
        e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", data, 0x2E)
        shfmt, off_off, offfmt = "<IIIIII", 0x10, "<I"
    elif data[4] == 2:  # ELF64 (the M5c muxreport is AArch64)
        e_shoff = struct.unpack_from("<Q", data, 0x28)[0]
        e_shentsize, e_shnum, e_shstrndx = struct.unpack_from("<HHH", data, 0x3A)
        shfmt, off_off, offfmt = "<IIQQQQ", 0x18, "<Q"
    else:
        raise ValueError("ELF class %d is neither 32 nor 64 bit" % data[4])
    shstr_off = struct.unpack_from(
        offfmt, data, e_shoff + e_shstrndx * e_shentsize + off_off
    )[0]
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        fields = struct.unpack_from(shfmt, data, off)
        sh_name, sh_offset, sh_size = fields[0], fields[4], fields[5]
        end = data.index(b"\0", shstr_off + sh_name)
        section = data[shstr_off + sh_name : end].decode("latin1")
        if section == name:
            return data[sh_offset : sh_offset + sh_size]
    raise ValueError("section %s not found" % name)


def parse_table(data):
    sec = read_elf_section(data, ".data")
    # The table does not have to start at offset 0 or fill .data: the M5c
    # muxreport keeps an 8-byte prefix before the same 38 rows.  Find the
    # offset whose rows all carry id == row index, and require exactly one.
    last = len(sec) - ROWS * ROW_SIZE
    starts = [
        off
        for off in range(0, last + 1, 4)
        if all(struct.unpack_from("<i", sec, off + r * ROW_SIZE)[0] == r for r in range(ROWS))
    ]
    if len(starts) != 1:
        raise ValueError(".data holds %d candidate port tables, expected 1" % len(starts))
    base0 = starts[0]
    rows = []
    for r in range(ROWS):
        base = base0 + r * ROW_SIZE
        row_id = struct.unpack_from("<i", sec, base)[0]
        cells = []
        for c in range(COLS):
            raw = sec[base + 4 + c * 32 : base + 4 + (c + 1) * 32]
            cell = raw.split(b"\0", 1)[0]
            if not cell:
                raise ValueError("row %d cell %d is empty" % (r, c))
            text = cell.decode("utf-8")
            if any(ord(ch) < 0x20 or ord(ch) > 0x7E for ch in text):
                raise ValueError("row %d cell %d is not printable: %r" % (r, c, text))
            cells.append(text)
        rows.append((row_id, cells))
    return rows


def c_string(text):
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


def emit_header(rows, path):
    cells = rows[1][1]
    names = (
        ("CCCI_PORT_MD1_UEM_TX", 0),
        ("CCCI_PORT_MD1_IOCTL0_SYS1", 1),
        ("CCCI_PORT_MD1_IOCTL0_SYS2", 2),
        ("CCCI_PORT_MD2_IOCTL0", 3),
        ("CCCI_PORT_MD5_NULL", 4),
        ("CCCI_PORT_MD5_EEMCS_MUXRP", 5),
        ("CCCI_PORT_MD5_EMD_CTL1", 6),
    )
    lines = [
        "/* SPDX-License-Identifier: Apache-2.0 */",
        "/* Generated from the phone's stock muxreport by tools/ccci-port-table.py. */",
        "#ifndef CCCI_PORT_TABLE_GENERATED_H",
        "#define CCCI_PORT_TABLE_GENERATED_H",
        "#define CCCI_STOCK_PORT_TABLE_ROWS %d" % ROWS,
        "#define CCCI_STOCK_PORT_TABLE_COLS %d" % COLS,
    ]
    for macro, idx in names:
        lines.append("#define %s %s" % (macro, c_string(cells[idx])))
    lines.append(
        "static const char *const ccci_stock_port_table[CCCI_STOCK_PORT_TABLE_ROWS]"
        "[CCCI_STOCK_PORT_TABLE_COLS] __attribute__((unused)) = {"
    )
    for _row_id, row in rows:
        lines.append("    { " + ", ".join(c_string(c) for c in row) + " },")
    lines.append("};")
    lines.append("#endif")
    with open(path, "w") as fh:
        fh.write("\n".join(lines) + "\n")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("binary", nargs="?")
    ap.add_argument("--header", help="write the generated C header here")
    ap.add_argument("--dump", action="store_true", help="print the table as text")
    args = ap.parse_args()
    binary = args.binary
    if not binary:
        binary = os.environ.get("MTKOSS_ccci_MUXREPORT")
    if not binary:
        root = os.environ.get("MTKOSS_SYSROOT")
        if not root:
            print("no binary and MTKOSS_ccci_MUXREPORT/MTKOSS_SYSROOT is not set", file=sys.stderr)
            return 2
        binary = os.path.join(root, "system", "bin", "muxreport")
    try:
        with open(binary, "rb") as fh:
            rows = parse_table(fh.read())
    except (OSError, ValueError) as exc:
        print("ccci-port-table: %s: %s" % (binary, exc), file=sys.stderr)
        return 1
    if args.header:
        emit_header(rows, args.header)
    if args.dump or not args.header:
        for row_id, cells in rows:
            print("%2d\t%s" % (row_id, "\t".join(cells)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
