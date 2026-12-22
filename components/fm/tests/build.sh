#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build the FM replacements, the emulated /dev/fm shim, the drivers, the
# generated stock table and the ABI probe.
#   tests/build.sh <outdir>
set -e
: "${ARMCC:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_TREE:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
COMP=$(cd "$HERE/.." && pwd)
REPO=$(cd "$COMP/../.." && pwd)
DEV=$REPO/devices/${MTKOSS_DEVICE:-ctyon-ct07}/fm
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

CONF=$OUT/config
NO_CONF=$OUT/noconfig
OVERRIDE_CONF=$OUT/override
rm -rf "$CONF" "$NO_CONF" "$OVERRIDE_CONF"
mkdir -p "$OUT/gen" "$CONF" "$NO_CONF" "$OVERRIDE_CONF"
for f in "$DEV"/*.conf; do
    [ -f "$f" ] || continue
    case "$(basename "$f")" in
    fm.conf) cp "$f" "$CONF/" ;;
    esac
done
cat >"$OVERRIDE_CONF/fm.conf" <<'CONF'
chipid_property = test.fm.chipid
band = 3
low_band = 7600
high_band = 9000
seek_space = 5
max_scan_num = 20
seek_lev = 7
scan_sort = 2
short_ana_sup = false
rssi_th_l2 = -90
CONF

python3 "$REPO/tools/fm-extract.py" --sysroot "$MTKOSS_SYSROOT" --out-dir "$OUT/gen"

INC=(-I"$PLAT" -I"$COMP/src" -I"$OUT/gen" -I"$REPO/common/config")
build_cust() { # output config_dir
    "$ARMCC" --so "${INC[@]}" -DMTKOSS_CONFIG_DIR="\"$2\"" \
        "$COMP/src/fm_cust.c" "$REPO/common/config/mtkoss_config.c" \
        -o "$1" -lcutils -llog -Wl,-soname,libfmcust.so \
        -std=c11 -Wall -Werror -Wno-unused-parameter
}
build_cust "$OUT/libfmcust.so" "$CONF"
build_cust "$OUT/libfmcust.noconfig.so" "$NO_CONF"
build_cust "$OUT/libfmcust.override.so" "$OVERRIDE_CONF"

"$ARMCC" --so "${INC[@]}" "$COMP/src/fm_core.cpp" "$COMP/src/common.cpp" \
    "$COMP/src/fm_jni.cpp" -I"$MTKOSS_TREE/libnativehelper/include_jni" \
    -o "$OUT/libfmjni.so" -llog -ldl -Wl,-soname,libfmjni.so -O2 \
    -fno-exceptions -fno-rtti -Wall -Wno-unused-parameter -Wno-unused-variable \
    -Wno-unused-function

"$ARMCC" --so "${INC[@]}" "$HERE/fmrec.c" -o "$OUT/fmrec.so" \
    -ldl -Wall -Wno-unused-parameter
"$ARMCC" "${INC[@]}" "$HERE/fm_cust_driver.c" -o "$OUT/fm_cust_driver" \
    -ldl -Wall -Wno-unused-parameter
"$ARMCC" "${INC[@]}" "$HERE/fm_jni_driver.cpp" -o "$OUT/fm_jni_driver" \
    -I"$MTKOSS_TREE/libnativehelper/include_jni" -ldl -Wall \
    -Wno-unused-parameter -Wno-unused-function -fno-exceptions -fno-rtti
"$ARMCC" "${INC[@]}" "$HERE/answers.c" -o "$OUT/answers"
