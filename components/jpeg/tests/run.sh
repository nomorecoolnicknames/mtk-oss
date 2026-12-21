#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Differential tests for the jpeg component.
#   tests/run.sh <outdir>
#
# Three things are checked:
#   1. the ABI the replacement is built against (ioctl numbers, structure sizes and offsets)
#      against the values the platform header cites from the kernel source;
#   2. the replacement's behaviour under the emulated /proc/mtk_jpeg against the phone's own
#      libJpgEncPipe.so: the same scenario driver runs against both libraries, and the ioctl
#      trace (numbers and argument bytes) and the driver's output must be identical. If the stock
#      library cannot be loaded here the run says SKIP and names the reason; it never reports a
#      match it did not see;
#   3. the software codec's unit tests (round trips, small buffers, bad input, quality order),
#      run with the emulated kernel preloaded and with a check that no node traffic happened.
#
# Exit status 0 only if every check that could run passed.
set -u
: "${RUN32:?source tools/emu/env.sh first}"
: "${ARMCC:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:?usage: run.sh <outdir>}
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
mkdir -p "$OUT/logs"

SYS=$MTKOSS_SYSROOT/system
STOCK=$SYS/lib/libJpgEncPipe.so
[ -f "$STOCK" ] || { echo "missing stock library: $STOCK"; exit 2; }

"$HERE/build.sh" "$OUT" >"$OUT/logs/build.log" 2>&1 || { echo "build failed, see $OUT/logs/build.log"; exit 1; }

FAIL=0
SKIP=0
fail() { echo "FAIL $*"; FAIL=1; }
pass() { echo "PASS $*"; }
skip() { echo "SKIP $*"; SKIP=1; }

LP="$OUT:/system/lib:/system/vendor/lib"
PRELOAD="$OUT/libct07shim.so:$OUT/libjpegemu.so"

run_side() { # <library> <scenario> <logfile> [extra env...]
    local lib=$1 scen=$2 log=$3
    shift 3
    ( cd "$OUT" && timeout 60 "$RUN32" "$@" \
        -E LD_PRELOAD="$PRELOAD" -E LD_LIBRARY_PATH="$LP" -E JPEG_EMU_LOG="$log" \
        "$OUT/japi_t" "$lib" "$scen" ) 2>"$log.stderr"
}

# ---- 1. ABI ------------------------------------------------------------------
"$RUN32" "$OUT/abi" >"$OUT/abi.out" 2>"$OUT/abi.err" || fail "abi program did not run"
cat >"$OUT/abi.expected" <<'EOF'
abi node=/proc/mtk_jpeg
abi enc=0x0000780b,0x4040780c,0xc010780d,0x0000780e,0x0000780f
abi sizes drv_in=64 wait32=16 hal_in=44
abi hal_off dst=0 size=4 w=8 h=12 restart=16 mem=20 luma=24 chroma=28 exif=32 quality=36 format=40
abi drv_off dst=0 size=4 w=8 h=12 exif=16 quality=20 format=24 restart=32 luma=36 chroma=40 imgstride=44 memstride=48 du=52 ofs=56 mask=60
EOF
if diff -u "$OUT/abi.expected" "$OUT/abi.out" >"$OUT/logs/abi.diff" 2>&1; then
    pass "abi constants match the platform header"
else
    fail "abi constants differ (see logs/abi.diff)"
fi

# ---- 2. differential scenarios against the stock library ----------------------
# Each scenario runs twice: once against the phone's libJpgEncPipe.so, once against
# libmtkoss_jpeg.so. Both the driver's stdout and the emulated kernel's trace must match.
SCENARIOS="encode encode_yuyv encode_nv21_restart busy wrongfd badconfig closelock"

