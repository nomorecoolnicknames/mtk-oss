#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
set -u
ulimit -c 0 2>/dev/null || true
export PYTHONDONTWRITEBYTECODE=1
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:?usage: run.sh <outdir>}
mkdir -p "$OUT"
shift
CCCI_FSD_OUT="$OUT" python3 "$HERE/run.py" "$@"
