#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Check the platform defaults, the device hwc.conf and the no-config run.

    config.py <repo> <device_hwc_dir> <logdir>

Every key is checked against components/hwc/CONFIG.md. A value the reference
phone overrides is expected in its hwc.conf and documented. The basic scenario
run without any configuration file must produce the same replacement logs as
the basic run with the reference phone's hwc.conf: the platform defaults are
the reference phone's behaviour, and any difference is the documented one
recorded above.
"""

import os
import re
import sys

from platformdir import platform_dir

DEFAULT_KEYS = {
    "PANEL_WIDTH": "panel_width",
    "PANEL_HEIGHT": "panel_height",
    "PANEL_FPS": "panel_fps",
    "PANEL_MM_WIDTH": "panel_mm_width",
    "PANEL_MM_HEIGHT": "panel_mm_height",
    "PANEL_IF_TYPE": "panel_if_type",
    "PANEL_IF_MODE": "panel_if_mode",
    "CHIP_HW_CODE": "chip_hw_code",
    "ACQUIRE_TIMEOUT_MS": "acquire_timeout_ms",
    "VSYNC_FPS": "vsync_fallback_fps",
    "GRALLOC_FD_OFFSET": "gralloc_fd_offset",
    "GRALLOC_ION_HANDLE_OFFSET": "gralloc_ion_handle_offset",
    "GRALLOC_MAGIC_OFFSET": "gralloc_magic_offset",
    "GRALLOC_FORMAT_OFFSET": "gralloc_format_offset",
    "GRALLOC_BYTE_STRIDE_OFFSET": "gralloc_byte_stride_offset",
    "GRALLOC_HEAP_FLAGS_OFFSET": "gralloc_heap_flags_offset",
    "GRALLOC_USAGE_OFFSET": "gralloc_usage_offset",
    "GRALLOC_SIZE_OFFSET": "gralloc_size_offset",
    "GRALLOC_WIDTH_OFFSET": "gralloc_width_offset",
    "GRALLOC_HEIGHT_OFFSET": "gralloc_height_offset",
    "GRALLOC_STRIDE_OFFSET": "gralloc_stride_offset",
    "GRALLOC_VSTRIDE_OFFSET": "gralloc_vstride_offset",
    "GRALLOC_SECURE_HANDLE_OFFSET": "gralloc_secure_handle_offset",
    "GRALLOC_MAGIC_VALUE": "gralloc_magic_value",
    "GRALLOC_HANDLE_VERSION": "gralloc_handle_version",
    "GRALLOC_HANDLE_NUM_INTS": "gralloc_handle_num_ints",
}


def defaults_from_header(path):
    out = {}
    for line in open(path, "r", errors="replace"):
        m = re.match(r"#define HWC_DEFAULT_(\w+)\s+(.+?)\s*$", line)
        if not m or m.group(1) not in DEFAULT_KEYS:
            continue
        raw = m.group(2).split("/*")[0].strip()
        key = DEFAULT_KEYS[m.group(1)]
        if raw.startswith('"') and raw.endswith('"'):
            out[key] = raw[1:-1]
        else:
            try:
                out[key] = str(int(raw, 0))
            except ValueError:
                out[key] = raw
    return out


def parse_conf(path):
    out = {}
    if not os.path.exists(path):
        return out
    for line in open(path, "r", errors="replace"):
        s = line.strip()
        if not s or s.startswith("#") or "=" not in s:
            continue
        k, v = s.split("=", 1)
        out[k.strip()] = v.strip()
    return out


def documented_keys(path):
    keys = set()
    for line in open(path, "r", errors="replace"):
        if line.startswith("|"):
            m = re.search(r"`([a-z0-9_]+)`", line)
            if m:
                keys.add(m.group(1))
    return keys


def strip_harness(lines):
    return [l for l in lines if not l.startswith("# harness:")]


def main():
    if len(sys.argv) != 4:
        print("usage: config.py <repo> <device_hwc_dir> <logdir>", file=sys.stderr)
        return 2
    repo, dev, logdir = sys.argv[1:]
    defaults = defaults_from_header(os.path.join(platform_dir(repo), "hwc_defaults.h"))
    conf = parse_conf(os.path.join(dev, "hwc.conf"))
    docs = documented_keys(os.path.join(repo, "components/hwc/CONFIG.md"))
    failed = 0

    def check(ok, text):
        nonlocal failed
        if not ok:
            failed += 1
        print("  [%s] %s" % ("ok" if ok else "NO", text))

    check(len(defaults) == len(DEFAULT_KEYS),
          "read %d platform default key(s) from hwc_defaults.h" % len(defaults))
    missing = sorted(set(conf) - docs)
    check(not missing, "every key in the device hwc.conf is documented in CONFIG.md"
          + ("" if not missing else " - missing %s" % missing))
    undocumented = sorted(set(defaults) - docs)
    check(not undocumented, "every platform default key is documented in CONFIG.md"
          + ("" if not undocumented else " - missing %s" % undocumented))
    diff = {k: (defaults.get(k), conf.get(k, defaults.get(k))) for k in defaults
            if conf.get(k, defaults.get(k)) != defaults.get(k)}
    for k in sorted(diff):
        check(k in conf and k in docs,
              "reference phone differs from the platform default for %s (%s -> %s) "
              "and the difference is in hwc.conf and CONFIG.md"
              % (k, defaults[k], conf[k]))
    print("  reference phone documented difference(s): %s"
          % (", ".join("%s=%s (default %s)" % (k, v[1], v[0]) for k, v in sorted(diff.items()))
             or "none"))

    basic = open(os.path.join(logdir, "basic.repl.log"), "r", errors="replace").read().splitlines()
    noconf = open(os.path.join(logdir, "noconfig.repl.log"), "r",
                  errors="replace").read().splitlines()
    check(strip_harness(basic) == strip_harness(noconf),
          "without any hwc.conf the composer has the reference phone's behaviour")
    basic_tap = open(os.path.join(logdir, "basic.repl.tap.log"), "r",
                     errors="replace").read().splitlines()
    noconf_tap = open(os.path.join(logdir, "noconfig.repl.tap.log"), "r",
                      errors="replace").read().splitlines()
    check(basic_tap == noconf_tap,
          "without any hwc.conf the test world's panel and gralloc defaults are unchanged")
    print("%s: %d check(s) failed" % ("FAILED" if failed else "PASSED", failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
