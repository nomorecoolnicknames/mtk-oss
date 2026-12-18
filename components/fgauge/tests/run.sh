#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Differential test for the fuel-gauge pair.
#
#   tests/run.sh <outdir>
#
# Builds everything first.  The stock library (driven through the same
# dlopen + libfgauge_setup call the stock daemon makes), the stock daemon and
# the replacement daemon run over the same emulated kernel: /dev/kmsg exists
# writable and NETLINK_FGD (protocol 26) has no handler.  The test checks the
# kernel answers against the kernel source and compares the kernel-visible
# effects with the replacement's (none).  Exit status 0 only if every check
# passes.
set -u
: "${RUN32:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
OUT=${1:?usage: run.sh <outdir>}
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)

STOCK_LIB=${MTKOSS_fgauge_STOCK_LIB:-$MTKOSS_SYSROOT/system/lib/libfgauge.so}
STOCK_BIN=$MTKOSS_SYSROOT/system/bin/fuelgauged
for f in "$STOCK_LIB" "$STOCK_BIN"; do
    [ -f "$f" ] || { echo "missing stock file: $f"; exit 2; }
done

"$HERE/build.sh" "$OUT" || exit 1
NEW=$OUT/fuelgauged
NEW_NOCONFIG=$OUT/fuelgauged.noconfig
SIM=$OUT/kernel_sim.so
FIXTURE=$OUT/fixture.phone.txt
NOFIXTURE=$OUT/fixture.noconfig.txt
DEV=$REPO/devices/${MTKOSS_DEVICE:-ctyon-ct07}/fgauge

FAIL=0
fail() {
    echo "FAIL $*"
    FAIL=1
}
pass() { echo "PASS $*"; }

# ---- emulated kernel answers against the kernel source --------------------
FGAUGE_FIXTURE=$FIXTURE FGAUGE_TRACE=$OUT/answers.trace \
    LD_PRELOAD=$SIM \
    "$RUN32" "$OUT/answers" >"$OUT/answers.out" 2>"$OUT/answers.err"
cat >"$OUT/answers.expected" <<'EOF'
socket(dgram,proto=26) ret=-1 errno=EPROTONOSUPPORT
socket(raw,proto=26) ret=-1 errno=EPROTONOSUPPORT
open(kmsg,O_WRONLY) ret=fd
write(kmsg,9) ret=9
close(kmsg) ret=0
open(log_level,O_WRONLY) ret=-1 errno=ENOENT
access(log_level,W_OK) ret=-1 errno=ENOENT
open(disable,O_WRONLY) ret=-1 errno=ENOENT
DONE
EOF
if diff -u "$OUT/answers.expected" "$OUT/answers.out" >"$OUT/answers.diff"; then
    pass "emulator answers match the kernel ABI"
else
    fail "emulator answers, see $OUT/answers.diff"
fi

for pat in \
    '^OPEN /dev/kmsg flags=1 => fd$' \
    '^WRITE /dev/kmsg \[<5>probe \]$' \
    '^OPEN /sys/devices/platform/battery_meter/FG_daemon_log_level flags=1 => ENOENT$' \
    '^ACCESS /sys/devices/platform/battery_meter/FG_daemon_log_level mode=2 => ENOENT$' \
    '^OPEN /sys/devices/platform/battery_meter/FG_daemon_disable flags=1 => ENOENT$' \
    '^SOCKET af=16 type=2 proto=26 => EPROTONOSUPPORT$' \
    '^SOCKET af=16 type=3 proto=26 => EPROTONOSUPPORT$'; do
    grep -q "$pat" "$OUT/answers.trace" || fail "emulator trace missing '$pat'"
done

# ---- stock library, driven as the stock daemon drives it ------------------
FGAUGE_FIXTURE=$FIXTURE FGAUGE_TRACE=$OUT/stocklib.trace \
    LD_PRELOAD=$SIM timeout 3 \
    "$RUN32" "$OUT/harness" "$STOCK_LIB" >"$OUT/stocklib.stdout" 2>"$OUT/stocklib.stderr"
