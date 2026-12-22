#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Differential test: the stock connectivity binaries and the replacement over
# the same scenarios, on the same emulated kernel, compared syscall, property,
# log and wire traces.  Exit status 0 only if every case matches and the
# emulated kernel answers the way the kernel source does.
#
#   tests/run.sh <outdir>
#   CASE=<name> tests/run.sh <outdir>     one case
#   REPEAT=6 tests/run.sh <outdir>        more repetitions of racy cases
set -u
: "${RUN32:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
OUT=${1:?usage: run.sh <outdir>}
SYS=$MTKOSS_SYSROOT
mkdir -p "$OUT/logs" "$OUT/results"

"$HERE/build.sh" "$OUT" || exit 1

# A case is a program that runs until stopped; the bound only has to be long
# enough for the trace to be complete.
CASE_TIMEOUT=${CASE_TIMEOUT:-3}
GRACE=${GRACE:-30}
REPEAT=${REPEAT:-2}
# The launcher cases end when the power-on event is complete, not after a
# fixed number of seconds: the stock launcher has its own retry delays and
# under load a fixed kill timer can expire before the trace is complete.
# WAIT_TIMEOUT only bounds a broken run.
WAIT_TIMEOUT=${WAIT_TIMEOUT:-120}
LAUNCHER_DONE='^\[t\] ioctl /dev/stpwmt 0x4004a007 0x1 -> 0$'
LAUNCHER_RETRIES_DONE='retry counter:19$'
LAUNCHER_MAIN_DONE='create pwr on thread ok$'

# ELF class of a binary: byte 4 of the header, 2 = ELFCLASS64. The runner and
# the preloaded shim must match the process bitness (the M5c ships ELF64
# wmt_loader/6620_launcher; the reference phone ships ELF32 ones).
is64() { [ "$(head -c 5 "$1" | tail -c 1 | od -An -tu1 | tr -d ' ')" = 2 ]; }

