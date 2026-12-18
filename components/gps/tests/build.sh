#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build the GPS replacement, the /dev/gps shim, the differential driver, the
# emulated-answer probe and the generated stock chip-id header.
#   tests/build.sh <outdir>
set -e
: "${ARMCC:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_TREE:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
COMP=$(cd "$HERE/.." && pwd)
REPO=$(cd "$COMP/../.." && pwd)
DEV=$REPO/devices/${MTKOSS_DEVICE:-ctyon-ct07}/gps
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
    [ -n "$FAMILY" ] || {
        echo "build.sh: no platform family for $MTKOSS_PLATFORM" >&2
        exit 2
    }
    PLAT=$REPO/platform/$FAMILY-k${MTKOSS_KERNEL_VERSION:-3.18}
fi

CONF=$OUT/config
NO_CONF=$OUT/no-config
OVERRIDE_CONF=$OUT/override-config
rm -rf "$CONF" "$NO_CONF" "$OVERRIDE_CONF"
mkdir -p "$OUT/gen" "$CONF" "$NO_CONF" "$OVERRIDE_CONF"
for f in "$DEV"/*.conf; do
    [ -f "$f" ] || continue
    cp "$f" "$CONF/"
done

ALT=$OUT/override
cat >"$OVERRIDE_CONF/gps.conf" <<EOF
mnld_control_socket = $ALT/hal2mnld
mnld_event_socket = $ALT/mnld2hal
codec_socket = $ALT/codec_sock
location_file = $ALT/LOCATION.DAT
gps_conf_file = $ALT/gps.conf
epo_file = $ALT/EPOHAL.DAT
inet_gid = 3003
chipid_poll_count = 21
chipid_poll_interval_ms = 200
chipid_min_length = 5
EOF

if [ -n "${MTKOSS_gps_STOCK_MODULE:-}" ]; then
    python3 "$REPO/tools/gps-extract.py" --stock-module "$MTKOSS_gps_STOCK_MODULE" \
        --out-dir "$OUT/gen"
else
    python3 "$REPO/tools/gps-extract.py" --sysroot "$MTKOSS_SYSROOT" \
        --platform "$MTKOSS_PLATFORM" --out-dir "$OUT/gen"
fi

INC=(-I"$PLAT" -I"$COMP/src" -I"$OUT/gen" -I"$REPO/common/config")
build_module() { # output config_dir
    local out=$1 cfg=$2
    "$ARMCC" --so "${INC[@]}" -DMTKOSS_CONFIG_DIR="\"$cfg\"" \
        "$COMP/src/gps_hal.c" "$COMP/src/gps_config.c" "$COMP/src/proto.c" \
        "$COMP/src/nmea.c" "$REPO/common/config/mtkoss_config.c" \
        -o "$out" -lcutils -llog -std=c11 -Wall -Werror -Wno-unused-parameter
}
build_module "$OUT/gps.$MTKOSS_PLATFORM.so" "$CONF"
build_module "$OUT/gps.$MTKOSS_PLATFORM.noconfig.so" "$NO_CONF"
build_module "$OUT/gps.$MTKOSS_PLATFORM.override.so" "$OVERRIDE_CONF"

"$ARMCC" --so "${INC[@]}" "$HERE/sim.c" -o "$OUT/sim.so" -ldl
"$ARMCC" "${INC[@]}" "$HERE/gpsdiff.c" -o "$OUT/gpsdiff" -ldl
"$ARMCC" "${INC[@]}" "$HERE/answers.c" -o "$OUT/answers" -lcutils -ldl
