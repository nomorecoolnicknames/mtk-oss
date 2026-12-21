#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Differential test for the RIL replacement.
#   tests/run.sh <outdir>
# Builds everything, runs the stock RIL and the replacement through the same
# libril/rild stand-in and scripted modem, compares AT traffic, solicited and
# unsolicited responses, the tokenizer and the export contract, and checks the
# emulated kernel's answers.  Exit status 0 only if everything matches.
set -u
ulimit -c 0 2>/dev/null || true
export PYTHONDONTWRITEBYTECODE=1
: "${RUN32:?source tools/emu/env.sh first}"
: "${ARMCC:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
: "${MTKOSS_DEVICE:=ctyon-ct07}"
HERE=$(cd "$(dirname "$0")" && pwd)
COMP=$(cd "$HERE/.." && pwd)
REPO=$(cd "$COMP/../.." && pwd)
DEV=$REPO/devices/$MTKOSS_DEVICE/ril
OUT=${1:?usage: run.sh <outdir>}
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
PROPS=$DEV/props.txt

[ -f "$MTKOSS_SYSROOT/system/lib/mtk-ril.so" ] || {
    echo "missing stock RIL: $MTKOSS_SYSROOT/system/lib/mtk-ril.so"
    exit 2
}
[ -f "$MTKOSS_SYSROOT/system/lib/librilmtk.so" ] || {
    echo "missing stock libril: $MTKOSS_SYSROOT/system/lib/librilmtk.so"
    exit 2
}
FAIL=0
fail() {
    echo "FAIL $*"
    FAIL=1
}

echo "== build"
"$HERE/build.sh" "$OUT" || exit 1
"$HERE/mkroot.sh" "$OUT" || exit 1
ROOT=$OUT/sysroot
[ -f "$OUT/config/ril.conf" ] || fail "device ril.conf is not installed in $OUT/config"
[ ! -e "$OUT/no-config/ril.conf" ] || fail "the no-config directory contains a configuration file"

# ---- emulated kernel answers against the platform ABI ---------------------
RIL_EMU_PROPS=$PROPS RIL_EMU_CHAN_LOG=$OUT/answers.trace \
    LD_PRELOAD=$OUT/librilshim.so \
    "$RUN32" -L "$ROOT" "$OUT/answers" >"$OUT/answers.out" 2>"$OUT/answers.err"
cat >"$OUT/answers.expected" <<'EXPECTED'
version "3"
boot "md1:3/0/0 | md2:n/a | md3:n/a | md4:n/a | md5:n/a"
md_en "E-D-D-D-D (1->5)"
debug "0"
kcfg_setting ""
mdsys_dump ""
missing_sysfs ret=-1 errno=ENOENT
missing_dev ret=-1 errno=ENOENT
prop_known rc=1 "1"
prop_padding rc=1 "1" after=58
prop_default rc=8 "fallback"
prop_set rc=0 "yes"
binder_open=fd
binder_version rc=0 version=8
peercred rc=0 uid=1001 gid=1001
pwuid "radio"
ccmni_name "ccmni%d"
ccmni_ioctls 8913 8914 8916 8933 up=0001
ccmni_ifreq size=32 data_off=16 in6_size=24 in6_prefix_off=16 in6_index_off=20
DONE
EXPECTED
if diff -u "$OUT/answers.expected" "$OUT/answers.out" >"$OUT/answers.diff"; then
    echo "PASS emulator: answers match the kernel ABI"
else
    fail "emulator answers, see $OUT/answers.diff"
fi

echo "== exports the rest of the tree needs from mtk-ril.so"
"$HERE/check-exports.sh" "$OUT/libril_new.so" "$OUT" >"$OUT/exports.log" 2>&1 || fail "exports check"
head -5 "$OUT/exports.log"

echo "== librilmtk compatibility symbols (ril_librilmtk_compat.c)"
# The device libril links five symbols from the closed librilmtk.so; the
# replacement exports them itself.  Each subtest runs against the stock
# librilmtk.so and against the replacement and the COMPAT lines are diffed.
# The stock library only ever ran inside rild with the proxy machinery
# initialised; where it crashes or hangs standalone the difference is
# documented in NOTES.md instead of failing the run.
for sub in qproxy qchan startproxys proxytimer enqueue; do
    for who in stock replacement; do
        if [ "$who" = stock ]; then
            lib=/system/lib/librilmtk.so
        else
            lib=/system/lib/libril_new.so
        fi
        # LD_PRELOAD=librilshim.so supplies the log/property symbols the
        # replacement leaves undefined (same arrangement as the rild6 runs);
        # without RIL_EMU_CHAN_LOG the shim writes no trace, so stdout stays
        # pure COMPAT lines.
        timeout 20 "$RUN32" -L "$ROOT" -E LD_PRELOAD=librilshim.so \
            "$OUT/rilcompat" "$lib" "$sub" \
            >"$OUT/compat-$sub-$who.log" 2>&1
        echo "$?" >"$OUT/compat-$sub-$who.rc"
    done
    src=$(cat "$OUT/compat-$sub-stock.rc")
    rrc=$(cat "$OUT/compat-$sub-replacement.rc")
    if [ "$rrc" != 0 ]; then
        fail "compat $sub: replacement exited $rrc, see $OUT/compat-$sub-replacement.log"
    elif [ "$src" != 0 ]; then
        echo "note  compat $sub: stock librilmtk standalone exited $src (documented difference, NOTES.md)"
    elif diff -u "$OUT/compat-$sub-stock.log" "$OUT/compat-$sub-replacement.log" \
        >"$OUT/compat-$sub.diff"; then
        echo "PASS  compat $sub: $(grep -m1 '^COMPAT' "$OUT/compat-$sub-stock.log")"
    else
        fail "compat $sub differs, see $OUT/compat-$sub.diff"
    fi
