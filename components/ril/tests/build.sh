#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build the replacement, the test harness and the shim.
#   tests/build.sh <outdir>
set -e
: "${ARMCC:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_DEVICE:=ctyon-ct07}"
HERE=$(cd "$(dirname "$0")" && pwd)
COMP=$(cd "$HERE/.." && pwd)
REPO=$(cd "$COMP/../.." && pwd)
PLAT=${MTKOSS_PLATFORM_DIR:-$REPO/platform/mt6735-k3.18}
DEV=$REPO/devices/$MTKOSS_DEVICE/ril
OUT=${1:?usage: build.sh <outdir>}
mkdir -p "$OUT/gen"

CONF_DIR=$OUT/config
NO_CONF_DIR=$OUT/no-config
rm -rf "$CONF_DIR" "$NO_CONF_DIR"
mkdir -p "$CONF_DIR" "$NO_CONF_DIR"
for f in "$DEV"/*.conf; do
    [ -e "$f" ] && cp "$f" "$CONF_DIR/"
done

STOCK_LIB=${MTKOSS_ril_STOCK_LIB:-$MTKOSS_SYSROOT/system/lib/mtk-ril.so}
python3 "$REPO/tools/ril-extract-stock.py" --stock-lib "$STOCK_LIB" \
    --out-dir "$OUT/gen"

INC=(-I"$COMP" -I"$PLAT" -I"$OUT/gen" -I"$REPO/common/config")
RIL_SRC=("$COMP/mtk_ril.c" "$COMP/atchannel.c" "$COMP/at_tok.c" \
    "$COMP/ccmni.c" "$COMP/ril_config.c" "$COMP/ril_librilmtk_compat.c" \
    "$REPO/common/config/mtkoss_config.c")
build_ril() { # output config_dir
    "$ARMCC" --so "${INC[@]}" -DMTKOSS_CONFIG_DIR="\"$2\"" \
        "${RIL_SRC[@]}" -o "$1"
}
build_ril "$OUT/libril_new.so" "$CONF_DIR"
build_ril "$OUT/libril_new.noconfig.so" "$NO_CONF_DIR"

"$ARMCC" --so -I"$PLAT" "$HERE/shimdev.c" -o "$OUT/librilshim.so"
"$ARMCC" "${INC[@]}" -DMTKOSS_CONFIG_DIR="\"$CONF_DIR\"" \
    "$HERE/rild6.c" "$COMP/ril_config.c" "$REPO/common/config/mtkoss_config.c" \
    -o "$OUT/rild6" -ldl
"$ARMCC" "$HERE/atdiff.c" -o "$OUT/atdiff" -ldl
"$ARMCC" -I"$PLAT" "$HERE/answers.c" -o "$OUT/answers" -ldl
"$ARMCC" "$HERE/rilcompat.c" -o "$OUT/rilcompat" -ldl
