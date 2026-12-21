#!/bin/bash
# Differential test: the stock lights module and the replacement, same calls,
# emulated /sys/class/leds, compared sysfs traffic, logs and return values.
#   tests/run.sh <outdir>
# Exit status 0 only if every fixture gives identical results and each
# fixture's trace answers the way the kernel does.
#
# Fixtures (SPEC.md 5.1):
#   backlights  lcd, keyboard and button backlights, writable by the HAL
#   denied      the same nodes without the init chown: every write gets EACCES
#   all         a board that also has red/green/blue and the jogball
#   readonly    one node writable, one not
#
# Against another phone (MTKOSS_DEVICE, MTKOSS_PLATFORM, MTKOSS_SYSROOT):
# the stock module is searched in system/lib/hw and system/vendor/lib/hw, the
# fixtures come from devices/<device>/lights/fixtures/ when that directory
# exists (a device whose kernel registers more LED nodes brings its own
# fixtures), and devices/<device>/lights/lights.conf configures the
# replacement (build.sh installs it into the compiled-in config dir).
set -u
: "${RUN32:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
DEV=${MTKOSS_DEVICE:-ctyon-ct07}
OUT=${1:?usage: run.sh <outdir>}
STOCK=$MTKOSS_SYSROOT/system/lib/hw/lights.$MTKOSS_PLATFORM.so
[ -f "$STOCK" ] || STOCK=$MTKOSS_SYSROOT/system/vendor/lib/hw/lights.$MTKOSS_PLATFORM.so
[ -f "$STOCK" ] || { echo "no stock module for $MTKOSS_PLATFORM under $MTKOSS_SYSROOT"; exit 2; }
FIXDIR=$HERE/fixtures
[ -d "$REPO/devices/$DEV/lights/fixtures" ] && FIXDIR=$REPO/devices/$DEV/lights/fixtures
"$HERE/build.sh" "$OUT" || exit 1
declare -A MOD=( [stock]=$STOCK [new]=$OUT/lights.so )
FAIL=0

# Extra light ids the device's stock module accepts (e.g. backlight1 on the
# Pro 7s); the harness probes them only when this file lists them.
unset LIGHTS_EXTRA_IDS
[ -f "$FIXDIR/extra-ids" ] && LIGHTS_EXTRA_IDS=$(cat "$FIXDIR/extra-ids")
export LIGHTS_EXTRA_IDS

# Extra set_light cases ("color:flash:on:off" tokens) for colour decodes the
# built-in table does not reach; same idea, from the device's fixtures dir.
unset LIGHTS_EXTRA_STATES
[ -f "$FIXDIR/extra-states" ] &&
    LIGHTS_EXTRA_STATES=$(sed -e 's/#.*//' -e '/^[ \t]*$/d' "$FIXDIR/extra-states" | tr '\n' ' ')
export LIGHTS_EXTRA_STATES

for fx in backlights denied all readonly; do
    for who in stock new; do
        LEDSIM_FIXTURE=$FIXDIR/$fx.txt LEDSIM_TRACE=$OUT/$fx.$who.trace \
        LD_PRELOAD=$OUT/sysfs_sim.so \
            "$RUN32" "$OUT/harness" "${MOD[$who]}" >"$OUT/$fx.$who.stdout" 2>"$OUT/$fx.$who.stderr"
    done
    for kind in trace stdout; do
        if diff -u "$OUT/$fx.stock.$kind" "$OUT/$fx.new.$kind" >"$OUT/$fx.$kind.diff"; then
            echo "PASS $fx: $kind identical"
        else
            echo "FAIL $fx: $kind differs, see $OUT/$fx.$kind.diff"; FAIL=1
        fi
    done
done

# The fixtures themselves must answer like the kernel (led-class.c: the
# attributes are 0644 root:root), or both modules could pass in a wrong world.
# expect-writes lists the "<name>-backlight" nodes the backlights fixture must
# see written; a device whose kernel registers different nodes brings its own
# list (the Pro 7s has lcd and sub, no keyboard/button).
EXPECT_WRITES="lcd keyboard button"
[ -f "$FIXDIR/expect-writes" ] && EXPECT_WRITES=$(cat "$FIXDIR/expect-writes")
for who in stock new; do
    if grep -q '=> fd$' "$OUT/denied.$who.trace" || grep -q '^WRITE ' "$OUT/denied.$who.trace"; then
        echo "FAIL denied/$who: a write got through a node the HAL cannot write"; FAIL=1
    fi
    for node in $EXPECT_WRITES; do
        grep -q "^WRITE /sys/class/leds/$node-backlight/brightness " "$OUT/backlights.$who.trace" ||
            { echo "FAIL backlights/$who: $node-backlight never written"; FAIL=1; }
    done
done
exit $FAIL
