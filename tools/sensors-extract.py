#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Extract the stock sensors HAL's sensor_t list from the phone's binary.

The table is data that exists only inside the closed sensors HAL, so it is
generated from the user's own system tree at build/test time and never stored
in this repository.

    tools/sensors-extract.py --sysroot "$MTKOSS_SYSROOT" \
        --platform "$MTKOSS_PLATFORM" --out-dir OUT
    tools/sensors-extract.py --module /path/to/sensors.mt6737t.so --out-dir OUT

The module is the file a device names in BoardConfig.mk as
MTKOSS_sensors_STOCK_MODULE (or, for the tests, the stock module under
MTKOSS_SYSROOT).
"""

import argparse
import os
import struct
import sys

from mtkoss_elf import ELFFile

SENSOR_T_SIZE = 68


class Image:
    def __init__(self, path):
        self.path = path
        self.fp = open(path, "rb")
        self.elf = ELFFile(self.fp)
        if self.elf.elfclass != 32 or not self.elf.little_endian:
            raise ValueError("%s: not a 32-bit little-endian ELF" % path)
        self.segments = []
        for seg in self.elf.iter_segments():
            if seg["p_type"] != "PT_LOAD" or seg["p_filesz"] == 0:
                continue
            start = seg["p_vaddr"]
            end = start + seg["p_filesz"]
            self.segments.append((start, end, seg["p_offset"]))

    def close(self):
        self.fp.close()

    def segment_for(self, vaddr):
        for start, end, offset in self.segments:
            if start <= vaddr < end:
                return start, end, offset
        raise ValueError("%s: address 0x%x is not in a file-backed segment" % (self.path, vaddr))

    def read(self, vaddr, size):
        start, end, offset = self.segment_for(vaddr)
        if vaddr + size > end:
            raise ValueError("%s: read at 0x%x crosses segment end" % (self.path, vaddr))
        self.fp.seek(offset + (vaddr - start))
        data = self.fp.read(size)
        if len(data) != size:
            raise ValueError("%s: short read at 0x%x" % (self.path, vaddr))
        return data

    def cstring(self, vaddr):
        if vaddr == 0:
            return None
        start, end, offset = self.segment_for(vaddr)
        self.fp.seek(offset + (vaddr - start))
        data = self.fp.read(min(end - vaddr, 4096))
        nul = data.find(b"\0")
        if nul < 0:
            raise ValueError("%s: unterminated string at 0x%x" % (self.path, vaddr))
        return data[:nul]

    def symbol(self, name):
        for section_name in (".dynsym", ".symtab"):
            section = self.elf.get_section_by_name(section_name)
            if section is None:
                continue
            for sym in section.iter_symbols():
                if sym.name == name:
                    return sym["st_value"], sym["st_size"]
        raise ValueError("%s: symbol %s not found" % (self.path, name))


def c_string(raw):
    if raw is None:
        return "NULL"
    out = ['"']
    for ch in raw:
        if ch == 0x22:
            out.append('\\"')
        elif ch == 0x5C:
            out.append("\\\\")
        elif 0x20 <= ch < 0x7F:
            out.append(chr(ch))
        else:
            out.append("\\%03o" % ch)
    out.append('"')
    return "".join(out)


def c_float(value):
    if value != value or value in (float("inf"), float("-inf")):
        raise ValueError("non-finite float in sensor_t")
    text = format(value, ".9g")
    if "." not in text and "e" not in text and "E" not in text:
        text += ".0"
    return text + "f"


def extract_sensors(image):
    value, size = image.symbol("sSensorList")
    if size == 0:
        count = 1
    elif size % SENSOR_T_SIZE == 0:
        count = size // SENSOR_T_SIZE
    else:
        raise ValueError("sSensorList size %d is not a multiple of %d" % (size, SENSOR_T_SIZE))
    if count < 1:
        raise ValueError("sSensorList is empty")
    fmt = "<IIiiifffiIIIIiIII"
    sensors = []
    for index in range(count):
        raw = image.read(value + index * SENSOR_T_SIZE, SENSOR_T_SIZE)
        vals = struct.unpack(fmt, raw)
        sensors.append(
            {
                "name": image.cstring(vals[0]),
                "vendor": image.cstring(vals[1]),
                "version": vals[2],
                "handle": vals[3],
                "type": vals[4],
                "maxRange": vals[5],
                "resolution": vals[6],
                "power": vals[7],
                "minDelay": vals[8],
                "fifoReservedEventCount": vals[9],
                "fifoMaxEventCount": vals[10],
                "stringType": image.cstring(vals[11]),
                "requiredPermission": image.cstring(vals[12]),
                "maxDelay": vals[13],
                "flags": vals[14],
                "reserved": (vals[15], vals[16]),
            }
        )
    return sensors


def emit_header(sensors):
    lines = [
        "// SPDX-License-Identifier: Apache-2.0",
        "/* Generated from the stock sensors HAL at build/test time; do not edit. */",
        "#ifndef SENSORS_LIST_GENERATED_H",
        "#define SENSORS_LIST_GENERATED_H",
        "",
        "#include <hardware/sensors.h>",
        "",
        "#define SENSORS_SENSOR_LIST_COUNT %d" % len(sensors),
        "static const struct sensor_t sensors_sensor_list[SENSORS_SENSOR_LIST_COUNT] = {",
    ]
    for sensor in sensors:
        lines += [
            "    {",
            "        .name = %s," % c_string(sensor["name"]),
            "        .vendor = %s," % c_string(sensor["vendor"]),
            "        .version = %d," % sensor["version"],
            "        .handle = %d," % sensor["handle"],
            "        .type = %d," % sensor["type"],
            "        .maxRange = %s," % c_float(sensor["maxRange"]),
            "        .resolution = %s," % c_float(sensor["resolution"]),
            "        .power = %s," % c_float(sensor["power"]),
            "        .minDelay = %d," % sensor["minDelay"],
            "        .fifoReservedEventCount = %uu," % sensor["fifoReservedEventCount"],
            "        .fifoMaxEventCount = %uu," % sensor["fifoMaxEventCount"],
            "        .stringType = %s," % c_string(sensor["stringType"]),
            "        .requiredPermission = %s," % c_string(sensor["requiredPermission"]),
            "        .maxDelay = %d," % sensor["maxDelay"],
            "        .flags = %uu," % sensor["flags"],
            "        .reserved = { %uu, %uu }," % sensor["reserved"],
            "    },",
        ]
    lines += [
        "};",
        "",
        "#endif /* SENSORS_LIST_GENERATED_H */",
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

    module = args.module
    if not module:
        if not args.sysroot:
            sys.stderr.write("sensors-extract: set MTKOSS_SYSROOT or pass --sysroot\n")
            return 2
        if not args.platform:
            sys.stderr.write("sensors-extract: set MTKOSS_PLATFORM or pass --platform\n")
            return 2
        module = os.path.join(args.sysroot, "system/lib/hw", "sensors.%s.so" % args.platform)

    try:
        image = Image(module)
        try:
            sensors = extract_sensors(image)
        finally:
            image.close()
        os.makedirs(args.out_dir, exist_ok=True)
        write_if_changed(os.path.join(args.out_dir, "sensors_list.h"), emit_header(sensors))
    except (OSError, ValueError) as exc:
        sys.stderr.write("sensors-extract: %s\n" % exc)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
