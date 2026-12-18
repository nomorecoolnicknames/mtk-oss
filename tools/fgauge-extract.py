#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Extract the stock libfgauge.so exported-symbol table.

The symbol table lives only inside the closed library, so it is generated
from the user's own copy at build or test time and never stored in this
repository.  A device names that file in BoardConfig.mk as
MTKOSS_fgauge_STOCK_LIB; the build passes it with --stock-lib.  Tests fall
back to $MTKOSS_SYSROOT/system/lib/libfgauge.so.  The generated header names
the entry point the stock fuelgauged daemon resolves and lists the exported
symbols.

    tools/fgauge-extract.py --stock-lib "$MTKOSS_fgauge_STOCK_LIB" --header OUT.h
    tools/fgauge-extract.py --sysroot "$MTKOSS_SYSROOT" --header OUT.h
"""

import argparse
import os
import sys

from mtkoss_elf import ELFFile

SETUP_SYMBOL = "libfgauge_setup"


def c_string(text):
    out = ['"']
    for ch in text:
        if ch == '"':
            out.append('\\"')
        elif ch == "\\":
            out.append("\\\\")
        else:
            out.append(ch)
    out.append('"')
    return "".join(out)


def read_symbols(path):
    with open(path, "rb") as fp:
        elf = ELFFile(fp)
        if elf.elfclass != 32 or not elf.little_endian:
            raise ValueError("%s: not a 32-bit little-endian ELF" % path)
        section = elf.get_section_by_name(".dynsym")
        if section is None:
            raise ValueError("%s: no .dynsym section" % path)
        symbols = []
        for sym in section.iter_symbols():
            if not sym.name or sym["st_shndx"] == "SHN_UNDEF":
                continue
            if sym["st_info"]["bind"] not in ("STB_GLOBAL", "STB_WEAK"):
                continue
            if sym["st_info"]["type"] not in ("STT_FUNC", "STT_OBJECT"):
                continue
            symbols.append((sym.name, sym["st_value"], sym["st_size"]))
    symbols.sort()
    if not any(name == SETUP_SYMBOL for name, _, _ in symbols):
        raise ValueError("%s: exported symbol %s not found" % (path, SETUP_SYMBOL))
    return symbols


def emit_header(symbols, path):
    lines = [
        "/* SPDX-License-Identifier: Apache-2.0 */",
        "/* Generated from the phone's stock libfgauge.so by tools/fgauge-extract.py. */",
        "#ifndef MTKOSS_FGAUGE_STOCK_SYMBOLS_GENERATED_H",
        "#define MTKOSS_FGAUGE_STOCK_SYMBOLS_GENERATED_H",
        "",
        "struct fgauge_stock_symbol {",
        "    const char *name;",
        "    unsigned long address;",
        "    unsigned long size;",
        "};",
        "",
        "static const struct fgauge_stock_symbol fgauge_stock_symbols[]"
        " __attribute__((unused)) = {",
    ]
    for name, value, size in symbols:
        lines.append("    {%s, 0x%x, 0x%x}," % (c_string(name), value, size))
    lines += [
        "};",
        "#define FGAUGE_STOCK_SYMBOL_COUNT %d" % len(symbols),
        "#define FGAUGE_STOCK_SETUP_SYMBOL %s" % c_string(SETUP_SYMBOL),
        "#endif /* MTKOSS_FGAUGE_STOCK_SYMBOLS_GENERATED_H */",
        "",
    ]
    directory = os.path.dirname(os.path.abspath(path))
    os.makedirs(directory, exist_ok=True)
    with open(path, "w") as fp:
        fp.write("\n".join(lines))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "--stock-lib",
        default=os.environ.get("MTKOSS_fgauge_STOCK_LIB"),
        help="stock libfgauge.so named by BoardConfig.mk MTKOSS_fgauge_STOCK_LIB",
    )
    parser.add_argument("--sysroot", default=os.environ.get("MTKOSS_SYSROOT"))
    parser.add_argument("--header", required=True)
    args = parser.parse_args()
    if args.stock_lib:
        stock = args.stock_lib
    elif args.sysroot:
        stock = os.path.join(args.sysroot, "system/lib/libfgauge.so")
    else:
        sys.stderr.write(
            "fgauge-extract: set MTKOSS_fgauge_STOCK_LIB, MTKOSS_SYSROOT or pass --stock-lib\n"
        )
        return 2
    try:
        symbols = read_symbols(stock)
        emit_header(symbols, args.header)
    except (OSError, ValueError) as exc:
        sys.stderr.write("fgauge-extract: %s\n" % exc)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
