#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Differential test for the sensors HAL.
#
#   tests/run.sh <outdir>
#
# Builds everything first. The stock sensors module and the replacement run
# the same harness over the same virtual device tree and input event stream;
# every emitted sensor event, return value, sysfs write and consumed input
# byte is compared. The emulator's answers are checked against the kernel ABI.
#
# Cases (scenario, settle ms after enable, poll count, poll calls):
#   still      400 16 2   still phone: later samples carry no ABS axes
#   oneaxis    400 16 2   one axis changes, two are cached
#   moving     400 16 2   every axis changes
#   burst      400  8 2   six queued samples with count 8 must not block
#   gate         0  1 1   poll immediately after enable: 350 ms window
#   phonetree  400 16 2   the whole sensor stack (m_acc_misc plus hwmsen)
#   reenable   400  1 2   off and on between two samples of a still phone
#
# Log text and the stock module's probes of unbuilt sensors are not compared:
# the replacement deliberately does not probe those interfaces (SPEC.md
# "Deliberate differences").
set -u
: "${RUN32:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
OUT=${1:?usage: run.sh <outdir>}
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)

STOCK=$MTKOSS_SYSROOT/system/lib/hw/sensors.$MTKOSS_PLATFORM.so
[ -f "$STOCK" ] || {
    echo "missing stock module: $STOCK"
    exit 2
}
"$HERE/build.sh" "$OUT" || exit 1
NEW=$OUT/sensors.$MTKOSS_PLATFORM.so
NEW_NOCONF=$OUT/sensors.$MTKOSS_PLATFORM.noconfig.so
FAIL=0
fail() {
    echo "FAIL $*"
    FAIL=1
}

# ---- emulator answers against the kernel ABI ------------------------------
TRACE_FIXTURE=$OUT/fixture.answers.txt TRACE_OUT=$OUT/answers.trace \
    LD_PRELOAD=$OUT/emulator.so \
    "$RUN32" "$OUT/answers" >"$OUT/answers.out" 2>"$OUT/answers.err"
cat >"$OUT/answers.expected" <<'EOF'
open(missing) ret=-1 errno=ENOENT
open(ro,O_RDWR) ret=-1 errno=EACCES
open(ro,O_RDONLY) ret=fd
read(ro) n=1 match=yes
open(rw) ret=fd
write(rw) ret=6
access(missing,F_OK) ret=-1
access(ro,W_OK) ret=-1
access(rw,W_OK) ret=0
ioctl(rw,unmodelled) ret=-1 errno=ENOTTY
poll(ro) ret=1 revents=POLLIN
poll(ev,ready) ret=1 revents=POLLIN
read(ev) n=112
poll(ev,empty) ret=0
read(chr) ret=-1 errno=EAGAIN UNMODELLED
DONE
EOF
if diff -u "$OUT/answers.expected" "$OUT/answers.out" >"$OUT/answers.diff"; then
    echo "PASS emulator: answers match the kernel ABI"
else
    fail "emulator answers, see $OUT/answers.diff"
fi
for pat in \
    '^OPEN .* flags=2 => ENOENT$' \
    '^OPEN .* flags=2 => EACCES$' \
    '^OPEN .* => fd' \
    '^WRITE ' \
    '^ACCESS .* mode=0 => ENOENT$' \
    '^ACCESS .* mode=2 => EACCES$' \
    '^ACCESS .* mode=2 => ok$' \
    '^IOCTL .* => ENOTTY$' \
    '^POLL '; do
    grep -q "$pat" "$OUT/answers.trace" || fail "emulator trace missing '$pat'"
done

EVENT_PATH=$(awk -F '\t' '$1 == "ev" { print $2; exit }' "$OUT/fixture.still.txt")
[ -n "$EVENT_PATH" ] || fail "no evdev path in fixture.still.txt"

