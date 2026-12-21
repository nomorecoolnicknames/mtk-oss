#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build the sensors replacement, the emulator, the probes, event streams and
# fixtures for the differential test.
#   tests/build.sh <outdir>
set -e
: "${ARMCC:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
COMP=$REPO/components/sensors
PLAT=${MTKOSS_PLATFORM_DIR:-$REPO/platform/mt6735-k3.18}
DEV=$REPO/devices/${MTKOSS_DEVICE:-ctyon-ct07}/sensors
OUT=${1:?usage: build.sh <outdir>}
mkdir -p "$OUT/gen"

CONF_DIR=$OUT/config
NO_CONF_DIR=$OUT/no-config
rm -rf "$CONF_DIR" "$NO_CONF_DIR"
mkdir -p "$CONF_DIR" "$NO_CONF_DIR"
for f in "$DEV"/*.conf; do
    [ -e "$f" ] && cp "$f" "$CONF_DIR/"
done

python3 "$REPO/tools/sensors-extract.py" --sysroot "$MTKOSS_SYSROOT" \
    --platform "$MTKOSS_PLATFORM" --out-dir "$OUT/gen"

INC=(-I"$OUT/gen" -I"$PLAT")
build_module() { # output config_dir
    local out=$1 cfg=$2
    "$ARMCC" --so "${INC[@]}" -I"$REPO/common/config" \
        -DMTKOSS_CONFIG_DIR="\"$cfg\"" \
        "$COMP/sensors.c" "$REPO/common/config/mtkoss_config.c" -o "$out" -llog
}
build_module "$OUT/sensors.$MTKOSS_PLATFORM.so" "$CONF_DIR"
build_module "$OUT/sensors.$MTKOSS_PLATFORM.noconfig.so" "$NO_CONF_DIR"

"$ARMCC" --so "$HERE/emu.c" -o "$OUT/emulator.so"
"$ARMCC" "$HERE/harness.c" -o "$OUT/harness" -ldl
"$ARMCC" "$HERE/batchprobe.c" -o "$OUT/batchprobe" -ldl

CONF_ARGS=()
[ -f "$DEV/sensors.conf" ] && CONF_ARGS=(--config "$DEV/sensors.conf")

python3 "$HERE/mkevents.py" --platform "$PLAT/sensors_kernel.h" "${CONF_ARGS[@]}" --all "$OUT"

for sc in still lying oneaxis moving burst gate; do
    python3 "$HERE/mkfixtures.py" --platform "$PLAT/sensors_kernel.h" "${CONF_ARGS[@]}" \
        --template "$DEV/fixtures/accelerometer.tmpl" \
        --events "$OUT/events.$sc.bin" --out "$OUT/fixture.$sc.txt" \
        --header-out "$OUT/gen/sensors_test_config.h"
done
python3 "$HERE/mkfixtures.py" --platform "$PLAT/sensors_kernel.h" "${CONF_ARGS[@]}" \
    --template "$DEV/fixtures/phonetree.tmpl" \
    --events "$OUT/events.still.bin" --out "$OUT/fixture.phonetree.txt"
python3 "$HERE/mkfixtures.py" --platform "$PLAT/sensors_kernel.h" "${CONF_ARGS[@]}" \
    --template "$HERE/fixtures/answers.tmpl" \
    --events "$OUT/events.gate.bin" --out "$OUT/fixture.answers.txt"

"$ARMCC" "${INC[@]}" "$HERE/answers.c" -o "$OUT/answers"