# one <case> <binary> <scenario> <tag> [args...]
one() {
    _o_case=$1; _o_bin=$2; _o_scen=$3; _o_tag=$4; shift 4
    _o_log="$OUT/logs/$_o_case.$_o_tag.log"
    : > "$_o_log"
    if is64 "$_o_bin"; then
        : "${RUN64:?source tools/emu/env.sh first}"
        _o_run=$RUN64
        _o_pre=$OUT/fakewcn64.so
    else
        _o_run=$RUN32
        _o_pre=$OUT/fakewcn.so
    fi
    [ -f "$_o_pre" ] || { echo "run.sh: $_o_pre was not built (see tests/build.sh)" >&2; exit 1; }
    "$_o_run" \
        -E FWCN_ROOT="$SYS" \
        -E FWCN_LOG="$_o_log" \
        -E FWCN_SCEN="$_o_scen" \
        -E LD_PRELOAD="$_o_pre" \
        ${THREADS:+-E FWCN_THREADS=1} \
        ${NOSLEEP:+-E FWCN_NOSLEEP=1} \
        "$_o_bin" "$@" > "$OUT/logs/$_o_case.$_o_tag.stdout" 2>&1 &
    _o_pid=$!
    ( if [ -n "${WAIT_FOR:-}" ]; then
          _o_deadline=$((SECONDS + WAIT_TIMEOUT))
          while :; do
              if grep -Eq "$WAIT_FOR" "$_o_log" 2>/dev/null &&
                 { [ -z "${WAIT_FOR2:-}" ] || grep -Eq "$WAIT_FOR2" "$_o_log" 2>/dev/null; }; then
                  break
              fi
              [ "$SECONDS" -ge "$_o_deadline" ] && break
              sleep 0.05
          done
      else
          sleep "${IDLE:-$CASE_TIMEOUT}"
      fi
      kill -TERM "$_o_pid" 2>/dev/null
      sleep "$GRACE"
      kill -KILL "$_o_pid" 2>/dev/null ) &
    _o_killer=$!
    wait "$_o_pid"
    kill "$_o_killer" 2>/dev/null
    wait "$_o_killer" 2>/dev/null
    # Drop libc-internal property probes, pointer addresses that differ between
    # processes, and the one ioctl argument the stock loader leaves uninitialised.
    sed -e '/^prop_get libc\.debug/d' \
        -e '/^open .*\/connectivity\.conf [^ ]* -> -1 errno=[0-9]*$/d' \
        -e 's/ptr=0x[0-9a-f]*/ptr=ADDR/' \
        -e 's/^\(ioctl .* 0x80047707\) .*$/\1 ARG -> 0/' \
        "$_o_log" > "$OUT/logs/$_o_case.$_o_tag.norm"
    # A device whose stock binary leaves something in the trace no kernel
    # answer explains (register garbage in an ioctl argument the kernel
    # ignores, an uninitialized pointer) lists its own masks in normalize.sed
    # next to its conf files; the reference device has none, so its traces
    # keep their exact form. The second pass runs in the C locale: stock
    # garbage is not valid UTF-8 and must be matched byte by byte.
    _o_devnorm="$REPO/devices/${MTKOSS_DEVICE:-ctyon-ct07}/connectivity/normalize.sed"
    if [ -f "$_o_devnorm" ]; then
        LC_ALL=C sed -f "$_o_devnorm" "$OUT/logs/$_o_case.$_o_tag.norm" \
            > "$OUT/logs/$_o_case.$_o_tag.norm.2" &&
            mv "$OUT/logs/$_o_case.$_o_tag.norm.2" "$OUT/logs/$_o_case.$_o_tag.norm"
    fi
    if [ -n "${THREADS:-}" ]; then
        _o_n="$OUT/logs/$_o_case.$_o_tag.norm"
        { grep -v '^\[t\] ' "$_o_n"; grep '^\[t\] ' "$_o_n"; } > "$_o_n.2"
        if [ -n "${RETRIES:-}" ]; then
            awk -v n="$RETRIES" '
                /^\[t\]/ { if (t < n) print; if (/retry counter/) t++; next }
                m < n    { print; if (/^write/) m++ }' "$_o_n.2" > "$_o_n"
            rm -f "$_o_n.2"
        else
            mv "$_o_n.2" "$_o_n"
        fi
    fi
}

diffcase() {
    case=$1; blob=$2; new=$3; scen=$4; shift 4
    one "$case" "$blob" "$scen" blob "$@"
    one "$case" "$new" "$scen" new "$@"
    cp "$OUT/logs/$case.blob.norm" "$OUT/results/$case.blob.txt"
    cp "$OUT/logs/$case.new.norm" "$OUT/results/$case.new.txt"
    if cmp -s "$OUT/logs/$case.blob.norm" "$OUT/logs/$case.new.norm"; then
        echo "PASS $case"
        return 0
    fi
    echo "FAIL $case"
    diff -u "$OUT/logs/$case.blob.norm" "$OUT/logs/$case.new.norm" |
        sed -n '1,60p' | tee "$OUT/results/$case.diff"
    return 1
}

diffrepeat() {
    _case=$1
    _n=1
    while [ "$_n" -le "$REPEAT" ]; do
        if diffcase "$@" > "$OUT/logs/$_case.repeat.$_n" 2>&1; then
            rm -f "$OUT/logs/$_case.repeat.$_n" "$OUT/results/$_case.diff"
        else
            echo "FAIL $_case on repetition $_n of $REPEAT"
            cat "$OUT/logs/$_case.repeat.$_n"
            return 1
        fi
        _n=$((_n + 1))
    done
    echo "PASS $_case ($REPEAT runs, identical)"
    return 0
}

fail=0
run() { "$@" || fail=1; }
sel() { [ -z "${CASE:-}" ] || [ "${CASE:-}" = "$1" ]; }

BLOB_LOADER=$SYS/system/bin/wmt_loader
BLOB_LAUNCHER=$SYS/system/bin/6620_launcher
NEW_LOADER=$OUT/wmt_loader
NEW_LAUNCHER=$OUT/launcher
SCEN=$HERE/scen

