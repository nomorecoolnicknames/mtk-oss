#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Differential test for the GPS HAL: the stock gps.<platform>.so and the
# replacement run the same API, socket, NMEA and mnld scenarios under run32;
# stdout is compared byte for byte and the emulated /dev/gps and property
# answers are checked against the kernel and the test world.
#   tests/run.sh <outdir>
# Exit status 0 only if every case matches and the kernel audit passes.
set -u
: "${RUN32:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
DEV=$REPO/devices/${MTKOSS_DEVICE:-ctyon-ct07}/gps
OUT=${1:?usage: run.sh <outdir>}
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)

STOCK=$MTKOSS_SYSROOT/system/lib/hw/gps.$MTKOSS_PLATFORM.so
[ -f "$STOCK" ] || {
    echo "missing stock module: $STOCK"
    exit 2
}
"$HERE/build.sh" "$OUT" || exit 1
NEW=$OUT/gps.$MTKOSS_PLATFORM.so
NEW_NOCONF=$OUT/gps.$MTKOSS_PLATFORM.noconfig.so
NEW_OVERRIDE=$OUT/gps.$MTKOSS_PLATFORM.override.so
SHIM=$OUT/sim.so
DRIVER=$OUT/gpsdiff
FAIL=0
fail() {
    echo "FAIL $*"
    FAIL=1
}
pass() { echo "PASS $*"; }

check_world() {
    local rc=0
    local kernel=${KERNEL_GPS_SRC:-}
    if [ -z "$kernel" ]; then
        kernel=${MTKOSS_KERNEL_SRC:-}
    fi
    local gpsc=$kernel/drivers/misc/mediatek/connectivity/gps/gps.c
    if [ -z "$kernel" ] || [ ! -f "$gpsc" ]; then
        fail "check_world: kernel GPS source not found (set MTKOSS_KERNEL_SRC or KERNEL_GPS_SRC)"
        return 1
    fi
    grep -q '#define GPS_DEVNAME *"mt3326-gps"' "$gpsc" || rc=1
    grep -q 'char dat_buf\[4096\]' "$gpsc" || rc=1
    grep -q 'class_create(THIS_MODULE, "gpsdrv")' "$gpsc" || rc=1
    grep -q 'device_create(devobj->cls, NULL, devobj->devno, drvobj, "gps")' "$gpsc" || rc=1
    grep -q 'file->private_data = &gps_private;' "$gpsc" || rc=1
    grep -q 'return -ENOIOCTLCMD;' "$gpsc" || rc=1
    grep -q 'if (file->f_flags & O_NONBLOCK)' "$gpsc" || rc=1
    grep -q 'return -EAGAIN;' "$gpsc" || rc=1
    grep -q 'dev->dat_len = count;' "$gpsc" || rc=1
    grep -q 'mask = (POLLIN | POLLRDNORM) | (POLLOUT | POLLWRNORM)' "$gpsc" || rc=1
    if [ $rc -ne 0 ]; then
        fail "check_world: kernel GPS source at $gpsc does not match the platform ABI"
    else
        pass "kernel GPS source matches the platform ABI"
    fi
    return $rc
}
check_world

# Stock-generation guard: the module the LOS 14.1 m5c build output and the
# lineage-20 target install is built from the MTK gps_hal source drop and is
# an RPC stub for mnld (SPEC.md section 10) — a different generation than
# the HAL this component replaces.  The phone's own Flyme HAL (which the M5c
# sysroot carries, see devices/meizu-m5c/README.md) is the CT07 generation
# and contains no hal2mnl_* strings, so its runs are unaffected; comparing
# against the RPC stub would only print misleading diffs, so detect it by
# content and stop.
if grep -aq 'hal2mnl_gps_init' "$STOCK"; then
    echo "STOP: the stock module is the RPC-stub generation built from the MTK"
    echo "gps_hal source drop (mnld owns the engine), not the phone's own HAL"
    echo "generation this component replaces - see SPEC.md section 10"
    exit 2
fi

[ -f "$OUT/config/gps.conf" ] || fail "device gps.conf was not installed into the test config directory"
[ ! -e "$OUT/no-config/gps.conf" ] || fail "no-config directory is not empty"

