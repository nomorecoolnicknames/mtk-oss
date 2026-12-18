#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Render a device fixture template with platform ABI and configured values.

Placeholders such as @THERMAL_PROC_CLWMT_PID@ are replaced from
platform/mt6735-k3.18/thermal_kernel.h and from the header emitted by
tests/config_dump.c for the active run-time configuration (thermal.conf or the
platform defaults). Lines beginning with # are kept as comments; the emulator
ignores them.
"""

import argparse
import os
import re
import sys

PLACEHOLDER = re.compile(r"@([A-Z0-9_]+)@")


def parse_header(path):
    with open(path, "r") as fp:
        text = fp.read()
    text = text.replace("\\\n", " ")
    values = {}
    for line in text.splitlines():
        line = re.sub(r"/\*.*?\*/", "", line)
        line = line.split("//", 1)[0]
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
    parser.add_argument("--config", required=True,
                        help="C header emitted by tests/config_dump.c")
    parser.add_argument("--template", required=True)
    parser.add_argument("--out", required=True)
    args = parser.parse_args()

    try:
        values = parse_header(args.platform)
        values.update(parse_header(args.config))
        os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
        render(args.template, values, args.out)
    except (OSError, ValueError) as exc:
        sys.stderr.write("mkfixture: %s\n" % exc)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