# ---------------------------------------------------------------- loader
sel wmt_loader_prop_valid && run diffcase wmt_loader_prop_valid \
    "$BLOB_LOADER" "$NEW_LOADER" "$SCEN/wmt_loader_prop_valid.scen"
sel wmt_loader_detect_soc && run diffcase wmt_loader_detect_soc \
    "$BLOB_LOADER" "$NEW_LOADER" "$SCEN/wmt_loader_detect_soc.scen"
sel wmt_loader_prop_0321 && run diffcase wmt_loader_prop_0321 \
    "$BLOB_LOADER" "$NEW_LOADER" "$SCEN/wmt_loader_prop_0321.scen"
sel wmt_loader_retry_6630 && run diffcase wmt_loader_retry_6630 \
    "$BLOB_LOADER" "$NEW_LOADER" "$SCEN/wmt_loader_retry_6630.scen"
sel wmt_loader_soc_pwr_fail && run diffcase wmt_loader_soc_pwr_fail \
    "$BLOB_LOADER" "$NEW_LOADER" "$SCEN/wmt_loader_soc_pwr_fail.scen"
sel wmt_loader_pwr_off_fail && run diffcase wmt_loader_pwr_off_fail \
    "$BLOB_LOADER" "$NEW_LOADER" "$SCEN/wmt_loader_pwr_off_fail.scen"

# ---------------------------------------------------------------- launcher
# Every launcher case is stopped once its power-on work is visible in the
# trace (or, for the missing-folder cases, all 20 retries are), and its retry
# sleeps are driven by request order instead of wall time (FWCN_NOSLEEP=1).
sel launcher_sdio && NOSLEEP=1 THREADS=1 WAIT_FOR="$LAUNCHER_DONE" \
    WAIT_FOR2="$LAUNCHER_MAIN_DONE" run diffrepeat launcher_sdio \
    "$BLOB_LAUNCHER" "$NEW_LAUNCHER" "$SCEN/launcher_sdio.scen" -p /system/etc/firmware/

for c in eng ud1 ud2; do
    sel launcher_coredump_$c && NOSLEEP=1 THREADS=1 WAIT_FOR="$LAUNCHER_DONE" \
        WAIT_FOR2="$LAUNCHER_MAIN_DONE" run diffrepeat launcher_coredump_$c \
        "$BLOB_LAUNCHER" "$NEW_LAUNCHER" "$SCEN/launcher_coredump_$c.scen" -p /system/etc/firmware/
done

sel launcher_chipid_retry && NOSLEEP=1 THREADS=1 WAIT_FOR="$LAUNCHER_DONE" \
    WAIT_FOR2="$LAUNCHER_MAIN_DONE" run diffrepeat launcher_chipid_retry \
    "$BLOB_LAUNCHER" "$NEW_LAUNCHER" "$SCEN/launcher_chipid_retry.scen" -p /system/etc/firmware/

for c in 6735 0337 fwver noanswer; do
    dir=/system/etc/firmware/
    RETRIES=
    done_pat=$LAUNCHER_DONE
    [ $c = noanswer ] && dir=/system/etc/no-such-dir && RETRIES=2 && done_pat=$LAUNCHER_RETRIES_DONE
    sel launcher_patch_$c && NOSLEEP=1 THREADS=1 WAIT_FOR="$done_pat" \
        WAIT_FOR2="$LAUNCHER_MAIN_DONE" run diffrepeat launcher_patch_$c \
        "$BLOB_LAUNCHER" "$NEW_LAUNCHER" "$SCEN/launcher_patch_$c.scen" -p $dir
done
if [ -z "${CASE:-}" ] &&
   [ "$(grep -c '^patch_info' "$OUT/results/launcher_patch_6735.blob.txt")" != 2 ]; then
    echo "FAIL launcher_patch_6735: the stock launcher did not hand over two patches"
    fail=1
fi

