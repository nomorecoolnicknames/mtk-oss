#!/bin/bash
# Build the replacement, the sysfs emulation and the test driver.
#   tests/build.sh <outdir>
set -e
: "${ARMCC:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:?usage: build.sh <outdir>}
mkdir -p "$OUT"
"$ARMCC" --so "$HERE/../lights.c" -o "$OUT/lights.so" -llog
"$ARMCC" --so "$HERE/sysfs_sim.c" -o "$OUT/sysfs_sim.so"
"$ARMCC" "$HERE/harness.c" -o "$OUT/harness" -ldl
