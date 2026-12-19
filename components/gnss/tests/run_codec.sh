#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# GNSS codec tests.  The codec, the deframer and the obfuscator are compared
# byte for byte against the stock libmnl.so functions under run32; the
# ephemeris decoder and the PVT core are checked against synthetic vectors the
# tests generate themselves.  Nothing here emulates a phone: see AUDIT.md.
#   tests/run_codec.sh <outdir>
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
OUT=${1:?usage: run.sh <outdir>}
: "${ARMCC:=$REPO/tools/emu/armcc}" "${RUN32:=$REPO/tools/emu/run32}"
mkdir -p "$OUT/build"
"$ARMCC" \
    "$REPO/components/gnss/src/chip_stream.c" \
    "$REPO/components/gnss/src/ephemeris.c" \
    "$REPO/components/gnss/src/pvt.c" \
    "$REPO/components/gnss/src/gnss_fix.c" \
    "$HERE/sky.c" \
    "$HERE/test_gnss.c" \
    -I"$REPO/components/gnss/src" -I"$HERE" \
    -o "$OUT/build/test_gnss" \
    -ldl -lm
"$RUN32" "$OUT/build/test_gnss"