# No configuration file at all: the platform defaults are the reference
# phone's launcher behaviour (patch_folder defaults to /etc/firmware).
no_config_case() {
    _nc_conf="$OUT/config/connectivity.conf"
    _nc_save="$OUT/config/connectivity.conf.saved"
    if [ -f "$_nc_conf" ]; then mv "$_nc_conf" "$_nc_save"; fi
    if NOSLEEP=1 THREADS=1 WAIT_FOR="$LAUNCHER_RETRIES_DONE" \
        WAIT_FOR2="$LAUNCHER_MAIN_DONE" RETRIES=2 \
        diffcase config_no_file "$BLOB_LAUNCHER" "$NEW_LAUNCHER" \
        "$SCEN/launcher_default_patch.scen"; then
        _nc_rc=0
    else
        _nc_rc=1
    fi
    if [ -f "$_nc_save" ]; then mv "$_nc_save" "$_nc_conf"; fi
    return $_nc_rc
}
sel config_no_file && run no_config_case

# ---------------------------------------------------------------- Bluetooth
BT_SCEN=$HERE/../bt/tests/scen
BT_DIFF=$OUT/hci_diff
BT_VENDOR_LIB=$OUT/libbt-vendor.so
VENDOR_DIFF=$OUT/vendor_diff

vendor_one() {
    _v_case=$1; _v_impl=$2; _v_scen=$3; _v_lib=$4; shift 4
    _v_log="$OUT/logs/$_v_case.$_v_impl.log"
    _v_out="$OUT/logs/$_v_case.$_v_impl.stdout"
    : > "$_v_log"
    "$RUN32" \
        -E FWCN_ROOT="$SYS" \
        -E FWCN_LOG="$_v_log" \
        -E FWCN_SCEN="$_v_scen" \
        -E LD_PRELOAD="$OUT/fakewcn.so" \
        "$VENDOR_DIFF" --lib "$_v_lib" "$@" > "$_v_out" 2>&1
    _v_rc=$?
    printf 'harness_exit=%d\n' "$_v_rc" > "$OUT/logs/$_v_case.$_v_impl.rc"
    {
        sed -e '/^prop_get libc\.debug/d' \
            -e 's#/tmp/fake_nvram_[A-Za-z0-9]*#/tmp/fake_nvram_XXXXXX#' \
            "$_v_log" |
            grep -E '^(open|close|read|write|ioctl|prop_get|prop_set|nvram|unlink|chown|hci) ' |
            sed 's/^/S| /'
        sed 's/^/H| /' "$_v_out"
        sed 's/^/R| /' "$OUT/logs/$_v_case.$_v_impl.rc"
    } > "$OUT/logs/$_v_case.$_v_impl.norm"
}

vendor_case() {
    _vc_case=$1; _vc_scen=$2; shift 2
    vendor_one "$_vc_case" blob "$_vc_scen" libbt-vendor.so "$@"
    vendor_one "$_vc_case" new "$_vc_scen" "$BT_VENDOR_LIB" "$@"
    cp "$OUT/logs/$_vc_case.blob.norm" "$OUT/results/$_vc_case.blob.txt"
    cp "$OUT/logs/$_vc_case.new.norm" "$OUT/results/$_vc_case.new.txt"
    if ! grep -q '^harness_exit=0$' "$OUT/logs/$_vc_case.blob.rc" ||
       ! grep -q '^harness_exit=0$' "$OUT/logs/$_vc_case.new.rc"; then
        echo "FAIL $_vc_case: harness failed"
        return 1
    fi
    if cmp -s "$OUT/logs/$_vc_case.blob.norm" "$OUT/logs/$_vc_case.new.norm"; then
        echo "PASS $_vc_case"
        return 0
    fi
    echo "FAIL $_vc_case"
    diff -u "$OUT/logs/$_vc_case.blob.norm" "$OUT/logs/$_vc_case.new.norm" |
        sed -n '1,80p' | tee "$OUT/results/$_vc_case.diff"
    return 1
}

