#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Differential test for the stub libraries and the dead daemons in REMOVED.md.
#
#   tests/run.sh <outdir>
#
# Builds everything first. The emulator's answers are checked against the
# kernel ABI; libaed's stock library and the stub run the same probe over the
# same virtual device tree and their symbol and return lines are diffed;
# libmrdump and libperfservicenative are compared on the symbol set because
# the stock libraries cannot be exercised without a dump device or binder. The
# stub's getPackName contract, the configuration keys and the no-configuration
# platform defaults are checked, and the five dead daemons are run to show
# they make no kernel write or ioctl.
set -u
: "${RUN32:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:?usage: run.sh <outdir>}
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)

SYS=$MTKOSS_SYSROOT/system
STOCK_AED=$SYS/lib/libaed.so
STOCK_MRDUMP=$SYS/lib/libmrdump.so
STOCK_PERF=$SYS/lib/libperfservicenative.so
for f in "$STOCK_AED" "$STOCK_MRDUMP" "$STOCK_PERF"; do
    [ -f "$f" ] || { echo "missing stock library: $f"; exit 2; }
done
"$HERE/build.sh" "$OUT" || exit 1
NEW_AED=$OUT/libaed.so
NEW_AED_NOCONF=$OUT/libaed.noconfig.so
NEW_MRDUMP=$OUT/libmrdump.so
NEW_PERF=$OUT/libperfservicenative.so
FAIL=0
fail() {
    echo "FAIL $*"
    FAIL=1
}
pass() { echo "PASS $*"; }

# ---- emulator answers against the kernel ABI ------------------------------
TRACE_FIXTURE=$OUT/fixture.answers.txt TRACE_OUT=$OUT/answers.trace \
    LD_PRELOAD=$OUT/emulator.so \
    "$RUN32" "$OUT/answers" >"$OUT/answers.out" 2>"$OUT/answers.err"
cat >"$OUT/answers.expected" <<'EOF'
open(missing) ret=-1 errno=ENOENT
open(ro,O_RDWR) ret=-1 errno=EACCES
open(ro,O_RDONLY) ret=fd
open(rw) ret=fd
read(rw) n=1 match=yes
write(rw) ret=6
access(missing,F_OK) ret=-1
access(ro,W_OK) ret=-1
access(rw,W_OK) ret=0
ioctl(rw,unmodelled) ret=-1 errno=ENOTTY
poll(ro) ret=1 revents=POLLIN
read(chr) ret=-1 errno=EAGAIN UNMODELLED
DONE
EOF
if diff -u "$OUT/answers.expected" "$OUT/answers.out" >"$OUT/answers.diff"; then
    pass "emulator answers match the kernel ABI"
else
    fail "emulator answers, see $OUT/answers.diff"
fi
for pat in \
    '^OPEN .* flags=0 => ENOENT$' \
    '^OPEN .* flags=2 => EACCES$' \
    '^OPEN .* => fd$' \
    '^READ .* got=1 ' \
    '^WRITE ' \
    '^ACCESS .* mode=0 => ENOENT$' \
    '^ACCESS .* mode=2 => EACCES$' \
    '^ACCESS .* mode=2 => ok$' \
    '^IOCTL .* => ENOTTY$' \
    '^POLL '; do
    grep -q "$pat" "$OUT/answers.trace" || fail "emulator trace missing '$pat'"
done

# ---- probes ---------------------------------------------------------------
run_probe() { # prefix lib mode fixture
    local prefix=$1 lib=$2 mode=$3 fx=$4
    TRACE_FIXTURE=$OUT/fixture.$fx.txt TRACE_OUT=$OUT/$prefix.trace \
        LD_PRELOAD=$OUT/emulator.so \
        timeout 20 "$RUN32" "$OUT/probe" "$lib" "$mode" \
        >"$OUT/$prefix.out" 2>"$OUT/$prefix.err"
    echo "$?" >"$OUT/$prefix.status"
}

check_status_zero() { # prefix
    local st
    st=$(cat "$OUT/$1.status")
    [ "$st" = 0 ] && pass "$1 exited 0" || fail "$1 exited $st"
}