rc=$?
case "$rc" in
    124|137) pass "stock library blocked after NETLINK_FGD failed (exit $rc)" ;;
    *) fail "stock library exited $rc, expected it to stay blocked" ;;
esac
grep -q '^CALL libfgauge_setup$' "$OUT/stocklib.stdout" ||
    fail "stock library setup was not called"
grep -q '^OPEN /dev/kmsg flags=1 => fd$' "$OUT/stocklib.trace" ||
    fail "stock library did not open /dev/kmsg"
grep -q '^SOCKET af=16 type=2 proto=26 => EPROTONOSUPPORT$' "$OUT/stocklib.trace" ||
    fail "stock library did not try NETLINK_FGD and get EPROTONOSUPPORT"
if grep -Eq '^SOCKET .* => (fd|ok)$' "$OUT/stocklib.trace"; then
    fail "stock library created a netlink socket where the kernel has no handler"
fi
grep -q '^WRITE /dev/kmsg ' "$OUT/stocklib.trace" ||
    fail "stock library did not log to /dev/kmsg"
if grep -Eq '^(BIND|SENDMSG|RECVMSG)' "$OUT/stocklib.trace"; then
    fail "stock library reached bind/sendmsg/recvmsg without a socket"
fi
if grep -q '^WRITE /sys/devices/platform/battery_meter/' "$OUT/stocklib.trace"; then
    fail "stock library wrote a battery_meter attribute"
fi

# ---- stock daemon itself ---------------------------------------------------
FGAUGE_FIXTURE=$FIXTURE FGAUGE_TRACE=$OUT/stockdaemon.trace \
    LD_PRELOAD=$SIM timeout 3 \
    "$RUN32" "$STOCK_BIN" >"$OUT/stockdaemon.stdout" 2>"$OUT/stockdaemon.stderr"
rc=$?
case "$rc" in
    124|137) pass "stock daemon stayed blocked (exit $rc)" ;;
    *) fail "stock daemon exited $rc, expected it to stay blocked" ;;
esac
grep -q '^SOCKET af=16 type=2 proto=26 => EPROTONOSUPPORT$' "$OUT/stockdaemon.trace" ||
    fail "stock daemon did not get EPROTONOSUPPORT on NETLINK_FGD"
if grep -Eq '^SOCKET .* => (fd|ok)$' "$OUT/stockdaemon.trace"; then
    fail "stock daemon created a netlink socket where the kernel has no handler"
fi
if grep -Eq '^(BIND|SENDMSG|RECVMSG)' "$OUT/stockdaemon.trace"; then
    fail "stock daemon reached bind/sendmsg/recvmsg without a socket"
fi
if grep -q '^WRITE /sys/devices/platform/battery_meter/' "$OUT/stockdaemon.trace"; then
    fail "stock daemon wrote a battery_meter attribute"
fi

# ---- replacement daemon ----------------------------------------------------
FGAUGE_FIXTURE=$FIXTURE FGAUGE_TRACE=$OUT/new.trace \
    LD_PRELOAD=$SIM timeout 5 \
    "$RUN32" "$NEW" >"$OUT/new.stdout" 2>"$OUT/new.stderr"
rc=$?
[ "$rc" -eq 0 ] || fail "replacement exited $rc, expected 0"
grep -q '^LOG 4 MTK_FG fuelgauged:' "$OUT/new.trace" ||
    fail "replacement did not log why it does nothing"
if grep -Eq '^(SOCKET|BIND|SENDMSG|RECVMSG|OPEN|WRITE|ACCESS|CLOSE)' "$OUT/new.trace"; then
    fail "replacement touched a kernel interface (see $OUT/new.trace)"
fi

