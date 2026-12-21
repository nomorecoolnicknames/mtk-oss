#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
#
# Differential test for components/drvb (open replacement of the closed
# lib/libmtk_drvb.so).
#
# Builds the probe, the emulated-kernel shim and the open library, then
# runs both the stock blob and the open replacement on the same synthetic
# inputs under run32 and compares everything observable: return values,
# buffer contents, ioctl-free file traffic, property reads and log lines.
# Exits non-zero on any difference (see compare.py for the two documented
# normalizations).
#
# Environment (see ../../tools/emu/env.sh):
#   MTKOSS_SYSROOT  phone system tree used as qemu -L prefix
#   RUN32           run32 wrapper          (default: $MTKOSS_SYSROOT/../bin/run32)
#   ARMCC           32-bit compiler wrapper
#
# Usage: tests/run.sh <output-dir>

set -u

here=$(cd "$(dirname "$0")" && pwd)
comp=$(cd "$here/.." && pwd)
OUT=${1:?"usage: run.sh <output-dir>"}
mkdir -p "$OUT"

: "${MTKOSS_SYSROOT:?set MTKOSS_SYSROOT to the phone system tree}"
RUN32=${RUN32:-$(dirname "$MTKOSS_SYSROOT")/bin/run32}
ARMCC=${ARMCC:-$(dirname "$MTKOSS_SYSROOT")/bin/armcc}
STOCK="$MTKOSS_SYSROOT/system/lib/libmtk_drvb.so"

if [ ! -f "$STOCK" ]; then
    echo "stock blob not found: $STOCK" >&2
    exit 2
fi

echo "== building probe, seq, shim and open library =="
"$ARMCC" -O1 -Wall "$here/probe.c" -o "$OUT/probe" || exit 2
"$ARMCC" -O1 -Wall "$here/seq.c" -o "$OUT/seq" || exit 2
"$ARMCC" --so -O1 -Wall "$here/drvb_shim.c" -o "$OUT/drvb_shim.so" || exit 2
"$ARMCC" --so -O1 -Wall "$comp/src/libmtk_drvb.c" \
    -o "$OUT/libmtk_drvb_open.so" -llog -lcutils || exit 2

echo "== running differential comparison =="
python3 "$here/compare.py" "$OUT" "$RUN32" "$OUT/drvb_shim.so" "$OUT/probe" \
    "$OUT/seq" /system/lib/libmtk_drvb.so "$OUT/libmtk_drvb_open.so"