bt_one() {
    _b_case=$1; _b_impl=$2; _b_scen=$3
    IDLE=10 one "$_b_case" "$BT_DIFF" "$_b_scen" "$_b_impl" --impl "$_b_impl"
    grep '^write /dev/stpbt' "$OUT/logs/$_b_case.$_b_impl.norm" |
        sed 's/^write \/dev\/stpbt [0-9]* //' > "$OUT/results/$_b_case.wire.$_b_impl"
    sed -n 's/^result=//p' "$OUT/logs/$_b_case.$_b_impl.stdout" \
        > "$OUT/results/$_b_case.result.$_b_impl"
    sed -n 's/^error=//p' "$OUT/logs/$_b_case.$_b_impl.stdout" \
        > "$OUT/results/$_b_case.error.$_b_impl"
}

btcase() {
    _c_case=$1; _c_scen=$2; _c_mode=$3
    bt_one "$_c_case" blob "$_c_scen"
    bt_one "$_c_case" new "$_c_scen"
    if ! cmp -s "$OUT/results/$_c_case.wire.blob" "$OUT/results/$_c_case.wire.new"; then
        if [ "$_c_mode" = "new-stops" ] && [ ! -s "$OUT/results/$_c_case.wire.new" ]; then
            echo "PASS $_c_case (no frame sent by the replacement, divergence documented)"
            return 0
        fi
        echo "FAIL $_c_case: the bytes on the wire differ"
        diff -u "$OUT/results/$_c_case.wire.blob" "$OUT/results/$_c_case.wire.new" |
            sed -n '1,40p'
        return 1
    fi
    if [ "$_c_mode" = "equal" ]; then
        if cmp -s "$OUT/results/$_c_case.result.blob" "$OUT/results/$_c_case.result.new"; then
            echo "PASS $_c_case (same wire, same result)"
            return 0
        fi
        echo "FAIL $_c_case: result differs ($(cat "$OUT/results/$_c_case.result.blob") vs $(cat "$OUT/results/$_c_case.result.new"))"
        return 1
    fi
    echo "PASS $_c_case (same wire; result $(cat "$OUT/results/$_c_case.result.blob") vs $(cat "$OUT/results/$_c_case.result.new") as intended)"
    return 0
}

bt_builders() {
    if "$RUN32" "$OUT/bt_builders" > "$OUT/results/bt_builders.txt" 2>&1; then
        echo "PASS bt_builders"
        return 0
    fi
    echo "FAIL bt_builders"
    cat "$OUT/results/bt_builders.txt"
    return 1
}

sel bt_builders && run bt_builders
sel bt_ok && run btcase bt_ok "$BT_SCEN/bt_ok.scen" equal
sel bt_syslog_on && run btcase bt_syslog_on "$BT_SCEN/bt_syslog_on.scen" equal
sel bt_err && run btcase bt_err "$BT_SCEN/bt_err.scen" equal
sel bt_split && run btcase bt_split "$BT_SCEN/bt_split.scen" equal
sel bt_timeout && run btcase bt_timeout "$BT_SCEN/bt_timeout.scen" wire
sel bt_no_nvram && run btcase bt_no_nvram "$BT_SCEN/bt_no_nvram.scen" new-stops

sel bt_vendor_ok && run vendor_case bt_vendor_ok "$BT_SCEN/vendor_ok.scen"
sel bt_vendor_syslog && run vendor_case bt_vendor_syslog "$BT_SCEN/vendor_syslog.scen"
sel bt_vendor_err && run vendor_case bt_vendor_err "$BT_SCEN/vendor_err.scen"
sel bt_vendor_power_cycle && run vendor_case bt_vendor_power_cycle \
    "$BT_SCEN/vendor_ok.scen" --cycles 2
sel bt_vendor_ops && run vendor_case bt_vendor_ops \
    "$BT_SCEN/vendor_ok.scen" --probe-ops

# The NVRAM address must reach the controller unchanged and no Read_BD_ADDR is
# sent when NVRAM already holds one.
if [ -z "${CASE:-}" ] &&
   ! grep -q 'xmit_cb opcode=0xfc1a len=9 data=1afc06665544332211' "$OUT/results/bt_vendor_ok.new.txt"; then
    echo "FAIL bt_vendor_ok: the NVRAM BD address is not the one programmed"
    fail=1