run_one() { # case scenario activate delay_us settle count polls
    local case=$1 sc=$2 act=$3 delay=$4 settle=$5 count=$6 polls=$7 who so rc
    for who in stock new; do
        if [ "$who" = stock ]; then so=$STOCK; else so=$NEW; fi
        PROBE_ALARM=2 \
            TRACE_FIXTURE=$OUT/fixture.$sc.txt TRACE_OUT=$OUT/$case.$who.trace \
            LD_PRELOAD=$OUT/emulator.so \
            timeout 20 "$RUN32" "$OUT/harness" "$so" "$act" "$delay" "$settle" \
            "$count" "$polls" \
            >"$OUT/$case.$who.stdout" 2>"$OUT/$case.$who.stderr"
        rc=$?
        echo "ran $case/$who: exit=$rc trace=$(wc -l <"$OUT/$case.$who.trace")"
        if [ "$rc" -ne 0 ] && [ "$rc" -ne 142 ]; then
            fail "$case/$who exited $rc"
        fi
    done
}

check() { # case [strict]
    local case=$1 who
    for who in stock new; do
        grep '^EVENT' "$OUT/$case.$who.stdout" |
            sed 's/^EVENT [0-9]* [0-9]* //' >"$OUT/$case.$who.events"
    done
    if diff -u "$OUT/$case.stock.events" "$OUT/$case.new.events" >"$OUT/$case.events.diff"; then
        echo "PASS $case: $(wc -l <"$OUT/$case.new.events") events identical"
    else
        fail "$case: events differ, see $OUT/$case.events.diff"
    fi
    if [ "${2:-}" = strict ]; then
        if diff -u "$OUT/$case.stock.stdout" "$OUT/$case.new.stdout" \
            >"$OUT/$case.stdout.diff"; then
            echo "PASS $case: return values identical"
        else
            fail "$case: return values differ, see $OUT/$case.stdout.diff"
        fi
    fi
    for who in stock new; do
        grep '^WRITE ' "$OUT/$case.$who.trace" >"$OUT/$case.$who.writes"
    done
    if diff -u "$OUT/$case.stock.writes" "$OUT/$case.new.writes" \
        >"$OUT/$case.writes.diff"; then
        echo "PASS $case: kernel writes identical"
    else
        fail "$case: kernel writes differ, see $OUT/$case.writes.diff"
    fi
    for who in stock new; do
        awk -v p="$EVENT_PATH" '$1 == "READ" && $2 == p { print $0 }' \
            "$OUT/$case.$who.trace" |
            sed 's/.*got=[0-9]* //' | tr -d '\n' >"$OUT/$case.$who.consumed"
    done
    if cmp -s "$OUT/$case.stock.consumed" "$OUT/$case.new.consumed"; then
        echo "PASS $case: same $(($(wc -c <"$OUT/$case.new.consumed") / 2)) input bytes consumed"
    else
        fail "$case: input stream consumed differently"
    fi
}

run_one still still 1 10000 400 16 2
run_one oneaxis oneaxis 1 10000 400 16 2
run_one moving moving 1 10000 400 16 2
run_one burst burst 1 10000 400 8 2
run_one gate gate 1 10000 0 1 1
run_one phonetree phonetree 1 10000 400 16 2
check phonetree strict

export PROBE_REENABLE=1
run_one reenable lying 1 10000 400 1 2
unset PROBE_REENABLE

check still strict

# ---- no configuration file at all -----------------------------------------
# The module compiled with an empty config directory must match the stock
# module on the reference phone world: the platform defaults are the CT07
# values (CONFIG.md).
[ -f "$OUT/config/sensors.conf" ] || fail "device sensors.conf not installed"
[ ! -e "$OUT/no-config/sensors.conf" ] || fail "no-config directory is not empty"
PROBE_ALARM=2 TRACE_FIXTURE=$OUT/fixture.still.txt TRACE_OUT=$OUT/noconf.new.trace \
    LD_PRELOAD=$OUT/emulator.so \
    timeout 20 "$RUN32" "$OUT/harness" "$NEW_NOCONF" 1 10000 400 16 2 \
    >"$OUT/noconf.new.stdout" 2>"$OUT/noconf.new.stderr"
rc=$?
echo "ran noconf/new: exit=$rc trace=$(wc -l <"$OUT/noconf.new.trace")"
if [ "$rc" -ne 0 ] && [ "$rc" -ne 142 ]; then
    fail "noconf/new exited $rc"
fi
grep '^EVENT' "$OUT/noconf.new.stdout" |
    sed 's/^EVENT [0-9]* [0-9]* //' >"$OUT/noconf.new.events"
