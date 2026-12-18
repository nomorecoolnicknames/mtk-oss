#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Extract the DISP ioctl command words present in a stock hwcomposer blob.

Usage:
    tools/hwc-extract-ioctls.py [--stock <stock hwcomposer.so>] [--out <file>] [<file>]

The stock file is, in order: the argument, $MTKOSS_hwc_STOCK (set in the
device's BoardConfig.mk, see components/hwc/CONFIG.md), or
$MTKOSS_SYSROOT/system/lib/hw/hwcomposer.$MTKOSS_PLATFORM.so.  Each command
word is built from the kernel ABI in platform/mt6735-k3.18/hwc_disp.h and only
reported if those four little-endian bytes occur in the binary, so no vendor
bytes or extracted table are stored in the repository.  The output is never
committed; the build generates it under the module intermediates directory.
"""

import argparse
import os
import struct
import sys

# nr -> argument size, from drivers/misc/mediatek/video/include/disp_session.h:
# 367-390 and the structure sizes in hwc_disp.h.
IOCTL_SIZES = {
    201: 36,   # CREATE_SESSION
    202: 36,   # DESTROY_SESSION
    203: 36,   # TRIGGER_SESSION
    204: 36,   # PREPARE_INPUT_BUFFER
    205: 36,   # PREPARE_OUTPUT_BUFFER
    206: 1068, # SET_INPUT_BUFFER
    207: 56,   # SET_OUTPUT_BUFFER
    208: 72,   # GET_SESSION_INFO
    209: 36,   # SET_SESSION_MODE
    210: 36,   # GET_SESSION_MODE
    211: 36,   # SET_SESSION_TYPE
    212: 36,   # GET_SESSION_TYPE
    213: 24,   # WAIT_FOR_VSYNC
    214: 8,    # SET_MAX_LAYER_NUM
    215: 4,    # SET_VSYNC_FPS
    216: 12,   # GET_PRESENT_FENCE
    217: 4,    # GET_IS_DRIVER_SUSPEND
    218: 24,   # GET_DISPLAY_CAPS
    219: 16,   # INSERT_SESSION_BUFFERS
    220: 56,   # FRAME_CONFIG
}

IOC_WRITE = 1


def iow_word(nr, size):
    return (IOC_WRITE << 30) | (size << 16) | (ord('O') << 8) | nr


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("blob", nargs="?")
    parser.add_argument("--stock")
    parser.add_argument("--out")
    args = parser.parse_args()
    blob_path = args.stock or args.blob or os.environ.get("MTKOSS_hwc_STOCK")
    if not blob_path:
        root = os.environ.get("MTKOSS_SYSROOT")
        platform = os.environ.get("MTKOSS_PLATFORM")
        if not root or not platform:
            sys.stderr.write("set MTKOSS_hwc_STOCK, or MTKOSS_SYSROOT and MTKOSS_PLATFORM, "
                             "or pass a file\n")
            return 2
        blob_path = os.path.join(root, "system/lib/hw",
                                 "hwcomposer.%s.so" % platform)
    try:
        with open(blob_path, "rb") as fp:
            data = fp.read()
    except OSError as exc:
        sys.stderr.write("hwc-extract-ioctls: cannot read %s: %s\n" % (blob_path, exc))
        return 2
    lines = []
    for nr in sorted(IOCTL_SIZES):
        size = IOCTL_SIZES[nr]
        word = iow_word(nr, size)
        if struct.pack("<I", word) in data:
            lines.append("0x%08x nr=%d size=%d" % (word, nr, size))
    text = "".join(line + "\n" for line in lines)
    if args.out:
        with open(args.out, "w") as fp:
            fp.write(text)
    else:
        sys.stdout.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
