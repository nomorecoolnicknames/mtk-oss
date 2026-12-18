#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Differential test for the three thermal programs.
#
#   tests/run.sh <outdir>
#
# Builds everything first. The stock thermal binaries and the reference "no
# daemon" (nop.c) run over the same virtual device tree; the emulator records
# every open/read/write/close/access/ioctl/poll and log call. The emulator's
# answers are checked against the kernel ABI, and every stock kernel write is
# compared with the replacement: the replacement writes nothing, while the
# stock daemons write only their own PID into pid registration files.
#
# Fixtures:
#   board     the nodes the reference board's kernel creates (device template)
#   all_pid   a wider board that also creates the conditional/mutt pid files
#   noconfig  the reference board rendered from platform defaults alone, with
#             no thermal.conf in the compiled configuration directory
#
# Not exercised: SIGIO delivery. Userspace cannot fabricate siginfo_t.si_errno/
# si_code, and there is no binder activity service or modem behind rild-oem,
# so the signal handlers are covered by reading (SPEC.md sections 3.4, 4.4).
set -u
: "${RUN32:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:?usage: run.sh <outdir>}
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)

for blob in thermal thermald thermal_manager; do
    [ -f "$MTKOSS_SYSROOT/system/bin/$blob" ] || {
        echo "missing stock program: $MTKOSS_SYSROOT/system/bin/$blob"
        exit 2
    }
done
"$HERE/build.sh" "$OUT" || exit 1
NEW=$OUT/nop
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
read(ro) match=yes
open(rw) ret=fd
write(rw) ret=4
access(missing,F_OK) ret=-1
access(ro,W_OK) ret=-1
access(rw,W_OK) ret=0
ioctl(rw,unmodelled) ret=-1 errno=ENOTTY
poll(ro) ret=1 revents=DEFAULT_POLLMASK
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
    '^OPEN .* => fd$' \
    '^READ ' \
    '^WRITE ' \
    '^ACCESS .* mode=0 => ENOENT$' \
    '^ACCESS .* mode=2 => EACCES$' \
    '^ACCESS .* mode=2 => ok$' \
    '^IOCTL .* => ENOTTY$' \
    '^POLL '; do
    grep -q "$pat" "$OUT/answers.trace" || fail "emulator trace missing '$pat'"
done

# ---- configuration file and platform defaults ------------------------------
cat >"$OUT/config.nocfg.expected" <<'EOF'
#define THERMAL_CONFIG_WLAN_IFACE "wlan0"
#define THERMAL_CONFIG_CCEMNI_IFACE "ccemni0"
#define THERMAL_CONFIG_MDINFOEX_THRE "60000,62000,64000,"
EOF
if diff -u "$OUT/config.nocfg.expected" "$OUT/gen/config.nocfg.h" >"$OUT/config.nocfg.diff"; then
    echo "PASS no configuration: platform defaults are the reference phone values"
else
    fail "no configuration defaults, see $OUT/config.nocfg.diff"
fi
if diff -u "$OUT/fixture.board.txt" "$OUT/fixture.noconfig.txt" >"$OUT/noconfig.diff"; then
    echo "PASS no configuration: fixture built from platform defaults matches the reference board"
else
    fail "no configuration fixture differs from the reference board, see $OUT/noconfig.diff"
fi
TRACE_FIXTURE=$OUT/fixture.answers.noconfig.txt TRACE_OUT=$OUT/answers.noconfig.trace \
    LD_PRELOAD=$OUT/emulator.so \
    "$RUN32" "$OUT/answers_nocfg" >"$OUT/answers.noconfig.out" 2>"$OUT/answers.noconfig.err"
if diff -u "$OUT/answers.expected" "$OUT/answers.noconfig.out" >"$OUT/answers.noconfig.diff"; then
    echo "PASS no configuration: emulator answers match the reference behaviour"
else
    fail "no configuration answers, see $OUT/answers.noconfig.diff"
fi

# A copied configuration file in the compiled test directory overrides defaults.
cp "$OUT/config/thermal.conf" "$OUT/config/thermal.conf.saved"
cat >"$OUT/config/thermal.conf" <<'EOF'
wlan_iface = wlan1
ccemni_iface = ccemni2
mdinfoex_thre = 1,2,3,
EOF
"$RUN32" "$OUT/config_dump" >"$OUT/gen/config.override.h"
mv "$OUT/config/thermal.conf.saved" "$OUT/config/thermal.conf"
cat >"$OUT/config.override.expected" <<'EOF'
#define THERMAL_CONFIG_WLAN_IFACE "wlan1"
#define THERMAL_CONFIG_CCEMNI_IFACE "ccemni2"
#define THERMAL_CONFIG_MDINFOEX_THRE "1,2,3,"
EOF
if diff -u "$OUT/config.override.expected" "$OUT/gen/config.override.h" >"$OUT/config.override.diff"; then
    echo "PASS configuration: thermal.conf keys override the platform defaults"
else
    fail "configuration override, see $OUT/config.override.diff"
fi

# ---- stock-binary table extraction ----------------------------------------
if "$RUN32" "$OUT/table" >"$OUT/table.out" 2>"$OUT/table.err"; then
    if grep -Eq '^TABLE records=5 slots=7 nonempty=[1-9][0-9]*$' "$OUT/table.out"; then
        echo "PASS extractor: stock CCCI port table generated ($(cat "$OUT/table.out"))"
    else
        fail "extractor output: $(cat "$OUT/table.out")"
    fi
else
    fail "extractor table check exited non-zero"
fi

