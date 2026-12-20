#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Every test of the GNSS component: the codec, ephemeris and PVT vectors
# against the stock libmnl.so, the daemon against an emulated /dev/stpgps, and
# the daemon's frames against the stock daemon's on the same emulated chip.
#   tests/run.sh <outdir>
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:?usage: run.sh <outdir>}
mkdir -p "$OUT"
"$HERE/run_codec.sh" "$OUT/codec"
"$HERE/mnld.sh" "$OUT/mnld"
"$HERE/mnld_diff.sh" "$OUT/diff"
