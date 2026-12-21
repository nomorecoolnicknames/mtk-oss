#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Render a device fixture template with platform ABI and device values.

The fixture templates contain placeholders such as @SENSORS_ACTIVE_ATTR@; the
values come from the platform header and the selected device's sensors.conf
(key = value; a missing file or key keeps the platform default). @EVENTS@ is
replaced with the event stream file. --header-out also emits the resolved
device numbers for the compiled test probes.
"""

import argparse
import os
import re
import sys

PLACEHOLDER = re.compile(r"@([A-Z0-9_]+)@")


def strip_comments(text):
    """Remove C comments, including ones that span several lines."""
    out = []
    i = 0
    in_comment = False
    while i < len(text):
        if in_comment:
            if text.startswith("*/", i):
                in_comment = False
                i += 2
            else:
                if text[i] == "\n":
                    out.append("\n")
                i += 1
        elif text.startswith("/*", i):
            in_comment = True
            i += 2
        elif text.startswith("//", i):
            end = text.find("\n", i)
            i = len(text) if end < 0 else end
        else:
            out.append(text[i])
            i += 1
    return "".join(out)


def parse_header(path):
    with open(path, "r") as fp:
        text = fp.read()
    text = text.replace("\\\n", " ")
    values = {}
    for line in strip_comments(text).splitlines():
        match = re.match(r"\s*#define\s+([A-Za-z_][A-Za-z0-9_]*)\s+(.+?)\s*$", line)
        if not match:
            continue
        name, value = match.group(1), match.group(2)
        if value.startswith('"'):
            out = []
            i = 1
            while i < len(value):
                ch = value[i]
                if ch == "\\" and i + 1 < len(value):
                    out.append(value[i + 1])
                    i += 2
                    continue
                if ch == '"':
                    break
                out.append(ch)
                i += 1
            values[name] = "".join(out)
        elif re.match(r"^-?(?:0[xX][0-9a-fA-F]+|[0-9]+)[uUlL]*$", value):
            values[name] = re.sub(r"[uUlL]+$", "", value)
    return values


CONFIG_MACROS = {
    "accel_event_num": "SENSORS_DEFAULT_ACCEL_EVENT_NUM",
    "hwmsen_devnum": "SENSORS_DEFAULT_HWMSEN_DEVNUM",
    "hwmsen_event_num": "SENSORS_DEFAULT_HWMSEN_EVENT_NUM",
    "accel_divisor": "SENSORS_ACC_DIVISOR",
    "accel_status": "SENSORS_ACC_STATUS_MEDIUM",
}


def parse_config(path):
    values = {}
    if not path:
        return values
    with open(path, "r") as fp:
        for line in fp:
            line = line.strip()
            if not line or line.startswith("#") or "=" not in line:
                continue
            key, value = line.split("=", 1)
            values[key.strip()] = value.strip()
    return values


def apply_config(values, path):
    for key, value in parse_config(path).items():
        macro = CONFIG_MACROS.get(key)
        if macro is None:
            continue
        try:
            values[macro] = str(int(value, 0))
        except ValueError:
            raise ValueError("%s: %s is not an integer" % (path, key))


def write_header(path, values):
    lines = [
        "// SPDX-License-Identifier: Apache-2.0",
        "/* Generated from the platform header and device sensors.conf; do not edit. */",
        "#ifndef SENSORS_TEST_CONFIG_H",
        "#define SENSORS_TEST_CONFIG_H",
        "",
        "#define SENSORS_TEST_ACCEL_EVENT_NUM %s" % values["SENSORS_DEFAULT_ACCEL_EVENT_NUM"],
        "#define SENSORS_TEST_HWMSEN_DEVNUM %s" % values["SENSORS_DEFAULT_HWMSEN_DEVNUM"],
        "#define SENSORS_TEST_HWMSEN_EVENT_NUM %s" % values["SENSORS_DEFAULT_HWMSEN_EVENT_NUM"],
        "#define SENSORS_TEST_ACC_DIVISOR %s" % values["SENSORS_ACC_DIVISOR"],
        "#define SENSORS_TEST_ACC_STATUS %s" % values["SENSORS_ACC_STATUS_MEDIUM"],
        "",
        "#endif /* SENSORS_TEST_CONFIG_H */",
        "",
    ]
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, "w") as fp:
        fp.write("\n".join(lines))


def render(template_path, values, out_path):
    with open(template_path, "r") as fp:
        text = fp.read()

    def replace(match):
        name = match.group(1)
        if name not in values:
            raise ValueError("unknown placeholder @%s@" % name)
        return values[name]

    rendered = PLACEHOLDER.sub(replace, text)
    with open(out_path, "w") as fp:
        fp.write(rendered)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--platform", required=True)
    parser.add_argument("--config")
    parser.add_argument("--template")
    parser.add_argument("--events")
    parser.add_argument("--out")
    parser.add_argument("--header-out")
    args = parser.parse_args()

    try:
        values = parse_header(args.platform)
        apply_config(values, args.config)
        if args.header_out:
            write_header(args.header_out, values)
        if args.template:
            if not args.events or not args.out:
                raise ValueError("--events and --out are required with --template")
            values["EVENTS"] = args.events
            os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
            render(args.template, values, args.out)
    except (OSError, ValueError, KeyError) as exc:
        sys.stderr.write("mkfixtures: %s\n" % exc)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
