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
set -u
: "${RUN32:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:?usage: run.sh <outdir>}
STOCK=$MTKOSS_SYSROOT/system/lib/hw/lights.$MTKOSS_PLATFORM.so
[ -f "$STOCK" ] || { echo "no stock module at $STOCK"; exit 2; }
"$HERE/build.sh" "$OUT" || exit 1
declare -A MOD=( [stock]=$STOCK [new]=$OUT/lights.so )
FAIL=0

for fx in backlights denied all readonly; do
    for who in stock new; do
        LEDSIM_FIXTURE=$HERE/fixtures/$fx.txt LEDSIM_TRACE=$OUT/$fx.$who.trace \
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
for who in stock new; do
    if grep -q '=> fd$' "$OUT/denied.$who.trace" || grep -q '^WRITE ' "$OUT/denied.$who.trace"; then
        echo "FAIL denied/$who: a write got through a node the HAL cannot write"; FAIL=1
    fi
    for node in lcd keyboard button; do
        grep -q "^WRITE /sys/class/leds/$node-backlight/brightness " "$OUT/backlights.$who.trace" ||
            { echo "FAIL backlights/$who: $node-backlight never written"; FAIL=1; }
    done
done
exit $FAIL
