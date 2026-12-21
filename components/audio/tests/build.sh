#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build the audio replacement, the emulated kernel shim, the test driver, the
# generated stock tables and the emulated filesystem.
#   tests/build.sh <outdir>
set -e
: "${ARMCC:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_TREE:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
COMP=$(cd "$HERE/.." && pwd)
REPO=$(cd "$COMP/../.." && pwd)
DEV=${MTKOSS_DEVICE:-ctyon-ct07}
PLAT=${MTKOSS_PLATFORM_DIR:-$REPO/platform/mt6735-k3.18}
DEVICE=$REPO/devices/$DEV/audio
FIXTURES=$DEVICE/fixtures
OUT=${1:?usage: build.sh <outdir>}
CONFIG_DIR=$OUT/config
KERNEL=${MTKOSS_KERNEL_SRC:?set MTKOSS_KERNEL_SRC to the phone kernel tree}
DEFCONFIG="$KERNEL/$(cat "$FIXTURES/kernel_defconfig")"
KAUDIO="$KERNEL/sound/soc/mediatek/mt_soc_audio_v3"
MODULE="$OUT/hw/audio.primary.$MTKOSS_PLATFORM.so"

for d in "$KAUDIO" "$(dirname "$DEFCONFIG")"; do
    [ -d "$d" ] || { echo "build: missing kernel source path $d" >&2; exit 2; }
done

mkdir -p "$OUT/build" "$OUT/hw" "$OUT/hdr/include/hardware" "$OUT/gen"
rm -rf "$CONFIG_DIR"
mkdir -p "$CONFIG_DIR"
cp "$DEVICE"/*.conf "$CONFIG_DIR"/

fail() { echo "build: $*" >&2; exit 1; }

# The device tree patches audio.h so the stock HAL's older audio_hw_device slots
# stay aligned; compile both the driver and the replacement against that header.
HDR=$OUT/hdr
cp "$MTKOSS_TREE/hardware/libhardware/include/hardware/audio.h" \
    "$HDR/include/hardware/audio.h" || fail "copy audio.h"
patch -s --forward --batch -p1 -d "$HDR" < "$FIXTURES/audio_hw_device.patch" \
    || fail "patch audio.h"

python3 "$REPO/tools/audio-extract.py" \
    --nvram-lib "$MTKOSS_SYSROOT/system/lib/libcustom_nvram.so" --out-dir "$OUT/gen" \
    || fail "audio-extract.py"
python3 "$HERE/gen_mixer_table.py" "$KAUDIO" "$DEFCONFIG" > "$OUT/gen/mixer_table.h" \
    || fail "gen_mixer_table.py"
python3 "$HERE/gen_pcm_limits.py" "$KAUDIO" "$OUT/gen" > /dev/null \
    || fail "gen_pcm_limits.py"
python3 "$HERE/gen_fakefs.py" "$KAUDIO" "$FIXTURES/test_world.conf" "$OUT/fakefs" \
    "$OUT/gen/pcm_links.txt" > /dev/null \
    || fail "gen_fakefs.py"

SHIM_INC=(-I"$OUT/gen" -I"$HDR/include" -I"$PLAT" -I"$FIXTURES" -I"$HERE")
"$ARMCC" --so "${SHIM_INC[@]}" "$HERE/halrec.c" -o "$OUT/build/libhalrec.so" 2>&1 \
    | grep -E 'error' && fail "halrec.c"
"$ARMCC" -I"$HDR/include" -I"$MTKOSS_TREE/system/media/audio/include" -I"$HERE" \
    "$HERE/halcheck.c" -o "$OUT/build/halcheck" -ldl 2>&1 | grep -E 'error' && fail "halcheck.c"
"$ARMCC" --so -I"$HDR/include" -I"$COMP/src" -I"$REPO/common/config" -I"$PLAT" \
    -I"$OUT/gen" -I"$MTKOSS_TREE/system/media/audio/include" \
    "-DMTKOSS_CONFIG_DIR=\"$CONFIG_DIR\"" \
    "$COMP"/src/*.c "$REPO"/common/config/mtkoss_config.c \
    -o "$MODULE" 2>&1 | grep -E 'error' && fail "src"
exit 0
