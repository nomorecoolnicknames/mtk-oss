#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build the media replacements, the profile table, the emulated kernel shim,
# the ABI probe and the differential drivers.
#   tests/build.sh <outdir>
# MEDIA_TEST_BITS=64 builds everything for AArch64 instead (tests/run.sh does both).
set -e
: "${ARMCC:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_TREE:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
LIB=lib
if [ "${MEDIA_TEST_BITS:-32}" = 64 ]; then
    ARMCC=${ARMCC64:?source tools/emu/env.sh first}
    LIB=lib64
fi
HERE=$(cd "$(dirname "$0")" && pwd)
COMP=$(cd "$HERE/.." && pwd)
REPO=$(cd "$COMP/../.." && pwd)
DEV=$REPO/devices/${MTKOSS_DEVICE:-ctyon-ct07}/media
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
echo "$PLAT" >"$OUT/platform-dir"
rm -rf "$OUT/config" "$OUT/noconfig" "$OUT/override"
mkdir -p "$OUT/config" "$OUT/noconfig" "$OUT/override"
for f in "$DEV"/*.conf; do
    [ -f "$f" ] && cp "$f" "$OUT/config/"
done

# The profile tables always come from the 32-bit stock library, as in Android.mk;
# the 64-bit comparison then proves that the 64-bit one holds the same tables.
if [ -n "${MTKOSS_media_STOCK_BWC_LIB:-}" ]; then
    python3 "$REPO/tools/media-extract.py" --stock-lib "$MTKOSS_media_STOCK_BWC_LIB" \
        --out-dir "$OUT/gen"
else
    python3 "$REPO/tools/media-extract.py" --sysroot "$MTKOSS_SYSROOT" \
        --out-dir "$OUT/gen"
fi

INC=(-I"$PLAT" -I"$COMP/src" -I"$OUT/gen" -I"$REPO/common/config")

build_config() { # config_dir object
    "$ARMCC" -c -I"$REPO/common/config" -DMTKOSS_CONFIG_DIR="\"$1\"" \
        "$REPO/common/config/mtkoss_config.c" -o "$2"
}

build_m4u() { # output config_dir
    "$ARMCC" --so "${INC[@]}" -DMTKOSS_CONFIG_DIR="\"$2\"" "$COMP/src/m4u.cpp" \
        -o "$1" -llog -lcutils -Wl,-soname,libm4u.so -std=c++17 -Wall -Werror \
        -Wno-unused-parameter
}
build_bwc() { # output config_dir config_object
    "$ARMCC" --so "${INC[@]}" -DMTKOSS_CONFIG_DIR="\"$2\"" "$COMP/src/bwc.cpp" \
        "$3" -o "$1" -llog -Wl,-soname,libbwc.so -std=c++17 \
        -Wall -Werror -Wno-unused-parameter
}

build_config "$OUT/config" "$OUT/mtkoss_config.config.o"
build_config "$OUT/noconfig" "$OUT/mtkoss_config.noconfig.o"
build_config "$OUT/override" "$OUT/mtkoss_config.override.o"

build_m4u "$OUT/libm4u.so" "$OUT/config"
build_bwc "$OUT/libbwc.so" "$OUT/config" "$OUT/mtkoss_config.config.o"
build_bwc "$OUT/libbwc.noconfig.so" "$OUT/noconfig" "$OUT/mtkoss_config.noconfig.o"
build_bwc "$OUT/libbwc.override.so" "$OUT/override" "$OUT/mtkoss_config.override.o"

# The differential drivers link against the phone's stock libraries (run.sh
# selects stock or replacement at run time with LD_LIBRARY_PATH). The stock
# libm4u/libbwc live in system/$LIB on the CT07 and in system/vendor/$LIB on
# the Pro 7s.
STOCKLIB=$MTKOSS_SYSROOT/system/$LIB
[ -f "$STOCKLIB/libm4u.so" ] || STOCKLIB=$MTKOSS_SYSROOT/system/vendor/$LIB
[ -f "$STOCKLIB/libm4u.so" ] || { echo "build.sh: no stock libm4u.so under $MTKOSS_SYSROOT" >&2; exit 2; }

"$ARMCC" --so "${INC[@]}" "$HERE/emu.c" -o "$OUT/libemu.so" -Wall -Wno-unused-parameter
"$ARMCC" "${INC[@]}" "$HERE/answers.c" -o "$OUT/answers" -lcutils -std=c11 -Wall -Werror \
    -Wno-unused-parameter
"$ARMCC" "${INC[@]}" "$HERE/m4u_t.cpp" -o "$OUT/m4u_t" -L"$STOCKLIB" -lm4u -std=c++17 -Wall \
    -Wno-unused-parameter
"$ARMCC" "${INC[@]}" "$HERE/bwc_t.cpp" -o "$OUT/bwc_t" -L"$STOCKLIB" -lbwc -std=c++17 -Wall \
    -Wno-unused-parameter
