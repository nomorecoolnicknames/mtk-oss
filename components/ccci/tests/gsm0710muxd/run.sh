#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Differential test: stock gsm0710muxd against the replacement.
set -u
ulimit -c 0 2>/dev/null || true
export PYTHONDONTWRITEBYTECODE=1
: "${RUN32:?source tools/emu/env.sh first}"
: "${ARMCC:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:?usage: run.sh <outdir>}
mkdir -p "$OUT"
shift
CCCI_MUXD_OUT="$OUT" python3 "$HERE/harness.py" "$@" 2>&1 | tee "$OUT/gsm0710muxd.log"
status=$?
grep -q "^RESULT: PASS" "$OUT/gsm0710muxd.log" || exit 1
exit $status