if diff -u "$OUT/still.stock.events" "$OUT/noconf.new.events" >"$OUT/noconf.events.diff"; then
    echo "PASS noconf: events identical to stock with platform defaults"
else
    fail "noconf: events differ from stock, see $OUT/noconf.events.diff"
fi
if diff -u "$OUT/still.stock.stdout" "$OUT/noconf.new.stdout" >"$OUT/noconf.stdout.diff"; then
    echo "PASS noconf: return values identical to stock with platform defaults"
else
    fail "noconf: return values differ from stock, see $OUT/noconf.stdout.diff"
fi
grep '^WRITE ' "$OUT/noconf.new.trace" >"$OUT/noconf.new.writes"
if diff -u "$OUT/still.stock.writes" "$OUT/noconf.new.writes" >"$OUT/noconf.writes.diff"; then
    echo "PASS noconf: kernel writes identical to stock"
else
    fail "noconf: kernel writes differ from stock, see $OUT/noconf.writes.diff"
fi
awk -v p="$EVENT_PATH" '$1 == "READ" && $2 == p { print $0 }' "$OUT/noconf.new.trace" |
    sed 's/.*got=[0-9]* //' | tr -d '\n' >"$OUT/noconf.new.consumed"
if cmp -s "$OUT/still.stock.consumed" "$OUT/noconf.new.consumed"; then
    echo "PASS noconf: same input stream consumed"
else
    fail "noconf: input stream consumed differently"
fi

check oneaxis strict
check moving strict
check burst strict
check gate strict

for who in stock new; do
    grep -E '^(POLL|REENABLE|EVENT)' "$OUT/reenable.$who.stdout" |
        sed 's/ ts=[0-9]*//' >"$OUT/reenable.$who.cmp"
done
if [ "$(grep -c '^EVENT' "$OUT/reenable.stock.cmp")" = 2 ] &&
   diff -u "$OUT/reenable.stock.cmp" "$OUT/reenable.new.cmp"; then
    echo "PASS reenable: two events identical"
else
    fail "reenable"
fi

# ---- device API 1.1+ entries: batch, flush, setDelay edge paths -------------
# One fixed call matrix in the accelerometer world; returned values and kernel
# writes are compared. The expected stock behaviour is SPEC.md §3.
for who in stock new; do
    if [ "$who" = stock ]; then so=$STOCK; else so=$NEW; fi
    TRACE_FIXTURE=$OUT/fixture.still.txt TRACE_OUT=$OUT/batchflush.$who.trace \
        LD_PRELOAD=$OUT/emulator.so \
        timeout 20 "$RUN32" "$OUT/batchprobe" "$so" \
        >"$OUT/batchflush.$who.stdout" 2>"$OUT/batchflush.$who.stderr"
    rc=$?
    echo "ran batchflush/$who: exit=$rc"
    if [ "$rc" -ne 0 ]; then
        fail "batchflush/$who exited $rc"
    fi
    grep '^WRITE ' "$OUT/batchflush.$who.trace" >"$OUT/batchflush.$who.writes"
done
if diff -u "$OUT/batchflush.stock.stdout" "$OUT/batchflush.new.stdout" \
    >"$OUT/batchflush.stdout.diff"; then
    echo "PASS batchflush: $(wc -l <"$OUT/batchflush.new.stdout") call results identical"
else
    fail "batchflush: call results differ, see $OUT/batchflush.stdout.diff"
fi
if diff -u "$OUT/batchflush.stock.writes" "$OUT/batchflush.new.writes" \
    >"$OUT/batchflush.writes.diff"; then
    echo "PASS batchflush: $(wc -l <"$OUT/batchflush.new.writes") kernel writes identical"
else
    fail "batchflush: kernel writes differ, see $OUT/batchflush.writes.diff"
fi

for who in stock new; do
    if [ -s "$OUT/gate.$who.events" ]; then
        fail "gate/$who: events emitted inside the 350 ms window"
    fi
done
if [ "$(grep -c '^WRITE ' "$OUT/still.new.trace")" -ge 2 ]; then
    echo "PASS still: replacement wrote the control attributes"
else
    fail "still: control attribute writes missing"
fi

if [ "$FAIL" = 0 ]; then
    echo "RESULT: PASS"
else
    echo "RESULT: FAIL"
fi
exit "$FAIL"
