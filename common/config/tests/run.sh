#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Unit test of the configuration reader, built for the phone and run under emulation.
set -e
OUT=${1:?usage: run.sh <outdir>}
HERE=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$OUT"
"$ARMCC" -o "$OUT/test_config" -Wall -Werror -I"$HERE/.." "$HERE/test_config.c" "$HERE/../mtkoss_config.c"
"$RUN32" "$OUT/test_config" "$HERE/sample.conf"
