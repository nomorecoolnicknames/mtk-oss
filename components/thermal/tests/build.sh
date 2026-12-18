#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build the reference "no daemon", the virtual device tree emulator, the
# answer probe, the table check, the configuration probes and the rendered
# fixtures.
#   tests/build.sh <outdir>
set -e
: "${ARMCC:?source tools/emu/env.sh first}"
: "${RUN32:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
COMP=$REPO/components/thermal
DEV=$REPO/devices/${MTKOSS_DEVICE:-ctyon-ct07}/thermal
OUT=${1:?usage: build.sh <outdir>}
mkdir -p "$OUT/gen"

if [ -n "${MTKOSS_PLATFORM_DIR:-}" ]; then
    PLAT=$MTKOSS_PLATFORM_DIR
else
    FAMILY=$(awk -v p="$MTKOSS_PLATFORM" '
        /^MTKOSS_FAMILY_[A-Za-z0-9_]+[ \t]*:=/ {
            name = $1
            sub(/^MTKOSS_FAMILY_/, "", name)
            for (i = 3; i <= NF; i++) if ($i == p) print name
        }' "$REPO/platform/platforms.mk")
    [ -n "$FAMILY" ] || { echo "build.sh: no platform family for $MTKOSS_PLATFORM" >&2; exit 2; }
    PLAT=$REPO/platform/$FAMILY-k${MTKOSS_KERNEL_VERSION:-3.18}
fi

# Compile the configuration path to a test directory and install the device's
# config files there; a second directory stays empty for the no-config test.
CFG=$OUT/config
CFG_EMPTY=$OUT/config-empty
rm -rf "$CFG" "$CFG_EMPTY"
mkdir -p "$CFG" "$CFG_EMPTY"
for f in "$DEV"/*.conf; do
    if [ -f "$f" ]; then cp "$f" "$CFG/"; fi
done

CFGDEF=(-DMTKOSS_CONFIG_DIR="\"$CFG\"")
CFGEMPTYDEF=(-DMTKOSS_CONFIG_DIR="\"$CFG_EMPTY\"")

EXTRACT=(--out-dir "$OUT/gen")
if [ -n "${MTKOSS_thermal_CCCI_PORTS:-}" ]; then
    EXTRACT+=(--module "$MTKOSS_thermal_CCCI_PORTS")
else
    EXTRACT+=(--sysroot "$MTKOSS_SYSROOT")
fi
python3 "$REPO/tools/thermal-extract.py" "${EXTRACT[@]}"

INC=(-I"$PLAT" -I"$COMP" -I"$REPO/common/config")
"$ARMCC" "$COMP/nop.c" -o "$OUT/nop"
"$ARMCC" --so "$HERE/emulator.c" -o "$OUT/emulator.so"
"$ARMCC" "${INC[@]}" "${CFGDEF[@]}" "$COMP/thermal_config.c" \
    "$REPO/common/config/mtkoss_config.c" "$HERE/answers.c" -o "$OUT/answers"
"$ARMCC" "${INC[@]}" "${CFGEMPTYDEF[@]}" "$COMP/thermal_config.c" \
    "$REPO/common/config/mtkoss_config.c" "$HERE/answers.c" -o "$OUT/answers_nocfg"
"$ARMCC" "${INC[@]}" "${CFGDEF[@]}" "$COMP/thermal_config.c" \
    "$REPO/common/config/mtkoss_config.c" "$HERE/config_dump.c" -o "$OUT/config_dump"
"$ARMCC" "${INC[@]}" "${CFGEMPTYDEF[@]}" "$COMP/thermal_config.c" \
    "$REPO/common/config/mtkoss_config.c" "$HERE/config_dump.c" -o "$OUT/config_dump_nocfg"
"$ARMCC" -I"$OUT/gen" "$HERE/table.c" -o "$OUT/table"

"$RUN32" "$OUT/config_dump" >"$OUT/gen/config.device.h"
"$RUN32" "$OUT/config_dump_nocfg" >"$OUT/gen/config.nocfg.h"

python3 "$HERE/mkfixture.py" --platform "$PLAT/thermal_kernel.h" \
    --config "$OUT/gen/config.device.h" \
    --template "$DEV/fixtures/board.tmpl" --out "$OUT/fixture.board.txt"
python3 "$HERE/mkfixture.py" --platform "$PLAT/thermal_kernel.h" \
    --config "$OUT/gen/config.device.h" \
    --template "$HERE/fixtures/all_pid.tmpl" --out "$OUT/fixture.all_pid.txt"
python3 "$HERE/mkfixture.py" --platform "$PLAT/thermal_kernel.h" \
    --config "$OUT/gen/config.device.h" \
    --template "$HERE/fixtures/answers.tmpl" --out "$OUT/fixture.answers.txt"
python3 "$HERE/mkfixture.py" --platform "$PLAT/thermal_kernel.h" \
    --config "$OUT/gen/config.nocfg.h" \
    --template "$DEV/fixtures/board.tmpl" --out "$OUT/fixture.noconfig.txt"
python3 "$HERE/mkfixture.py" --platform "$PLAT/thermal_kernel.h" \
    --config "$OUT/gen/config.nocfg.h" \
    --template "$HERE/fixtures/answers.tmpl" --out "$OUT/fixture.answers.noconfig.txt"
