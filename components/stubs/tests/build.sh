#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build the stub libraries, the emulator, the probes, the symbol table and the
# rendered fixtures for the differential test.
#   tests/build.sh <outdir>
set -e
: "${ARMCC:?source tools/emu/env.sh first}"
: "${RUN32:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
COMP=$REPO/components/stubs
DEV=$REPO/devices/${MTKOSS_DEVICE:-ctyon-ct07}/stubs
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

CONF=$OUT/config
NO_CONF=$OUT/no-config
rm -rf "$CONF" "$NO_CONF"
mkdir -p "$CONF" "$NO_CONF"
for f in "$DEV"/*.conf; do
    [ -f "$f" ] && cp "$f" "$CONF/"
done

python3 "$REPO/tools/stubs-extract.py" --sysroot "$MTKOSS_SYSROOT" --out-dir "$OUT/gen"

python3 "$HERE/mkfixtures.py" --platform "$PLAT/stubs_kernel.h" \
    --template "$COMP/tests/fixtures/answers.tmpl" --out "$OUT/fixture.answers.txt"
python3 "$HERE/mkfixtures.py" --platform "$PLAT/stubs_kernel.h" \
    --template "$DEV/fixtures/phone.tmpl" --out "$OUT/fixture.phone.txt"
python3 "$HERE/mkfixtures.py" --platform "$PLAT/stubs_kernel.h" \
    --template "$DEV/fixtures/daemons.tmpl" --out "$OUT/fixture.daemons.txt"

INC=(-I"$PLAT" -I"$OUT/gen" -I"$REPO/common/config")
"$ARMCC" --so "${INC[@]}" -DMTKOSS_CONFIG_DIR="\"$CONF\"" \
    "$COMP/libaed/aed.c" "$REPO/common/config/mtkoss_config.c" -o "$OUT/libaed.so"
"$ARMCC" --so "${INC[@]}" -DMTKOSS_CONFIG_DIR="\"$NO_CONF\"" \
    "$COMP/libaed/aed.c" "$REPO/common/config/mtkoss_config.c" \
    -o "$OUT/libaed.noconfig.so"
"$ARMCC" --so "${INC[@]}" "$COMP/libmrdump/mrdump.c" -o "$OUT/libmrdump.so"
"$ARMCC" --so "${INC[@]}" "$COMP/perfservicenative/perfservicenative.c" \
    -o "$OUT/libperfservicenative.so"

"$ARMCC" --so "$HERE/emu.c" -o "$OUT/emulator.so"
"$ARMCC" -I"$OUT/gen" "$HERE/probe.c" -o "$OUT/probe" -ldl
"$ARMCC" -I"$PLAT" "$HERE/answers.c" -o "$OUT/answers"