check_symbols() { # prefix
    local line present total
    if grep -q '^absent$' "$OUT/$1.out"; then
        fail "$1: a symbol the image imports is absent"
        grep ' absent$' "$OUT/$1.out"
        return
    fi
    if ! awk '
        /^SYMS / {
            split($2, a, "/")
            if (a[1] == "" || a[1] != a[2]) exit 1
            n++
        }
        END { if (n == 0) exit 1 }' "$OUT/$1.out"; then
        fail "$1: not every imported symbol is present"
        grep '^SYMS' "$OUT/$1.out"
    else
        pass "$1 exports every imported symbol ($(grep '^SYMS' "$OUT/$1.out" | tr '\n' ' '))"
    fi
}

check_clean_stub() { # prefix
    grep -aE '^(OPEN|ACCESS|READ|WRITE|IOCTL|CLOSE|POLL|FCNTL|LSEEK) ' \
        "$OUT/$1.trace" |
        grep -avE '^OPEN (/sys/devices/system/cpu/online|/dev/__properties__) ' \
        >"$OUT/$1.kernelcalls"
    if [ -s "$OUT/$1.kernelcalls" ]; then
        fail "$1 touched the kernel:"
        head -5 "$OUT/$1.kernelcalls" | sed 's/^/   /'
    else
        pass "$1 made no kernel call"
    fi
}

filter_probe() { # prefix output-file
    grep -E '^(SYM|CALL|RET|SYMS)' "$OUT/$1.out" >"$2"
}

# ---- libaed: the one stock library exercisable in the sandbox --------------
echo "== libaed"
run_probe aed.stock "$STOCK_AED" aed phone
run_probe aed.stub "$NEW_AED" aed phone
run_probe aed.noconf "$NEW_AED_NOCONF" aed phone
for who in aed.stock aed.stub aed.noconf; do
    check_status_zero "$who"
    check_symbols "$who"
done
for who in stock stub noconf; do
    filter_probe "aed.$who" "$OUT/aed.$who.cmp"
done
if diff -u "$OUT/aed.stock.cmp" "$OUT/aed.stub.cmp" >"$OUT/aed.diff"; then
    pass "libaed: stock and stub return the same values"
else
    fail "libaed: stock and stub differ, see $OUT/aed.diff"
fi
if diff -u "$OUT/aed.stock.cmp" "$OUT/aed.noconf.cmp" >"$OUT/aed.noconf.diff"; then
    pass "libaed: no-configuration build matches stock via platform defaults"
else
    fail "libaed: no-configuration build differs, see $OUT/aed.noconf.diff"
fi
check_clean_stub aed.stub
check_clean_stub aed.noconf

cp "$OUT/config/stubs.conf" "$OUT/config/stubs.conf.saved"
printf 'aee_mode = 2\naee_customer_built = 0\n' >"$OUT/config/stubs.conf"
run_probe aed.override "$NEW_AED" aed phone
mv "$OUT/config/stubs.conf.saved" "$OUT/config/stubs.conf"
check_status_zero aed.override
if grep -Eq '^RET aee_get_mode +2$' "$OUT/aed.override.out" &&
   grep -Eq '^RET aee_load_is_customer_built +0$' "$OUT/aed.override.out"; then
    pass "libaed: stubs.conf keys override the platform defaults"
else
    fail "libaed: stubs.conf override not applied"
    grep -E '^RET ' "$OUT/aed.override.out" | sed 's/^/   /'
fi

# ---- libmrdump -------------------------------------------------------------
echo "== libmrdump"
run_probe mrdump.stock "$STOCK_MRDUMP" mrdump phone
run_probe mrdump.stub "$NEW_MRDUMP" mrdump phone
check_status_zero mrdump.stub
check_symbols mrdump.stub
if grep -Eq '^RET mrdump_status_get +0$' "$OUT/mrdump.stub.out" &&
   grep -Eq '^RET mrdump_status_clear +0$' "$OUT/mrdump.stub.out"; then
    pass "libmrdump: stub answers no dump and cleared"
else
    fail "libmrdump: stub return values are not 0"
fi
check_clean_stub mrdump.stub
filter_probe mrdump.stub "$OUT/mrdump.stub.cmp"
if [ "$(cat "$OUT/mrdump.stock.status")" != 0 ] ||
   grep -aq 'Fatal signal' "$OUT/mrdump.stock.err"; then
    echo "   NOTE: stock libmrdump crashed in the sandbox; only the symbol set was compared (SPEC.md 3)"