fi
if [ -z "${CASE:-}" ] &&
   grep -q 'opcode=0x1009' "$OUT/results/bt_vendor_ok.new.txt"; then
    echo "FAIL bt_vendor_ok: 0x1009 was sent even though NVRAM held an address"
    fail=1
fi

# The emulated kernel's answers, checked like the hardware fixtures of the
# lights tests: these are the answers the kernel source gives, and a wrong
# world would let both implementations agree on the wrong thing (AUDIT.md).
kernel_fail() { echo "FAIL kernel-world: $*"; fail=1; }
if [ -z "${CASE:-}" ]; then
    # The SOC chip id the emulated kernel answers, from the same platform
    # header the replacement and the shim are built against. The extraction
    # must yield a hex number on every platform line (a bare + in a basic
    # regex once silently emptied an extraction like this).
    _kw_hdr=$MTKOSS_PLATFORM_DIR/connectivity_detect.h
    _kw_hex=$(grep -E '^[[:space:]]*#define[[:space:]]+CONNECTIVITY_WMT_SOC_CHIP_ID[[:space:]]+0[xX][0-9a-fA-F]+' \
        "$_kw_hdr" | head -1 | grep -oE '0[xX][0-9a-fA-F]+' | head -1)
    if [ -z "$_kw_hex" ]; then
        echo "run.sh: cannot read CONNECTIVITY_WMT_SOC_CHIP_ID from $_kw_hdr" >&2
        exit 2
    fi
    _kw_dec=$((_kw_hex))
    for who in blob new; do
        trace=$OUT/logs/launcher_sdio.$who.norm
        grep -q '^ioctl /dev/stpwmt 0x8004a01c 0x0 -> -1$' "$trace" ||
            kernel_fail "launcher_sdio/$who: GET_APO_FLAG did not get -EINVAL"
        grep -q '^ioctl /dev/stpwmt 0x4004a005 0x23 -> 0$' "$trace" ||
            kernel_fail "launcher_sdio/$who: SET_STP_MODE was not 0x23"
        [ "$(grep -c '^ioctl /dev/stpwmt 0x4004a00d 0x1 -> 0$' "$trace")" = 1 ] ||
            kernel_fail "launcher_sdio/$who: SET_LAUNCHER_KILL(1) was not issued once"

        trace=$OUT/logs/wmt_loader_soc_pwr_fail.$who.norm
        # The argument of EXT_CHIP_PWR_ON is not pinned: the kernel ignores it
        # (wmt_detect.c, case COMBO_IOCTL_EXT_CHIP_PWR_ON) and the stock
        # loaders leave the register unset, so what appears there is garbage.
        grep -q '^ioctl /dev/wmtdetect 0x80047706 .* -> -1$' "$trace" ||
            kernel_fail "wmt_loader_soc_pwr_fail/$who: EXT_CHIP_PWR_ON did not get -1"
        grep -q "^ioctl /dev/wmtdetect 0x80047703 0x0 -> $_kw_dec\$" "$trace" ||
            kernel_fail "wmt_loader_soc_pwr_fail/$who: GET_SOC_CHIP_ID did not return $_kw_hex"

        trace=$OUT/logs/wmt_loader_pwr_off_fail.$who.log
        grep -q '^ioctl /dev/wmtdetect 0x80047707 .* -> -1$' "$trace" ||
            kernel_fail "wmt_loader_pwr_off_fail/$who: EXT_CHIP_PWR_OFF did not get -1"
    done
    trace=$OUT/logs/bt_vendor_ok.new.norm
    for frame in \
        011afc06665544332211 \
        0179fc06c1c2c3c4c5c6 \
        0193fc03f1f2f3 \
        017afc07d1d2d3d4d5d6d7 \
        01030c00 \
        01befc0100; do
        grep -q "write /dev/stpbt [0-9]* $frame" "$trace" ||
            kernel_fail "bt_vendor_ok: expected vendor frame $frame on the STP device"
    done
fi

exit $fail
