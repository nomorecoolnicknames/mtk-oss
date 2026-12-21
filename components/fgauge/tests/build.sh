#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build the fgauge replacement, the emulated kernel, the harness, the answer
# probe and the fixtures.
#   tests/build.sh <outdir>
set -e
: "${ARMCC:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
COMP=$REPO/components/fgauge
PLAT=${MTKOSS_PLATFORM_DIR:-$REPO/platform/mt6735-k3.18}
DEV=$REPO/devices/${MTKOSS_DEVICE:-ctyon-ct07}/fgauge
OUT=${1:?usage: build.sh <outdir>}
mkdir -p "$OUT/gen" "$OUT/config" "$OUT/noconfig"
rm -f "$OUT/config"/*.conf
for f in "$DEV"/*.conf; do
    [ -f "$f" ] && cp "$f" "$OUT/config/"
done

STOCK_LIB=${MTKOSS_fgauge_STOCK_LIB:-$MTKOSS_SYSROOT/system/lib/libfgauge.so}
python3 "$REPO/tools/fgauge-extract.py" --stock-lib "$STOCK_LIB" \
    --header "$OUT/gen/fgauge_stock_symbols.h"

INC=(-I"$PLAT" -I"$REPO/common/config" -I"$OUT/gen")
"$ARMCC" "${INC[@]}" "-DMTKOSS_CONFIG_DIR=\"$OUT/config\"" \
    "$COMP/fuelgauged.c" "$REPO/common/config/mtkoss_config.c" \
    -o "$OUT/fuelgauged" -llog
"$ARMCC" "${INC[@]}" "-DMTKOSS_CONFIG_DIR=\"$OUT/noconfig\"" \
    "$COMP/fuelgauged.c" "$REPO/common/config/mtkoss_config.c" \
    -o "$OUT/fuelgauged.noconfig" -llog
"$ARMCC" --so "${INC[@]}" "$HERE/kernel_sim.c" -o "$OUT/kernel_sim.so"
"$ARMCC" "${INC[@]}" "$HERE/harness.c" -o "$OUT/harness" -ldl
"$ARMCC" "${INC[@]}" "$HERE/answers.c" -o "$OUT/answers"

CONF_ARGS=()
[ -f "$DEV/fgauge.conf" ] && CONF_ARGS=(--config "$DEV/fgauge.conf")
python3 "$HERE/mkfixtures.py" \
    --platform "$PLAT/fgauge_kernel.h" \
    "${CONF_ARGS[@]}" \
    --template "$DEV/fixtures/phone.tmpl" \
    --out "$OUT/fixture.phone.txt"
python3 "$HERE/mkfixtures.py" \
    --platform "$PLAT/fgauge_kernel.h" \
    --template "$DEV/fixtures/phone.tmpl" \
    --out "$OUT/fixture.noconfig.txt"
