#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Resolve the mtk-oss platform header directory for the test scripts.

Order: $MTKOSS_PLATFORM_DIR, then platform/platforms.mk (the family of
$MTKOSS_PLATFORM and its MTKOSS_KERNEL_DEFAULT_<platform> line, else 3.18),
then platform/mt6735-k3.18. This mirrors tools/emu/env.sh and Android.mk.
"""

import os
import re


def platform_dir(repo):
    env = os.environ.get("MTKOSS_PLATFORM_DIR")
    if env:
        return env
    platform = os.environ.get("MTKOSS_PLATFORM", "")
    family = None
    kver = "3.18"
    mk = os.path.join(repo, "platform", "platforms.mk")
    if platform and os.path.isfile(mk):
        for line in open(mk):
            m = re.match(r"MTKOSS_FAMILY_([A-Za-z0-9_]+)\s*:=\s*(.*)", line)
            if m and platform in m.group(2).split():
                family = m.group(1)
            m = re.match(r"MTKOSS_KERNEL_DEFAULT_([A-Za-z0-9_]+)\s*:=\s*(\S+)", line)
            if m and m.group(1) == platform:
                kver = m.group(2)
    if family:
        return os.path.join(repo, "platform", "%s-k%s" % (family, kver))
    return os.path.join(repo, "platform", "mt6735-k3.18")
