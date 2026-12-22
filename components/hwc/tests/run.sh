#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Differential, property and kernel-audit tests for the hwc component.
#   tests/run.sh <outdir>
# Builds everything, runs the stock module and the replacement through the
# scenarios, compares their answers, checks the replacement's properties and
# audits the emulated kernel's answers against the kernel source.  Exit status
# 0 only if every check passes and everything is written under <outdir>.
set -u
: "${RUN32:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
DEV=$REPO/devices/${MTKOSS_DEVICE:-ctyon-ct07}/hwc
OUT=${1:?usage: run.sh <outdir>}
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
LOGS=$OUT/logs
mkdir -p "$LOGS" "$OUT/tmp"
SYS=$MTKOSS_SYSROOT
STOCK=/system/lib/hw/hwcomposer.$MTKOSS_PLATFORM.so
GRALLOC=/system/lib/hw/gralloc.$MTKOSS_PLATFORM.so

for f in "$SYS$STOCK" "$SYS$GRALLOC"; do
    if [ ! -f "$f" ]; then
        echo "missing stock file: $f"
        exit 2
    fi
done

rm -rf "$OUT/config" "$OUT/config-none"
mkdir -p "$OUT/config" "$OUT/config-none"
cp "$DEV"/*.conf "$OUT/config"/
"$HERE/build.sh" "$OUT" || exit 1
echo "strict-build=ok" > "$LOGS/strict.txt"

if [ "${MTKOSS_DEVICE:-ctyon-ct07}" = meizu-m5c ]; then
    # The M5c stock composer (ELF64, the blob a 64-bit userspace loads)
    # speaks the 3.18 display ABI, which the k4.9 kernel serves only
    # partially: two of its words match no case label and the present
    # fence comes back with swapped members.  No differential run against
    # it can pass for any ABI view the kernel serves, and the target
    # image builds the device tree's own open forge_hwc.c instead.
    # Prove the gap mechanically instead; see SPEC.md, mt6735-k4.9
    # section.  The build above still checks that the component compiles
    # against this platform's headers.
    exec python3 "$HERE/m5c_abi_gap.py" "$REPO" "$SYS" \
        "${MTKOSS_PLATFORM_DIR:?source tools/emu/env.sh first}" "$OUT"
fi

STOCK_FILE=${MTKOSS_hwc_STOCK:-$SYS$STOCK}
python3 "$REPO/tools/hwc-extract-ioctls.py" "$STOCK_FILE" > "$OUT/hwc-ioctls.txt" || exit 1

# The CT07 sysroot carries a gui shim the stock module needs under the
# harness; a sysroot without it (the M5c one has the real vendor
# libui_ext/libgui_ext) preloads only the kernel tap.
GUISHIM=/system/vendor/lib/libmtkshim_gui.so
[ -f "$SYS$GUISHIM" ] || GUISHIM=
PRELOAD="$OUT/b/libhwctap.so"
[ -n "$GUISHIM" ] && PRELOAD="$PRELOAD $GUISHIM"

scenario_env() {
    case "$1" in
    maxlayer) echo "HWC_TAP_MAXLAYER=3" ;;
    config) echo "HWC_TAP_PHYS=34x46" ;;
    nopresent) echo "HWC_TAP_FAIL=GET_PRESENT_FENCE" ;;
    preparenull) echo "HWC_TAP_PREPARE_NULL=0" ;;
    closewait) echo "HWC_TAP_SLOWWAIT=300" ;;
    stall-nomode) echo "HWC_TAP_FAIL=SET_SESSION_MODE" ;;
    fail-*) echo "HWC_TAP_FAIL=${1#fail-}" ;;
    esac
}

run_one() {
    who=$1
    lib=$2
    sc=$3
    hallog=$4
    taplog=$5
    watch=$6
    envkv=$7
    local eargs=()
    [ -n "$envkv" ] && eargs=(-E "$envkv")
    (
        cd "$OUT" || exit 1
        "$RUN32" \
            -E LD_LIBRARY_PATH="$OUT/b:.:/system/lib:/system/vendor/lib" \
            -E LD_PRELOAD="$PRELOAD" \
            -E HWC_TAP_LOG="$taplog" \
            -E HWC_TAP_TMP="$OUT/tmp" \
            -E HWC_TAP_PROPS="" \
            -E HWC_WATCHDOG="$watch" \
            -E HWC_GRALLOC="$GRALLOC" \
            "${eargs[@]}" \
            ./b/hwc_harness "$lib" "$sc" > "$hallog" 2>&1
    )
    _rc=$?
    if [ "$who" = stock ] && [ "$_rc" -ne 0 ] && [ "$_rc" -ne 3 ]; then
        return 0
    fi
    return 0
}

DIFF_SCEN="basic blank vsync power rgb565 three video transform overflow scaled
           fractional offscreen solid nullhandle skip alpha dump layout reduce
           blankflight maxlayer"
CHECK_SCEN="basic noconfig vsync alpha reduce three rgb565 layout overflow maxlayer
            scaled fractional offscreen solid nullhandle skip blankflight
            frames1000 stall stall-nomode fail-PREPARE_INPUT_BUFFER
            fail-SET_INPUT_BUFFER fail-TRIGGER_SESSION fail-GET_PRESENT_FENCE
            fail-CREATE_SESSION fail-GET_SESSION_INFO"
AUDIT_SCEN="basic power blankflight config offframe nopresent preparenull
             vsyncidle closewait"
ALL_SCEN=$(printf '%s\n' $DIFF_SCEN $CHECK_SCEN $AUDIT_SCEN | awk '!seen[$0]++')

echo "== running the replacement"
for sc in $ALL_SCEN; do
    kv=$(scenario_env "$sc")
    run_one repl ./b/hwcomposer_new.so "$sc" "$LOGS/$sc.repl.log" \
        "$LOGS/$sc.repl.tap.log" 60 "$kv"
done

echo "== running with no configuration file (platform defaults)"
(
    cd "$OUT" || exit 1
    "$RUN32" \
        -E LD_LIBRARY_PATH="$OUT/b:.:/system/lib:/system/vendor/lib" \
        -E LD_PRELOAD="$OUT/b/libhwctap_default.so${GUISHIM:+ $GUISHIM}" \
        -E HWC_TAP_LOG="$LOGS/noconfig.repl.tap.log" \
        -E HWC_TAP_TMP="$OUT/tmp" \
        -E HWC_TAP_PROPS="" \
        -E HWC_WATCHDOG=60 \
        -E HWC_GRALLOC="$GRALLOC" \
        ./b/hwc_harness_default ./b/hwcomposer_default.so basic \
        > "$LOGS/noconfig.repl.log" 2>&1
)

echo "== running the stock module"
for sc in $DIFF_SCEN; do
    kv=$(scenario_env "$sc")
    run_one stock "$STOCK" "$sc" "$LOGS/$sc.stock.log" \
        "$LOGS/$sc.stock.tap.log" "${STOCK_WATCH:-2}" "$kv"
done

echo "== probing the emulated kernel"
(
    cd "$OUT" || exit 1
    "$RUN32" \
        -E LD_LIBRARY_PATH="$OUT/b:.:/system/lib:/system/vendor/lib" \
        -E LD_PRELOAD="$OUT/b/libhwctap.so" \
        -E HWC_TAP_LOG="$LOGS/world.tap.log" \
        -E HWC_TAP_TMP="$OUT/tmp" \
        ./b/worldprobe > "$LOGS/world.log" 2>&1
)

FAIL=0
echo "== differential comparison against the stock module"
python3 "$HERE/compare.py" "$LOGS" "$OUT/hwc-ioctls.txt" "$OUT/compare.txt" \
    $DIFF_SCEN || FAIL=1

echo "== property checks"
python3 "$HERE/findings.py" "$LOGS" $CHECK_SCEN > "$OUT/findings.txt" 2>&1
frc=$?
cat "$OUT/findings.txt"
[ "$frc" -eq 0 ] || FAIL=1

echo "== kernel and composer audit"
python3 "$HERE/audit.py" "$LOGS" "$DEV" > "$OUT/audit.txt" 2>&1
arc=$?
cat "$OUT/audit.txt"
[ "$arc" -eq 0 ] || FAIL=1

echo "== configuration defaults"
python3 "$HERE/config.py" "$REPO" "$DEV" "$LOGS" > "$OUT/config.txt" 2>&1
crc=$?
cat "$OUT/config.txt"
[ "$crc" -eq 0 ] || FAIL=1

if [ "$FAIL" -eq 0 ]; then
    echo "OK: all hwc tests passed"
else
    echo "FAILED: see $OUT"
fi
exit "$FAIL"