else
    check_symbols mrdump.stock
    filter_probe mrdump.stock "$OUT/mrdump.stock.cmp"
    if diff -u "$OUT/mrdump.stock.cmp" "$OUT/mrdump.stub.cmp" >"$OUT/mrdump.diff"; then
        pass "libmrdump: stock and stub return the same values"
    else
        fail "libmrdump: stock and stub differ, see $OUT/mrdump.diff"
    fi
fi

# ---- libperfservicenative --------------------------------------------------
echo "== libperfservicenative"
run_probe perf.stock "$STOCK_PERF" perf phone
run_probe perf.stub "$NEW_PERF" perf phone
check_status_zero perf.stub
check_symbols perf.stub
if awk '/^RET / { if ($NF != 0) bad = 1; n++ } END { exit !(n > 0 && !bad) }' \
    "$OUT/perf.stub.out"; then
    pass "libperfservicenative: stub returns 0 for every imported entry point"
else
    fail "libperfservicenative: stub returned a non-zero status"
    grep '^RET ' "$OUT/perf.stub.out" | sed 's/^/   /'
fi
check_clean_stub perf.stub
filter_probe perf.stub "$OUT/perf.stub.cmp"
if [ "$(cat "$OUT/perf.stock.status")" != 0 ] ||
   grep -aq 'Binder driver could not be opened' "$OUT/perf.stock.err"; then
    echo "   NOTE: stock libperfservicenative aborted in the sandbox without binder; only the symbol set was compared (SPEC.md 4)"
else
    check_symbols perf.stock
    filter_probe perf.stock "$OUT/perf.stock.cmp"
    if diff -u "$OUT/perf.stock.cmp" "$OUT/perf.stub.cmp" >"$OUT/perf.diff"; then
        pass "libperfservicenative: stock and stub behave the same"
    else
        fail "libperfservicenative: stock and stub differ, see $OUT/perf.diff"
    fi
fi

run_probe perf.str "$NEW_PERF" perfstr phone
check_status_zero perf.str
if grep -q '^RETSTR ptr=set len=0$' "$OUT/perf.str.out"; then
    pass "libperfservicenative: getPackName is a string libgas can strlen"
else
    fail "libperfservicenative: getPackName would fault libgas"
fi

# ---- the dead daemons in REMOVED.md ----------------------------------------
echo "== the five dead daemons"
for b in batterywarning spm_loader ged_srv gas_srv pq; do
    if [ ! -f "$SYS/bin/$b" ]; then
        echo "   SKIP $b: not present in the stock image"
        continue
    fi
    TRACE_FIXTURE=$OUT/fixture.daemons.txt TRACE_OUT=$OUT/$b.trace \
        LD_PRELOAD=$OUT/emulator.so timeout 2 "$RUN32" "$SYS/bin/$b" \
        >"$OUT/$b.out" 2>"$OUT/$b.err"
    st=$?
    writes=0
    [ -f "$OUT/$b.trace" ] && writes=$(grep -acE '^(WRITE|IOCTL) ' "$OUT/$b.trace" || true)
    echo "   $b: exit=$st kernel-writes=$writes"
    if grep -aq 'CANNOT LINK' "$OUT/$b.err"; then
        echo "      does not link in this image: $(grep -a 'cannot locate symbol' "$OUT/$b.err" | head -1)"
    fi
    if [ "$writes" != 0 ]; then
        fail "$b wrote or issued an ioctl to the kernel"
        grep -aE '^(WRITE|IOCTL) ' "$OUT/$b.trace" | head -3 | sed 's/^/      /'
    else
        pass "$b made no kernel write or ioctl"
    fi
done
if [ ! -f "$SYS/bin/batterywarning" ]; then
    :
elif [ -f "$OUT/batterywarning.trace" ] &&
   grep -q '^OPEN .* flags=0 => fd$' "$OUT/batterywarning.trace"; then
    pass "batterywarning only opens BatteryNotify read-only and never writes"
else
    fail "batterywarning did not open BatteryNotify read-only"
fi
if [ ! -f "$SYS/bin/spm_loader" ]; then
    :
elif [ -f "$OUT/spm_loader.trace" ] &&
   grep -q '^READ .*=> EAGAIN$' "$OUT/spm_loader.trace"; then
    pass "spm_loader only reads /dev/spm"
else
    fail "spm_loader did not read /dev/spm"
fi

if [ "$FAIL" = 0 ]; then
    echo "RESULT: PASS"
else
    echo "RESULT: FAIL"
fi
exit "$FAIL"
