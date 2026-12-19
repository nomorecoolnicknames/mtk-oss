#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build the camera replacement, the emulated kernel, and the test drivers.
#   tests/build.sh <outdir>
set -e
: "${ARMCC:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_TREE:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
COMP=$(cd "$HERE/.." && pwd)
REPO=$(cd "$COMP/../.." && pwd)
DEV=$REPO/devices/${MTKOSS_DEVICE:-ctyon-ct07}/camera
OUT=${1:?usage: build.sh <outdir>}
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

mkdir -p "$OUT/gen"
python3 "$REPO/tools/camera-extract.py" --sysroot "$MTKOSS_SYSROOT" --out-dir "$OUT/gen"

# Device values for the emulated kernel and for the driver's expectations.
conf() { sed -n "s/^$1[[:space:]]*=[[:space:]]*//p" "$DEV/camera.conf" | head -1; }
WORLD=(
    "EMU_MAIN_INDEX=$(conf main_sensor_index)"
    "EMU_SUB_INDEX=$(conf sub_sensor_index)"
    "EMU_MAIN_ID=$(conf main_sensor_id)"
    "EMU_SUB_ID=$(conf sub_sensor_id)"
    "EMU_SENSOR_LINE=$(conf sensor_line_length)"
    "EMU_SENSOR_FRAME=$(conf sensor_frame_length)"
    "EMU_SENSOR_PCLK=$(conf sensor_pclk)"
    "EMU_SENSOR_WIDTH=$(conf sensor_preview_width)"
    "EMU_SENSOR_HEIGHT=$(conf sensor_preview_height)"
)
DEFS=()
for w in "${WORLD[@]}"; do
    DEFS+=("-D${w%%=*}=${w#*=}")
done
printf '%s\n' "${WORLD[@]}" >"$OUT/gen/world.txt"

INC=(-I"$PLAT" -I"$COMP/src" -I"$OUT/gen")

# The replacement library.
"$ARMCC" --so "${INC[@]}" "$COMP/src/sensor.c" "$COMP/src/isp.c" "$COMP/src/pipe.c" \
    "$COMP/src/program.c" \
    -o "$OUT/libmtkoss_camera.so" -std=c11 -Wall -Werror -Wno-unused-parameter \
    -Wl,-soname,libmtkoss_camera.so

# The emulated kernel.
"$ARMCC" --so "${INC[@]}" "$HERE/emu.c" -o "$OUT/libcamemu.so" -std=c11 -Wall \
    -Wno-unused-parameter

# Drivers.
"$ARMCC" "${INC[@]}" "${DEFS[@]}" "$HERE/camera_t.c" -o "$OUT/camera_t" \
    -L"$OUT" -lmtkoss_camera -std=c11 -Wall -Werror -Wno-unused-parameter \
    -Wl,-rpath,"$OUT"
"$ARMCC" "${INC[@]}" "${DEFS[@]}" "$HERE/pipe_t.c" -o "$OUT/pipe_t" \
    -L"$OUT" -lmtkoss_camera -std=c11 -Wall -Werror -Wno-unused-parameter \
    -Wl,-rpath,"$OUT"
"$ARMCC" "${INC[@]}" "$HERE/abi.c" -o "$OUT/abi" -std=c11 -Wall -Werror
"$ARMCC" "${INC[@]}" "$HERE/stock_probe.c" -o "$OUT/stock_probe" -ldl -std=c11 -Wall \
    -Wno-unused-parameter
"$ARMCC" --so "$HERE/gfxstub.c" -o "$OUT/libcamgfxstub.so" -std=c11 -Wall

# The phone-side tools. build.sh next to them explains why there are two files: the static one the
# maintainer pushes to the phone, and the same source linked against libc for the emulated kernel.
"$COMP/tools/build.sh" "$OUT" "$PLAT"
