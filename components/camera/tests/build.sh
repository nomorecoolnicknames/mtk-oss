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
    "$COMP/src/program.c" "$COMP/src/threea.c" "$COMP/src/hal_convert.c" \
    -o "$OUT/libmtkoss_camera.so" -std=c11 -Wall -Werror -Wno-unused-parameter \
    -Wl,-soname,libmtkoss_camera.so

# The open JPEG encoder the HAL links against (components/jpeg; its own tests build the same
# library the same way).
"$REPO/components/jpeg/tests/build.sh" "$OUT/jpeg" >/dev/null

# The open ION client the device buffer source links against (components/graphics/ion_mtk; the
# ROM build links the graphics component's libion_mtk module, Android.mk).
"$ARMCC" --so "${INC[@]}" -I"$REPO/components/graphics" \
    "$REPO/components/graphics/ion_mtk/ion_mtk.c" \
    -o "$OUT/libion_mtk.so" -std=c11 -Wall -Werror -Wno-unused-parameter \
    -Wl,-soname,libion_mtk.so

# The open camera HAL module, built the way the ROM build defines it (Android.mk): the device
# DMA buffer source (ION + M4U) against the emulated /dev/ion and /proc/m4u, and the per-phone
# configuration read from the test config directory instead of /vendor/etc/mtkoss.
# Two tree include dirs are needed: <system/camera.h> and <system/graphics.h> live in
# system/core/libsystem/include (the harness armcc adds it implicitly; the ROM build lists it in
# LOCAL_C_INCLUDES), and hardware/camera_common.h pulls in <system/camera_vendor_tags.h>, which
# lives in system/media/camera/include.
HAL_INC=("${INC[@]}" -I"$REPO/common/config" -I"$REPO/components/jpeg/src" \
    -I"$MTKOSS_TREE/system/core/libsystem/include" \
    -I"$MTKOSS_TREE/system/media/camera/include")
mkdir -p "$OUT/config"
cp "$DEV/camera.conf" "$OUT/config/camera.conf"
"$ARMCC" --so "${HAL_INC[@]}" \
    -DMTKOSS_CONFIG_DIR="\"$OUT/config\"" \
    "$COMP/src/hal.c" "$COMP/src/hal_bufsrc_ion.c" "$COMP/src/hal_exif.c" \
    "$REPO/common/config/mtkoss_config.c" \
    -o "$OUT/camera.$MTKOSS_PLATFORM.so" -std=c11 -Wall -Werror -Wno-unused-parameter \
    -L"$OUT" -L"$OUT/jpeg" -lmtkoss_camera -lmtkoss_jpeg -lion_mtk -lhardware \
    -Wl,-soname,"camera.$MTKOSS_PLATFORM.so"

# The same HAL for a phone whose configuration names no sensor table entries: it searches the
# kernel's table itself. Only the configuration directory differs.
mkdir -p "$OUT/auto/config"
grep -Ev '^[[:space:]]*(main|sub)_sensor_index[[:space:]]*=' "$DEV/camera.conf" >"$OUT/auto/config/camera.conf"
"$ARMCC" --so "${HAL_INC[@]}" \
    -DMTKOSS_CONFIG_DIR="\"$OUT/auto/config\"" \
    "$COMP/src/hal.c" "$COMP/src/hal_bufsrc_ion.c" "$COMP/src/hal_exif.c" \
    "$REPO/common/config/mtkoss_config.c" \
    -o "$OUT/auto/camera.$MTKOSS_PLATFORM.so" -std=c11 -Wall -Werror -Wno-unused-parameter \
    -L"$OUT" -L"$OUT/jpeg" -lmtkoss_camera -lmtkoss_jpeg -lion_mtk -lhardware \
    -Wl,-soname,"camera.$MTKOSS_PLATFORM.so"

# The fake gralloc module the HAL tests preload (hal_stub.c explains why it is a separate library).
"$ARMCC" --so "${INC[@]}" "$HERE/hal_stub.c" -o "$OUT/libhalstub.so" -std=c11 -Wall \
    -Wno-unused-parameter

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
"$ARMCC" "${INC[@]}" "${DEFS[@]}" "$HERE/threea_t.c" -o "$OUT/threea_t" \
    -L"$OUT" -lmtkoss_camera -std=c11 -Wall -Werror -Wno-unused-parameter \
    -Wl,-rpath,"$OUT"
"$ARMCC" "${INC[@]}" -I"$REPO/components/jpeg/src" \
    -I"$MTKOSS_TREE/system/core/libsystem/include" \
    -I"$MTKOSS_TREE/system/media/camera/include" \
    "$HERE/hal_t.c" -o "$OUT/hal_t" \
    -L"$OUT/jpeg" -lmtkoss_jpeg -ldl -std=c11 -Wall -Werror -Wno-unused-parameter \
    -Wl,-rpath,"$OUT/jpeg"
"$ARMCC" "${INC[@]}" "$HERE/abi.c" -o "$OUT/abi" -std=c11 -Wall -Werror
"$ARMCC" "${INC[@]}" "$HERE/stock_probe.c" -o "$OUT/stock_probe" -ldl -std=c11 -Wall \
    -Wno-unused-parameter

# The buffer-source drivers: the open source against the open libion_mtk built above, and the
# stock libcamdrv.so (run with the phone's own libraries, see run.sh).
"$ARMCC" "${INC[@]}" "$HERE/bufsrc_t.c" "$COMP/src/hal_bufsrc_ion.c" -o "$OUT/bufsrc_t" \
    -L"$OUT" -lion_mtk -std=c11 -Wall -Werror -Wno-unused-parameter \
    -Wl,-rpath,"$OUT"
"$ARMCC" "${INC[@]}" "$HERE/stock_imem.c" -o "$OUT/stock_imem" -ldl -std=c11 -Wall \
    -Wno-unused-parameter
"$ARMCC" --so "$HERE/gfxstub.c" -o "$OUT/libcamgfxstub.so" -std=c11 -Wall

# The phone-side tools. build.sh next to them explains why there are two files: the static one the
# maintainer pushes to the phone, and the same source linked against libc for the emulated kernel.
"$COMP/tools/build.sh" "$OUT" "$PLAT"
