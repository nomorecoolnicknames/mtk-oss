#!/bin/bash
# Build the replacement, the sysfs emulation and the test driver.
#   tests/build.sh <outdir>
#
# The replacement reads its run-time configuration from $OUT/config/lights.conf
# (compiled in as MTKOSS_CONFIG_DIR); run.sh fills that directory from
# devices/$MTKOSS_DEVICE/lights/ when the device ships one.  No conf file means
# the platform defaults, which are the MT6735/MT6737 behaviour.
set -e
: "${ARMCC:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
OUT=${1:?usage: build.sh <outdir>}
CONF_DIR="$OUT/config"
mkdir -p "$OUT" "$CONF_DIR"
rm -f "$CONF_DIR"/*.conf
for f in "$REPO/devices/${MTKOSS_DEVICE:-ctyon-ct07}/lights/"*.conf; do
    [ -f "$f" ] && cp "$f" "$CONF_DIR/"
done
"$ARMCC" --so -I"$REPO/common/config" -DMTKOSS_CONFIG_DIR="\"$CONF_DIR\"" \
    "$HERE/../lights.c" "$REPO/common/config/mtkoss_config.c" -o "$OUT/lights.so" -llog
"$ARMCC" --so "$HERE/sysfs_sim.c" -o "$OUT/sysfs_sim.so"
"$ARMCC" "$HERE/harness.c" -o "$OUT/harness" -ldl