done

run_one() { # $1 = guest library path, $2 = transcript, $3 = shim trace
    rm -rf "$OUT/sockets"
    mkdir -p "$OUT/sockets"
    rm -f "$3" "$2"
    "$RUN32" -L "$ROOT" \
        -E LD_PRELOAD=librilshim.so \
        -E RIL_EMU_CHAN_LOG="$3" \
        -E RIL_EMU_PROPS="$PROPS" \
        "$OUT/rild6" "$1" "$HERE/scripts/modem.at" \
        "$HERE/scripts/cases.txt" "$2" "$OUT/sockets" >/dev/null 2>&1 || true
    if [ ! -s "$2" ]; then
        fail "$2 is empty - the run produced no transcript"
    fi
}

echo "== stock RIL"
run_one /system/lib/mtk-ril.so "$OUT/stock.log" "$OUT/stock-shim.log"
echo "== replacement"
run_one /system/lib/libril_new.so "$OUT/replacement.log" "$OUT/replacement-shim.log"

echo "== replacement without any configuration file (platform defaults)"
run_one /system/lib/libril_new.noconfig.so "$OUT/noconfig.log" "$OUT/noconfig-shim.log"

if grep -qE '^(CRASH|FATAL)' "$OUT/stock.log" "$OUT/replacement.log" "$OUT/noconfig.log"; then
    fail "a RIL run ended with CRASH/FATAL"
fi

echo "== AT layer: tokenizer"
"$RUN32" -L "$ROOT" -E LD_PRELOAD=librilshim.so -E RIL_EMU_PROPS="$PROPS" \
    "$OUT/atdiff" /system/lib/mtk-ril.so stock >"$OUT/atdiff-stock.log" 2>&1 || true
"$RUN32" -L "$ROOT" -E LD_PRELOAD=librilshim.so -E RIL_EMU_PROPS="$PROPS" \
    "$OUT/atdiff" /system/lib/libril_new.so replacement \
    >"$OUT/atdiff-replacement.log" 2>&1 || true
for f in atdiff-stock.log atdiff-replacement.log; do
    [ -s "$OUT/$f" ] || fail "$f is empty"
done
sed -n '1,/^== channel/p' "$OUT/atdiff-stock.log" | grep -v '^== channel' \
    >"$OUT/atdiff-tok-stock.log"
sed -n '1,/^== channel/p' "$OUT/atdiff-replacement.log" | grep -v '^== channel' \
    >"$OUT/atdiff-tok-replacement.log"
if diff -u "$OUT/atdiff-tok-stock.log" "$OUT/atdiff-tok-replacement.log" \
    >"$OUT/atdiff-diff.log"; then
    echo "tokenizer: no difference ($(grep -c '^TOK  ' "$OUT/atdiff-tok-stock.log") lines)" \
        >>"$OUT/atdiff-diff.log"
else
    fail "tokenizer differs, see $OUT/atdiff-diff.log"
fi

echo "== difference (AT traffic per channel, solicited responses, unsolicited set)"
if python3 "$HERE/compare.py" "$OUT/stock.log" "$OUT/replacement.log" "$OUT" \
    >"$OUT/compare.log" 2>&1; then
    echo "no difference" >>"$OUT/compare.log"
else
    cat "$OUT/compare.log"
    fail "normalized RIL streams differ"
fi
cp "$OUT/compare.log" "$OUT/diff.log"

echo "== no configuration file: platform defaults against stock"
mkdir -p "$OUT/noconfig-compare"
if python3 "$HERE/compare.py" "$OUT/stock.log" "$OUT/noconfig.log" "$OUT/noconfig-compare" \
    >"$OUT/noconfig-compare.log" 2>&1; then
    echo "no difference" >>"$OUT/noconfig-compare.log"
    echo "PASS no configuration: platform defaults are the reference phone's behaviour"
else
    cat "$OUT/noconfig-compare.log"
    fail "replacement without configuration differs from stock, see $OUT/noconfig-compare.log"
fi

for who in stock replacement noconfig; do
    n=$(grep -c '^SHIM open /dev/radio/' "$OUT/$who-shim.log" || true)
    if [ "$n" -ge 12 ]; then
        echo "PASS $who: $n multiplexer channel nodes redirected to the modem ptys"
    else
        fail "$who: only $n multiplexer channel nodes were opened"
    fi
    grep -q '^SHIM open /dev/binder -> /dev/zero' "$OUT/$who-shim.log" ||
        fail "$who: binder device was not served"
done
grep -q '^SHIM open /sys/kernel/ccci/version -> .* (ccci sysfs fixture)$' \
    "$OUT/stock-shim.log" || fail "stock RIL did not read /sys/kernel/ccci/version"

wc -l "$OUT/atdiff-stock.log" "$OUT/atdiff-replacement.log" "$OUT/atdiff-diff.log"
wc -l "$OUT/stock.log" "$OUT/replacement.log" "$OUT/diff.log"
echo
echo "AT lines the fake modem saw, stock:       $(grep -c ' AT ' "$OUT/stock.log" || true)"
echo "AT lines the fake modem saw, replacement: $(grep -c ' AT ' "$OUT/replacement.log" || true)"
echo "requests answered, stock:        $(grep -c 'RESP solicit' "$OUT/stock.log" || true)"
echo "requests answered, replacement:  $(grep -c 'RESP solicit' "$OUT/replacement.log" || true)"
if [ "$FAIL" != 0 ]; then
    echo
    echo "RESULT: FAIL"
    exit 1
fi
echo "RESULT: PASS"
