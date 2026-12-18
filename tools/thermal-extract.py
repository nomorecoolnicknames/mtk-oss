#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Extract the stock thermal repeater's CCCI port device table.

The table exists only inside the closed `bin/thermal`; it is generated from
the user's own system tree at build/test time and never stored in this
repository. Each of the five records is a 32-bit record number followed by
seven NUL-terminated NUL-padded 32-byte device-node paths.

The stock binary is named by the device's BoardConfig variable
`MTKOSS_thermal_CCCI_PORTS` (or `--module`); when neither is set the script
falls back to `$MTKOSS_SYSROOT/system/bin/thermal`.

    tools/thermal-extract.py --sysroot "$MTKOSS_SYSROOT" \
        --platform "$MTKOSS_PLATFORM" --out-dir OUT
"""

import argparse
import os
import struct
import sys

from mtkoss_elf import ELFFile

RECORD_SIZE = 0xE4
RECORD_COUNT = 5
SLOT_SIZE = 32
SLOT_COUNT = 7


class Image:
    def __init__(self, path):
        self.path = path
        self.fp = open(path, "rb")
        self.elf = ELFFile(self.fp)
        if self.elf.elfclass != 32 or not self.elf.little_endian:
            raise ValueError("%s: not a 32-bit little-endian ELF" % path)
        self.sections = []
        for sec in self.elf.iter_sections():
            if sec["sh_type"] == "SHT_NOBITS" or sec["sh_size"] == 0:
                continue
            self.sections.append((sec.name, sec["sh_addr"], sec["sh_size"], sec.data()))

    def close(self):
        self.fp.close()

    def c_string_field(self, raw):
        nul = raw.find(b"\0")
        if nul < 0:
            raise ValueError("%s: unterminated table string" % self.path)
        try:
            text = raw[:nul].decode("ascii")
        except UnicodeDecodeError:
            raise ValueError("%s: non-ASCII table string" % self.path)
        if text and not text.startswith("/dev/"):
            raise ValueError("%s: unexpected table path %r" % (self.path, text))
        return text


def parse_records(image, base, data):
    if base + RECORD_COUNT * RECORD_SIZE > len(data):
        raise ValueError("%s: table crosses section end" % image.path)
    records = []
    for index in range(RECORD_COUNT):
        off = base + index * RECORD_SIZE
        rec_id = struct.unpack_from("<I", data, off)[0]
        if rec_id != index:
            raise ValueError("%s: record %d has id %d" % (image.path, index, rec_id))
        slots = []
        for slot in range(SLOT_COUNT):
            start = off + 4 + slot * SLOT_SIZE
            raw = data[start : start + SLOT_SIZE]
            slots.append(image.c_string_field(raw))
        records.append(slots)
    return records


def find_table(image):
    for _, _, _, data in image.sections:
        limit = len(data) - RECORD_COUNT * RECORD_SIZE
        if limit < 0:
            continue
        for base in range(0, limit + 1, 4):
            if struct.unpack_from("<I", data, base)[0] != 0:
                continue
            try:
                records = parse_records(image, base, data)
            except ValueError:
                continue
            if any(any(slot for slot in slots) for slots in records):
                return records
    raise ValueError("%s: CCCI port table not found" % image.path)


def c_string(text):
    out = ['"']
    for ch in text:
        if ch == 0x22:
            out.append('\\"')
        elif ch == 0x5C:
            out.append("\\\\")
        elif 0x20 <= ord(ch) < 0x7F:
            out.append(ch)
        else:
            out.append("\\%03o" % ord(ch))
    out.append('"')
    return "".join(out)


def emit_header(records):
    lines = [
        "// SPDX-License-Identifier: Apache-2.0",
        "/* Generated from the stock thermal repeater at build/test time; do not edit. */",
        "#ifndef THERMAL_CCCI_PORTS_GENERATED_H",
        "#define THERMAL_CCCI_PORTS_GENERATED_H",
        "",
        "#define THERMAL_CCCI_PORT_RECORDS %d" % len(records),
        "#define THERMAL_CCCI_PORT_SLOTS %d" % SLOT_COUNT,
        "",
        "static const char *const thermal_ccci_ports[THERMAL_CCCI_PORT_RECORDS][THERMAL_CCCI_PORT_SLOTS] = {",
    ]
    for slots in records:
        lines.append("    {")
        for slot in slots:
            lines.append("        %s," % (c_string(slot) if slot else "0"))
        lines.append("    },")
    lines += [
        "};",
        "",
        "#endif /* THERMAL_CCCI_PORTS_GENERATED_H */",
        "",
    ]
    return "\n".join(lines)


def write_if_changed(path, text):
    try:
        with open(path, "r") as fp:
            if fp.read() == text:
                return
    except OSError:
        pass
    with open(path, "w") as fp:
        fp.write(text)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--sysroot", default=os.environ.get("MTKOSS_SYSROOT"))
    parser.add_argument("--platform", default=os.environ.get("MTKOSS_PLATFORM"))
    parser.add_argument("--module")
    parser.add_argument("--out-dir", required=True)
    args = parser.parse_args()

    module = args.module or os.environ.get("MTKOSS_thermal_CCCI_PORTS")
    if not module:
        if not args.sysroot:
            sys.stderr.write(
                "thermal-extract: set MTKOSS_thermal_CCCI_PORTS, or MTKOSS_SYSROOT/pass --sysroot\n")
            return 2
        module = os.path.join(args.sysroot, "system/bin/thermal")

    try:
        image = Image(module)
        try:
            records = find_table(image)
        finally:
            image.close()
        os.makedirs(args.out_dir, exist_ok=True)
        write_if_changed(os.path.join(args.out_dir, "thermal_ccci_ports.h"), emit_header(records))
    except (OSError, ValueError) as exc:
        sys.stderr.write("thermal-extract: %s\n" % exc)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
