#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Extract the stub symbols that the stock image imports.

The set of symbols other binaries import from libaed.so, libmrdump.so and
libperfservicenative.so exists only in the phone's own system tree, so it is
computed from $MTKOSS_SYSROOT at test time and never stored in this repository.
The generated header lists the imported symbols grouped per library.

    tools/stubs-extract.py --sysroot "$MTKOSS_SYSROOT" --out-dir OUT
"""

import argparse
import os
import sys

from mtkoss_elf import ELFFile, ELFError

LIBRARIES = {
    "libaed": "libaed.so",
    "libmrdump": "libmrdump.so",
    "libperfservicenative": "libperfservicenative.so",
}
SCAN_DIRS = ("lib", "lib/hw", "lib/egl", "bin", "xbin")
TOOLCHAIN_PREFIXES = ("__aeabi_", "__gnu_", "__cxa_")


def is_elf(path):
    try:
        with open(path, "rb") as fp:
            return fp.read(4) == b"\x7fELF"
    except OSError:
        return False


def exported_symbols(path):
    try:
        with open(path, "rb") as fp:
            elf = ELFFile(fp)
            if elf.elfclass != 32 or not elf.little_endian:
                raise ValueError("%s: not a 32-bit little-endian ELF" % path)
            section = elf.get_section_by_name(".dynsym")
            if section is None:
                raise ValueError("%s: no .dynsym section" % path)
            names = set()
            for sym in section.iter_symbols():
                if not sym.name or sym["st_shndx"] == "SHN_UNDEF":
                    continue
                if sym["st_info"]["bind"] not in ("STB_GLOBAL", "STB_WEAK"):
                    continue
                if sym.name.startswith(TOOLCHAIN_PREFIXES):
                    continue
                names.add(sym.name)
            return names
    except (OSError, ELFError) as exc:
        raise ValueError("%s: %s" % (path, exc))


def undefined_symbols(path):
    try:
        with open(path, "rb") as fp:
            elf = ELFFile(fp)
            if elf.elfclass != 32 or not elf.little_endian:
                return set()
            section = elf.get_section_by_name(".dynsym")
            if section is None:
                return set()
            return {
                sym.name
                for sym in section.iter_symbols()
                if sym.name and sym["st_shndx"] == "SHN_UNDEF"
            }
    except (OSError, ELFError):
        return set()


def scan_files(system_dir):
    for subdir in SCAN_DIRS:
        root = os.path.join(system_dir, subdir)
        if not os.path.isdir(root):
            continue
        for directory, _, names in os.walk(root):
            for name in sorted(names):
                path = os.path.join(directory, name)
                if os.path.isfile(path) and is_elf(path):
                    yield path


def extract_imports(system_dir):
    exports = {}
    for key, filename in LIBRARIES.items():
        path = os.path.join(system_dir, "lib", filename)
        exports[key] = exported_symbols(path)

    imports = {key: set() for key in LIBRARIES}
    for path in scan_files(system_dir):
        for name in undefined_symbols(path):
            for key, symbols in exports.items():
                if name in symbols:
                    imports[key].add(name)
    return imports


def c_string(text):
    out = ['"']
    for ch in text:
        if ch == '"':
            out.append('\\"')
        elif ch == "\\":
            out.append("\\\\")
        elif 0x20 <= ord(ch) < 0x7F:
            out.append(ch)
        else:
            out.append("\\%03o" % ord(ch))
    out.append('"')
    return "".join(out)


def emit_header(imports, outpath):
    lines = [
        "// SPDX-License-Identifier: Apache-2.0",
        "/* Generated from the stock system tree by tools/stubs-extract.py; do not edit. */",
        "#ifndef STUBS_SYMBOLS_GENERATED_H",
        "#define STUBS_SYMBOLS_GENERATED_H",
        "",
    ]
    for key in LIBRARIES:
        symbols = sorted(imports[key])
        macro = key.upper()
        lines.append("#define STUBS_%s_IMPORTED_COUNT %d" % (macro, len(symbols)))
        size = len(symbols) if symbols else 1
        lines.append(
            "static const char *const stubs_%s_imported_symbols[%d] = {"
            % (key, size)
        )
        for name in symbols:
            lines.append("    %s," % c_string(name))
        lines += ["};", ""]
    lines += ["#endif /* STUBS_SYMBOLS_GENERATED_H */", ""]
    text = "\n".join(lines)
    try:
        with open(outpath, "r") as fp:
            if fp.read() == text:
                return
    except OSError:
        pass
    with open(outpath, "w") as fp:
        fp.write(text)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--sysroot", default=os.environ.get("MTKOSS_SYSROOT"))
    parser.add_argument("--out-dir", required=True)
    args = parser.parse_args()

    if not args.sysroot:
        sys.stderr.write("stubs-extract: set MTKOSS_SYSROOT or pass --sysroot\n")
        return 2
    system_dir = os.path.join(args.sysroot, "system")
    try:
        imports = extract_imports(system_dir)
    except (OSError, ValueError) as exc:
        sys.stderr.write("stubs-extract: %s\n" % exc)
        return 2
    os.makedirs(args.out_dir, exist_ok=True)
    emit_header(imports, os.path.join(args.out_dir, "stubs_symbols.h"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
