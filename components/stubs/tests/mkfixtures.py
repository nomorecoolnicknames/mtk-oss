#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Render a stub-test fixture template with the platform ABI values.

Placeholders such as @STUBS_AED_DEV_EE@ are resolved from
platform/mt6735-k3.18/stubs_kernel.h, so the device templates hold no kernel
paths or values of their own.
"""

import argparse
import os
import re
import sys

PLACEHOLDER = re.compile(r"@([A-Z0-9_]+)@")
IDENT = re.compile(r"[A-Za-z_][A-Za-z0-9_]*")


def decode_c_string(token):
    out = []
    i = 1
    while i < len(token):
        ch = token[i]
        if ch == "\\" and i + 1 < len(token):
            out.append(token[i + 1])
            i += 2
            continue
        if ch == '"':
            break
        out.append(ch)
        i += 1
    return "".join(out)


def parse_header(path):
    raw = {}
    with open(path, "r") as fp:
        text = fp.read()
    text = text.replace("\\\n", " ")
    for line in text.splitlines():
        line = re.sub(r"/\*.*?\*/", "", line)
        line = line.split("//", 1)[0]
        match = re.match(r"\s*#define\s+([A-Za-z_][A-Za-z0-9_]*)\s+(.+?)\s*$", line)
        if not match:
            continue
        raw[match.group(1)] = match.group(2)

    resolved = {}

    def resolve(name, stack):
        if name in resolved:
            return resolved[name]
        if name not in raw:
            raise ValueError("unknown macro %s in %s" % (name, path))
        if name in stack:
            raise ValueError("recursive macro %s in %s" % (name, path))
        value = raw[name]
        tokens = re.findall(r'"(?:\\.|[^"\\])*"|[A-Za-z_][A-Za-z0-9_]*|\S+', value)
        if tokens and all(t.startswith('"') or IDENT.fullmatch(t) for t in tokens):
            parts = []
            for token in tokens:
                if token.startswith('"'):
                    parts.append(decode_c_string(token))
                else:
                    parts.append(resolve(token, stack | {name}))
            out = "".join(parts)
        else:
            out = re.sub(r"[uUlL]+$", "", value)
        resolved[name] = out
        return out

    for name in raw:
        resolve(name, frozenset())
    return resolved


def render(template_path, values, out_path):
    with open(template_path, "r") as fp:
        text = fp.read()

    def replace(match):
        name = match.group(1)
        if name not in values:
            raise ValueError("unknown placeholder @%s@" % name)
        return values[name]

    rendered = PLACEHOLDER.sub(replace, text)
    directory = os.path.dirname(os.path.abspath(out_path))
    os.makedirs(directory, exist_ok=True)
    with open(out_path, "w") as fp:
        fp.write(rendered)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--platform", required=True)
    parser.add_argument("--template", required=True)
    parser.add_argument("--out", required=True)
    args = parser.parse_args()

    try:
        values = parse_header(args.platform)
        render(args.template, values, args.out)
    except (OSError, ValueError, KeyError) as exc:
        sys.stderr.write("mkfixtures: %s\n" % exc)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