# ---- emulated /dev/gps and property answers --------------------------------
# The stock HAL epolls fd 0 next to its sockets; an always-readable stdin
# (e.g. /dev/null) wakes its reader thread with EOF, the thread exits and
# later calls hang.  Give every run a stdin that never becomes readable: a
# FIFO this script holds open (opened read-write so open never blocks).
SILENT=$OUT/.silent-stdin
rm -f "$SILENT"
mkfifo "$SILENT" || exit 1
exec 9<>"$SILENT"
rm -rf "$OUT/answers-root"
mkdir -p "$OUT/answers-root"
"$RUN32" -E "LD_PRELOAD=$SHIM" -E "GPSSIM_ROOT=$OUT/answers-root" \
    -E "GPSSIM_TRACE=$OUT/answers.simtrace" \
    "$OUT/answers" <&9 >"$OUT/answers.out" 2>"$OUT/answers.err"
ans_rc=$?
cat >"$OUT/answers.expected" <<'EOF'
device=/dev/gps
kernel_device=gps class=gpsdrv
kernel_buffer=4096
mnld_buffer=1024 max=9000
prop_chipid=persist.mtk.wcn.combo.chipid
prop_mnl=persist.radio.mnl.prop
default_control=/data/gps_mnl/hal2mnld
default_event=/data/gps_mnl/mnld2hal
open ret=0
read_empty ret=-1 eagain=1
read_data ret=3 data=abc
read_drained ret=-1 eagain=1
prop_chipid_value=0x6735 len=6
prop_mnl_value=000 len=3
prop_missing_value=fallback len=8
DONE
EOF
if [ $ans_rc -eq 0 ] && diff -u "$OUT/answers.expected" "$OUT/answers.out" >"$OUT/answers.diff"; then
    pass "shim /dev/gps and property answers match the kernel and test world"
else
    fail "shim answers, see $OUT/answers.diff and $OUT/answers.err"
fi
for pat in \
    '^OPEN /dev/gps flags=0 => fd$' \
    '^READ /dev/gps len=16 => -1 errno=11$' \
    '^READ /dev/gps len=16 => 3$' \
    '^PROPERTY persist.mtk.wcn.combo.chipid => 0x6735 len=6$' \
    '^PROPERTY persist.radio.mnl.prop => 000 len=3$' \
    '^PROPERTY mtkoss.test.missing => fallback len=8$'; do
    grep -q "$pat" "$OUT/answers.simtrace" || fail "shim trace missing '$pat'"
done

run_one() { # tag mode module root
    local tag=$1 mode=$2 mod=$3 root=$4 rc
    rm -rf "$root"
    mkdir -p "$root"
    timeout 60 "$RUN32" -E "LD_PRELOAD=$SHIM" -E "GPSDIFF_ROOT=$root" \
        -E "GPSSIM_ROOT=$root" -E "GPSSIM_TRACE=$OUT/$tag.simtrace" \
        "$DRIVER" "$mode" "$mod" <&9 >"$OUT/$tag.stdout" 2>"$OUT/$tag.stderr"
    rc=$?
    if [ $rc -ne 0 ]; then
        fail "$tag: driver exited $rc (see $OUT/$tag.stderr)"
        return 1
    fi
    return 0
}

check_trace() { # tag [mnl]
    local tag=$1 tr=$OUT/$1.simtrace
    grep -q '^OPEN /dev/gps flags=0 => fd$' "$tr" ||
        fail "$tag: /dev/gps was not opened O_RDONLY through the shim"
    grep -Eq '^READ /dev/gps len=2048 => [1-9][0-9]*$' "$tr" ||
        fail "$tag: /dev/gps did not return NMEA bytes"
    grep -q '^PROPERTY persist.mtk.wcn.combo.chipid => 0x6735 len=6$' "$tr" ||
        fail "$tag: chip-id property answer differs from the test world"
    if [ "${2:-}" = mnl ]; then
        grep -q '^PROPERTY persist.radio.mnl.prop => 000 len=3$' "$tr" ||
            fail "$tag: mnl property answer differs from the test world"
    fi
}

# The stock module's inject_time (0x46) message carries four bytes of
# uninitialised stack at message offsets 24-27: its inject_time (0x5eb1 in
# both the CT07 and the M5c stock blob, byte-identical) copies 24 bytes from
# a stack slot whose last word it never writes (SPEC.md "Deliberate
# differences" item 2).  On CT07 runs those bytes read as 00 00 00 00; on
# the M5c run as leftover stack floats.  The replacement writes zeros
# (defined behaviour, not a replicated bug), so the comparison masks exactly
# those four byte positions in SEND inject_time lines.  Raw stdout files are
# kept unmodified; only the compared streams are normalised.
normalize() { # in out
    awk '/^SEND inject_time / && NF >= 31 {
             for (i = 28; i <= 31; i++) $i = "xx"
         }
         { print }' "$1" >"$2"
}

