#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build the graphics replacements and the differential test programs.
#   tests/build.sh <outdir>
set -e
: "${ARMCC:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
COMP=$REPO/components/graphics
COMMON=$REPO/common/config
PLAT=${MTKOSS_PLATFORM_DIR:-$REPO/platform/mt6735-k3.18}
OUT=${1:?usage: build.sh <outdir>}
CONF_DIR=$OUT/config
mkdir -p "$OUT" "$CONF_DIR"
INC=(-I"$COMP" -I"$PLAT" -I"$COMMON" "-DMTKOSS_CONFIG_DIR=\"$CONF_DIR\"")

"$ARMCC" --so "${INC[@]}" "$COMP/ion_mtk/ion_mtk.c" -o "$OUT/libion_mtk_new.so"
"$ARMCC" --so "${INC[@]}" -lhardware "$COMP/gralloc_extra/gralloc_extra.c" \
    -o "$OUT/libgralloc_extra_new.so"
"$ARMCC" --so "${INC[@]}" -L"$OUT" -lion_mtk_new -lgralloc_extra_new -lhardware \
    "$COMP/gralloc/gralloc.c" -o "$OUT/gralloc_new.so"
"$ARMCC" --so "${INC[@]}" -llog "$COMP/memtrack/memtrack.c" "$COMMON/mtkoss_config.c" \
    -o "$OUT/memtrack_new.so"
"$ARMCC" --so "${INC[@]}" "$COMP/ui_ext/ui_ext.c" -o "$OUT/libui_ext_new.so"
"$ARMCC" --so "${INC[@]}" "$COMP/ged/ged.c" -o "$OUT/libged_new.so"
"$ARMCC" --so "${INC[@]}" "$COMP/gpu_aux/gpu_aux.c" -o "$OUT/libgpu_aux_new.so"

"$ARMCC" --so "${INC[@]}" "$HERE/emu.c" "$COMMON/mtkoss_config.c" -o "$OUT/libemu.so"
"$ARMCC" "${INC[@]}" "$HERE/gralloc/dt.c" -o "$OUT/dt"
"$ARMCC" "${INC[@]}" "$HERE/gralloc/td.c" -o "$OUT/td"
"$ARMCC" "${INC[@]}" "$HERE/ion/probe.c" "$COMMON/mtkoss_config.c" -o "$OUT/ion_probe"
"$ARMCC" --so "${INC[@]}" "$HERE/gedlib/emul.c" -o "$OUT/libemul_ged.so"
"$ARMCC" "${INC[@]}" "$HERE/gedlib/probe.c" -o "$OUT/ged_probe"
"$ARMCC" --so "${INC[@]}" "$HERE/memtrack/emu_dbgfs.c" "$COMMON/mtkoss_config.c" \
    -o "$OUT/libemu_dbgfs.so"
"$ARMCC" "$HERE/memtrack/t6mt.c" -o "$OUT/t6mt"
"$ARMCC" "${INC[@]}" "$HERE/ui_ext/probe.c" -o "$OUT/ui_ext_probe"