# ---- differential runs over the virtual device trees ----------------------
run_one() { # fixture blob who
    local fx=$1 blob=$2 who=$3 prog
    if [ "$who" = stock ]; then prog=$MTKOSS_SYSROOT/system/bin/$blob; else prog=$NEW; fi
    TRACE_FIXTURE=$OUT/fixture.$fx.txt TRACE_OUT=$OUT/$fx.$blob.$who.trace \
        LD_PRELOAD=$OUT/emulator.so \
        timeout 3 "$RUN32" "$prog" \
        >"$OUT/$fx.$blob.$who.stdout" 2>"$OUT/$fx.$blob.$who.stderr"
    echo "$?" >"$OUT/$fx.$blob.$who.status"
}

check_case() { # fixture blob
    local fx=$1 blob=$2 status new_status pid value bad line
    local prefix=$OUT/$fx.$blob

    status=$(cat "$prefix.stock.status")
    new_status=$(cat "$prefix.new.status")
    if [ "$new_status" != 0 ]; then
        fail "$fx/$blob: replacement exited $new_status, expected 0"
    fi
    if [ "$blob" = thermal_manager ]; then
        if [ "$status" != 255 ]; then
            fail "$fx/$blob: stock exited $status, expected 255 after failed dlopen"
        fi
    else
        if [ "$status" != 124 ]; then
            fail "$fx/$blob: stock exited $status, expected timeout (daemon loop)"
        fi
    fi

    # The replacement must not write anything to the kernel, or touch a node.
    if grep -q '^WRITE ' "$prefix.new.trace"; then
        fail "$fx/$blob: replacement wrote to the kernel"
        cat "$prefix.new.trace"
    else
        echo "PASS $fx/$blob: replacement wrote nothing to the kernel"
    fi
    if awk 'NR == FNR { rw[$0] = 1; next }
            /^(OPEN|ACCESS) / && (/=> fd$/ || /=> ok$/) {
                for (p in rw) if (index($0, p)) { found = 1 }
            }
            END { exit !found }' "$OUT/$fx.rwpaths" "$prefix.new.trace"; then
        fail "$fx/$blob: replacement touched a fixture node"
    fi

    # Every stock write must be a pid file and the value must be its own pid.
    grep '^WRITE ' "$prefix.stock.trace" >"$prefix.stock.writes" || true
    awk 'NR == FNR { rw[$0] = 1; next }
         $1 == "WRITE" && !($2 in rw) { print }' \
        "$OUT/$fx.rwpaths" "$prefix.stock.writes" >"$prefix.stock.otherwrites"
    if [ -s "$prefix.stock.otherwrites" ]; then
        fail "$fx/$blob: stock wrote something that is not a pid registration"
        cat "$prefix.stock.otherwrites"
    else
        echo "PASS $fx/$blob: stock kernel writes are only pid registrations ($(wc -l <"$prefix.stock.writes") of them)"
        sed 's/^/   /' "$prefix.stock.writes"
    fi
    if grep -q '^OPEN .* => EACCES$' "$prefix.stock.trace"; then
        fail "$fx/$blob: stock got EACCES opening a fixture node"
    fi

    if [ "$blob" != thermal_manager ]; then
        pid=$(sed -n 's/^LOG .* START+++++++++ \([0-9][0-9]*\)$/\1/p' "$prefix.stock.trace" | head -1)
        if [ -z "$pid" ]; then
            fail "$fx/$blob: no START pid in stock trace"
        elif [ ! -s "$prefix.stock.writes" ]; then
            fail "$fx/$blob: stock wrote no pid registration"
        else
            bad=0
            while IFS= read -r line; do
                value=${line##*[}
                value=${value%]}
                case $value in
                    ''|*[!0-9]*) bad=1 ;;
                    "$pid") ;;
                    *) bad=1 ;;
                esac
            done <"$prefix.stock.writes"
            if [ "$bad" = 0 ]; then
                echo "PASS $fx/$blob: wrote only its own pid $pid"
            else
                fail "$fx/$blob: wrote a value other than its own pid $pid or a non-decimal value"
            fi
        fi
    else
        if [ -s "$prefix.stock.writes" ]; then
            fail "$fx/$blob: thermal_manager wrote to the kernel before giving up"
        else
            echo "PASS $fx/$blob: wrote nothing before giving up"
        fi
        if grep -q 'libmtcloader.so' "$prefix.stock.trace"; then
            echo "PASS $fx/$blob: probes libmtcloader.so, which the image does not have"
        else
            fail "$fx/$blob: no attempt to load libmtcloader.so in the trace"
        fi
    fi
}

for fx in board all_pid noconfig; do
    awk -F '\t' '$1 == "rw" { print $2 }' "$OUT/fixture.$fx.txt" >"$OUT/$fx.rwpaths"
    if [ ! -s "$OUT/$fx.rwpaths" ]; then
        fail "$fx: no writable nodes in fixture"
    fi
    for blob in thermal thermald thermal_manager; do
        for who in stock new; do
            run_one "$fx" "$blob" "$who"
        done
        check_case "$fx" "$blob"
    done
done

# The device fixture must exercise the pid writes that exist on this board,
# and the wider fixture must exercise the remaining paths.
if ! grep -q '^WRITE ' "$OUT/board.thermal.stock.trace"; then
    fail "board/thermal: no pid registration written on the reference board"
fi
if ! grep -q '^WRITE ' "$OUT/board.thermald.stock.trace"; then
    fail "board/thermald: no pid registration written on the reference board"
fi
if [ "$(wc -l <"$OUT/all_pid.thermal.stock.writes")" -lt 2 ]; then
    fail "all_pid/thermal: expected the wider fixture to exercise more pid nodes"
fi

if [ "$FAIL" = 0 ]; then
    echo "RESULT: PASS"
else
    echo "RESULT: FAIL"
fi
exit "$FAIL"