stock_ok=1
for scen in $SCENARIOS; do
    run_side "$STOCK" "$scen" "$OUT/logs/$scen.stock.log" \
        >"$OUT/logs/$scen.stock.out" 2>"$OUT/logs/$scen.stock.err"
    rc=$?
    if [ $rc -eq 3 ]; then
        skip "stock library cannot run here: $(head -1 "$OUT/logs/$scen.stock.out")"
        stock_ok=0
        break
    fi
    if [ $rc -ne 0 ]; then
        fail "stock run of $scen exited $rc (see logs/$scen.stock.err)"
        stock_ok=0
        break
    fi
done

if [ $stock_ok -eq 1 ]; then
    for scen in $SCENARIOS; do
        run_side "$OUT/libmtkoss_jpeg.so" "$scen" "$OUT/logs/$scen.open.log" \
            >"$OUT/logs/$scen.open.out" 2>"$OUT/logs/$scen.open.err"
        rc=$?
        [ $rc -eq 0 ] || { fail "open run of $scen exited $rc"; continue; }
        if diff -q "$OUT/logs/$scen.stock.out" "$OUT/logs/$scen.open.out" >/dev/null 2>&1 && \
           diff -q "$OUT/logs/$scen.stock.log" "$OUT/logs/$scen.open.log" >/dev/null 2>&1; then
            pass "differential $scen: stock and replacement identical"
        else
            fail "differential $scen: output or ioctl trace differs"
            diff -u "$OUT/logs/$scen.stock.out" "$OUT/logs/$scen.open.out" \
                >"$OUT/logs/$scen.out.diff" 2>&1
            diff -u "$OUT/logs/$scen.stock.log" "$OUT/logs/$scen.open.log" \
                >"$OUT/logs/$scen.trace.diff" 2>&1
        fi
    done

    # Timeout and stall: the emulated interrupt status changes what WAIT reports; both libraries
    # must report the same thing.
    for variant in "timeout 0" "stall 2"; do
        set -- $variant
        name=$1; intbits=$2
        for side in stock open; do
            if [ $side = stock ]; then lib=$STOCK; else lib=$OUT/libmtkoss_jpeg.so; fi
            run_side "$lib" encode "$OUT/logs/$name.$side.log" \
                -E JPEG_EMU_INT=$intbits >"$OUT/logs/$name.$side.out" 2>"$OUT/logs/$name.$side.err"
        done
        if diff -q "$OUT/logs/$name.stock.out" "$OUT/logs/$name.open.out" >/dev/null 2>&1 && \
           diff -q "$OUT/logs/$name.stock.log" "$OUT/logs/$name.open.log" >/dev/null 2>&1; then
            pass "differential $name: stock and replacement identical"
        else
            fail "differential $name: output or ioctl trace differs"
        fi
        grep -q "result=3" "$OUT/logs/$name.stock.out" 2>/dev/null \
            && pass "$name: stock saw the no-interrupt result code" \
            || true
    done
fi

# ---- 3. software codec unit tests ---------------------------------------------
# Run with the emulated kernel preloaded; the log must stay empty because these jobs carry no
# physical addresses and must never touch the node.
( cd "$OUT" && timeout 60 "$RUN32" \
    -E LD_PRELOAD="$PRELOAD" -E LD_LIBRARY_PATH="$LP" -E JPEG_EMU_LOG="$OUT/logs/sw.log" \
    "$OUT/sw_t" ) >"$OUT/logs/sw.out" 2>"$OUT/logs/sw.err"
rc=$?
if [ $rc -eq 0 ] && grep -q "sw: PASS" "$OUT/logs/sw.out"; then
    pass "software codec unit tests"
else
    fail "software codec unit tests (rc=$rc, see logs/sw.out)"
fi
if [ -s "$OUT/logs/sw.log" ]; then
    fail "software codec touched /proc/mtk_jpeg (see logs/sw.log)"
else
    pass "software codec sent no node traffic"
fi

echo
if [ $FAIL -eq 0 ]; then
    echo "jpeg: all checks that could run passed${SKIP:+ ($SKIP skipped)}"
    exit 0
fi
echo "jpeg: FAILURES present"
exit 1
