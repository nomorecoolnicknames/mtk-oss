#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build the hwc replacement, the emulated kernel tap and the test programs.
#   tests/build.sh <outdir>
# Configuration is compiled to <outdir>/config (device .conf files installed
# there by run.sh) and a second set of binaries to <outdir>/config-none for
# the platform-defaults test.
set -e
: "${ARMCC:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
COMP=$REPO/components/hwc
PLAT=${MTKOSS_PLATFORM_DIR:-$REPO/platform/mt6735-k3.18}
DEV=$REPO/devices/${MTKOSS_DEVICE:-ctyon-ct07}/hwc
OUT=${1:?usage: build.sh <outdir>}
mkdir -p "$OUT/b" "$OUT/config" "$OUT/config-none"
INC=(-I"$COMP" -I"$PLAT" -I"$REPO/components/graphics" -I"$REPO/common/config" -I"$HERE")
COMMON=("$COMP/hwc_config.c" "$REPO/common/config/mtkoss_config.c")
CFGFLAG=(-DMTKOSS_CONFIG_DIR="\"$OUT/config\"")
CFGNONE=(-DMTKOSS_CONFIG_DIR="\"$OUT/config-none\"")

"$ARMCC" --so "${INC[@]}" "${CFGFLAG[@]}" "$COMP/hwc.c" "${COMMON[@]}" \
    -o "$OUT/b/hwcomposer_new.so" -llog -Wall -Wextra -Wno-unused-parameter -Werror
"$ARMCC" --so "${INC[@]}" "${CFGNONE[@]}" "$COMP/hwc.c" "${COMMON[@]}" \
    -o "$OUT/b/hwcomposer_default.so" -llog -Wall -Wextra -Wno-unused-parameter -Werror
"$ARMCC" --so "${INC[@]}" "${CFGFLAG[@]}" "$HERE/tap/tap.c" "${COMMON[@]}" \
    -o "$OUT/b/libhwctap.so"
"$ARMCC" --so "${INC[@]}" "${CFGNONE[@]}" "$HERE/tap/tap.c" "${COMMON[@]}" \
    -o "$OUT/b/libhwctap_default.so"
"$ARMCC" "${INC[@]}" "${CFGFLAG[@]}" "$HERE/harness/harness.c" "${COMMON[@]}" \
    -o "$OUT/b/hwc_harness" -L"$OUT/b" -lhwctap -ldl
"$ARMCC" "${INC[@]}" "${CFGNONE[@]}" "$HERE/harness/harness.c" "${COMMON[@]}" \
    -o "$OUT/b/hwc_harness_default" -L"$OUT/b" -lhwctap_default -ldl
"$ARMCC" "${INC[@]}" "$HERE/worldprobe.c" -o "$OUT/b/worldprobe"