compare_case() { # tag
    local tag=$1
    normalize "$OUT/$tag.stock.stdout" "$OUT/$tag.stock.norm"
    normalize "$OUT/$tag.new.stdout" "$OUT/$tag.new.norm"
    if cmp -s "$OUT/$tag.stock.norm" "$OUT/$tag.new.norm"; then
        pass "$tag: stdout identical"
    else
        fail "$tag: stdout differs, see $OUT/$tag.stdout.diff"
        diff -u "$OUT/$tag.stock.norm" "$OUT/$tag.new.norm" |
            sed -n '1,60p' >"$OUT/$tag.stdout.diff"
    fi
}

# ---- differential API/socket/NMEA scenarios --------------------------------
for mode in full nmea40 nmea44 nmea_all; do
    run_one "$mode.stock" "$mode" "$STOCK" "$OUT/root.$mode.stock" || continue
    run_one "$mode.new" "$mode" "$NEW" "$OUT/root.$mode.new" || continue
    compare_case "$mode"
    check_trace "$mode.stock" mnl
    check_trace "$mode.new" mnl
done

# Android 11 48-byte GpsCallbacks: the stock module rejects it; the
# replacement accepts it and delivers gnss_sv_status_cb (SPEC.md
# "Deliberate differences").
run_one cb48.stock cb48 "$STOCK" "$OUT/root.cb48.stock"
run_one cb48.new cb48 "$NEW" "$OUT/root.cb48.new"
if [ -f "$OUT/cb48.stock.stdout" ] && [ -f "$OUT/cb48.new.stdout" ] &&
    grep -q '^init=-1$' "$OUT/cb48.stock.stdout" &&
    grep -q '^init=0$' "$OUT/cb48.new.stdout" &&
    grep -q '^CB gnss_sv size=6152 num=8 ' "$OUT/cb48.new.stdout"; then
    pass "cb48: Android 11 callbacks accepted and modern SV callback delivered"
else
    fail "cb48: callback-size behaviour differs"
fi
check_trace cb48.new mnl

# ---- no configuration file at all ------------------------------------------
run_one noconf.stock full "$STOCK" "$OUT/root.noconf.stock"
run_one noconf.new full "$NEW_NOCONF" "$OUT/root.noconf.new"
if [ -f "$OUT/noconf.new.stdout" ] && [ -f "$OUT/noconf.stock.stdout" ]; then
    normalize "$OUT/noconf.stock.stdout" "$OUT/noconf.stock.norm"
    normalize "$OUT/noconf.new.stdout" "$OUT/noconf.new.norm"
    if cmp -s "$OUT/noconf.stock.norm" "$OUT/noconf.new.norm"; then
        pass "noconfig: platform defaults match the stock module"
    else
        fail "noconfig: platform defaults differ, see $OUT/noconf.stdout.diff"
        diff -u "$OUT/noconf.stock.norm" "$OUT/noconf.new.norm" |
            sed -n '1,60p' >"$OUT/noconf.stdout.diff"
    fi
fi
check_trace noconf.new mnl

# ---- run-time configuration overrides --------------------------------------
run_one override.stock full "$STOCK" "$OUT/root.override.stock"
run_one override.new full "$NEW_OVERRIDE" "$OUT/override"
if [ -f "$OUT/override.new.stdout" ] && [ -f "$OUT/override.stock.stdout" ]; then
    normalize "$OUT/override.stock.stdout" "$OUT/override.stock.norm"
    normalize "$OUT/override.new.stdout" "$OUT/override.new.norm"
    if cmp -s "$OUT/override.stock.norm" "$OUT/override.new.norm"; then
        pass "override: configured socket and file paths behave like the stock module"
    else
        fail "override: configured paths differ, see $OUT/override.stdout.diff"
        diff -u "$OUT/override.stock.norm" "$OUT/override.new.norm" |
            sed -n '1,60p' >"$OUT/override.stdout.diff"
    fi
fi
check_trace override.new mnl
[ -f "$OUT/override/LOCATION.DAT" ] && [ "$(wc -c <"$OUT/override/LOCATION.DAT")" -eq 32 ] ||
    fail "override: configured location_file was not used"
[ -S "$OUT/override/codec_sock" ] || fail "override: configured codec_socket was not created"

if [ "$FAIL" = 0 ]; then
    echo "RESULT: PASS"
else
    echo "RESULT: FAIL"
fi
exit "$FAIL"