# ---- no configuration file: platform defaults ------------------------------
if ls "$OUT/noconfig"/*.conf >/dev/null 2>&1; then
    fail "no-configuration test directory contains a configuration file"
fi
FGAUGE_FIXTURE=$NOFIXTURE FGAUGE_TRACE=$OUT/answers_noconfig.trace \
    LD_PRELOAD=$SIM \
    "$RUN32" "$OUT/answers" >"$OUT/answers_noconfig.out" 2>"$OUT/answers_noconfig.err"
cat >"$OUT/answers_noconfig.expected" <<'EOF'
socket(dgram,proto=26) ret=-1 errno=EPROTONOSUPPORT
socket(raw,proto=26) ret=-1 errno=EPROTONOSUPPORT
open(kmsg,O_WRONLY) ret=-1
open(kmsg) errno=EACCES
open(log_level,O_WRONLY) ret=-1 errno=ENOENT
access(log_level,W_OK) ret=-1 errno=ENOENT
open(disable,O_WRONLY) ret=-1 errno=ENOENT
DONE
EOF
if diff -u "$OUT/answers_noconfig.expected" "$OUT/answers_noconfig.out" \
    >"$OUT/answers_noconfig.diff"; then
    pass "no configuration file gives the platform-default kmsg permissions (read-only)"
else
    fail "no-configuration answers, see $OUT/answers_noconfig.diff"
fi

FGAUGE_FIXTURE=$NOFIXTURE FGAUGE_TRACE=$OUT/new_noconfig.trace \
    LD_PRELOAD=$SIM timeout 5 \
    "$RUN32" "$NEW_NOCONFIG" >"$OUT/new_noconfig.stdout" 2>"$OUT/new_noconfig.stderr"
rc=$?
[ "$rc" -eq 0 ] || fail "replacement without configuration exited $rc, expected 0"
grep -q '^LOG 4 MTK_FG fuelgauged:' "$OUT/new_noconfig.trace" ||
    fail "replacement without configuration did not log why it does nothing"
if grep -Eq '^(SOCKET|BIND|SENDMSG|RECVMSG|OPEN|WRITE|ACCESS|CLOSE)' \
    "$OUT/new_noconfig.trace"; then
    fail "replacement without configuration touched a kernel interface"
fi

if diff -q "$FIXTURE" "$NOFIXTURE" >/dev/null; then
    pass "platform defaults match the reference phone's test fixture"
else
    if grep -q 'kmsg_writable' "$REPO/components/fgauge/CONFIG.md" &&
       grep -Eq '^[[:space:]]*kmsg_writable[[:space:]]*=[[:space:]]*(true|yes|on|1)' \
           "$DEV/fgauge.conf"; then
        pass "platform-default difference (kmsg_writable=false) is documented in CONFIG.md"
    else
        fail "platform-default difference from the reference phone is not documented"
    fi
fi

# ---- kernel-visible effects compared --------------------------------------
for who in stocklib stockdaemon new; do
    grep -E '^(WRITE|IOCTL) ' "$OUT/$who.trace" |
        grep -v '^WRITE /dev/kmsg ' >"$OUT/$who.effect"
    grep -E '^(BIND|SENDMSG|RECVMSG)' "$OUT/$who.trace" >"$OUT/$who.net"
done
if diff -u "$OUT/stocklib.effect" "$OUT/new.effect" >"$OUT/effect.diff" &&
   diff -u "$OUT/stockdaemon.effect" "$OUT/new.effect" >>"$OUT/effect.diff"; then
    pass "kernel mutations identical: none on either side"
else
    fail "kernel mutations differ, see $OUT/effect.diff"
fi
if diff -u "$OUT/stocklib.net" "$OUT/new.net" >"$OUT/net.diff" &&
   diff -u "$OUT/stockdaemon.net" "$OUT/new.net" >>"$OUT/net.diff"; then
    pass "netlink traffic identical: none accepted on either side"
else
    fail "netlink traffic differs, see $OUT/net.diff"
fi

if [ "$FAIL" -eq 0 ]; then
    echo "RESULT: PASS"
else
    echo "RESULT: FAIL"
fi
exit "$FAIL"
