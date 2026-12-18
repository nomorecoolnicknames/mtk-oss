#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Differential test for the FM stack: the stock libfmjni.so/libfmcust.so and
# the replacements run on the same inputs under run32 with the emulated
# /dev/fm shim; stdout and the complete boundary trace are compared, and the
# emulated kernel's answers are checked against the kernel ABI.
#
#   components/fm/tests/run.sh <outdir>
#
# The output directory holds every generated file and log; nothing is written
# in the repository.
set -u
: "${RUN32:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
DEV=$REPO/devices/${MTKOSS_DEVICE:-ctyon-ct07}/fm
OUT=${1:?usage: run.sh <outdir>}
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
B=$OUT/build
LOGS=$OUT/logs
mkdir -p "$B" "$LOGS"

SYS=$MTKOSS_SYSROOT/system
STOCK_JNI=$SYS/lib/libfmjni.so
STOCK_CUST=$SYS/lib/libfmcust.so
for f in "$STOCK_JNI" "$STOCK_CUST"; do
    [ -f "$f" ] || { echo "missing stock library: $f"; exit 2; }
done

world_val() {
    sed -n "s/^$1[[:space:]]*=[[:space:]]*//p" "$DEV/fixtures/test_world.conf" | head -1
}
PROP_CHIPID=$(world_val chipid)
FM_CHIP_ID=$(world_val fm_chip_id)
DESENSE_TH=$(world_val desense_rssi_th)
: "${PROP_CHIPID:=0x0321}"
: "${FM_CHIP_ID:=0x6627}"
: "${DESENSE_TH:=-240}"

"$HERE/build.sh" "$B" || exit 1
NEW_JNI=$B/libfmjni.so
NEW_CUST=$B/libfmcust.so
NEW_CUST_NOCONFIG=$B/libfmcust.noconfig.so
NEW_CUST_OVERRIDE=$B/libfmcust.override.so
SHIM=$B/fmrec.so

FAIL=0
fail() {
    echo "FAIL $*"
    FAIL=1
}
pass() { echo "PASS $*"; }

# ---- platform ABI and emulated kernel answers ------------------------------
"$RUN32" "$B/answers" >"$B/answers.out" 2>"$B/answers.err"
cat >"$B/answers.expected" <<'EOF'
powerup=0xc004f500
powerdown=0xc004f501
tune=0xc004f502
seek=0xc004f503
mute=0xc004f506
getchipid=0xc004f50a
soft_mute_tune=0xc004f53f
desense_check=0xc004f540
get_audio_info=0xc004f530
tune_parm=6 seek_parm=8 softmute=12 desense=8 audio_info=20 rds=688
rds_offsets pi=24 ps3=272 text3=482 textlen=548 event=554
default_chip=0x6627 default_property=persist.mtk.wcn.combo.chipid
EOF
if diff -u "$B/answers.expected" "$B/answers.out" >"$B/answers.diff"; then
    pass "platform ABI values and structure layouts"
else
    fail "platform ABI values, see $B/answers.diff"
fi

check_world() {
    local rc=0
    local fmsrc=${KERNEL_FM_SRC:-}
    if [ -z "$fmsrc" ] && [ -n "${MTKOSS_KERNEL_SRC:-}" ]; then
        fmsrc="$MTKOSS_KERNEL_SRC/drivers/misc/mediatek/fmradio"
    fi
    if [ -z "$fmsrc" ] || [ ! -d "$fmsrc" ]; then
        fail "check_world: kernel FM source not found (set MTKOSS_KERNEL_SRC or KERNEL_FM_SRC)"
        return 1
    fi
    local ioctl=$fmsrc/inc/fm_ioctl.h
    local mod=$fmsrc/core/fm_module.c
    local main=$fmsrc/core/fm_main.c
    local lib=$fmsrc/mt6627/pub/mt6627_fm_lib.c
    local custcfg=$fmsrc/mt6627/inc/mt6627_fm_cust_cfg.h
    grep -q 'FM_IOCTL_POWERUP *_IOWR(FM_IOC_MAGIC, 0' "$ioctl" || rc=1
    grep -q 'FM_IOCTL_GETCHIPID *_IOWR(FM_IOC_MAGIC, 10' "$ioctl" || rc=1
    grep -q 'FM_IOCTL_SOFT_MUTE_TUNE *_IOWR(FM_IOC_MAGIC, 63' "$ioctl" || rc=1
    grep -q 'FM_IOCTL_DESENSE_CHECK *_IOWR(FM_IOC_MAGIC, 64' "$ioctl" || rc=1
    grep -q 'FM_IOCTL_GET_AUDIO_INFO *_IOWR(FM_IOC_MAGIC, 48' "$ioctl" || rc=1
    grep -q 'ret = -EPERM;' "$mod" || rc=1
    grep -q 'device_create(plat->cls, NULL, plat->dev_t, NULL, FM_NAME)' "$mod" || rc=1
    grep -q 'fm_s32 fm_seek(struct fm \*fm' "$main" || rc=1
    grep -q 'if (fm_low_ops.bi.seek == NULL)' "$main" || rc=1
    grep -q 'fm_s32 fm_get_channel_space' "$main" || rc=1
    grep -q 'ops->bi.softmute_tune = mt6627_soft_mute_tune' "$lib" || rc=1
    grep -q 'ops->bi.anaswitch' "$lib" || rc=1
    grep -q 'mt6627_scan_dese_list\[\] = {' "$lib" || rc=1
    grep -q 'FM_RX_DESENSE_RSSI_MT6627 *-258' "$custcfg" || rc=1
    if [ $rc -ne 0 ]; then
        fail "check_world: kernel FM source at $fmsrc does not match the platform ABI"
    else
        pass "kernel FM source matches the platform ABI"
    fi
    local cfg=$SYS/etc/fmr/mt6627_fm_cust.cfg
    if [ -f "$cfg" ]; then
        if grep -Eq "^FM_RX_DESENSE_RSSI_MT6627[[:space:]]*=[[:space:]]*${DESENSE_TH}[[:space:]]*$" \
            "$cfg"; then
            pass "phone FM config matches the test-world de-sense threshold"
        else
            fail "phone FM config does not set the test-world de-sense threshold $DESENSE_TH"
        fi
    fi
    return $rc
}
check_world

# compare <case> <stock.out> <stock.log> <new.out> <new.log> [required-output-line...]
compare() {
    local c=$1 so=$2 sl=$3 no=$4 nl=$5
    shift 5
    local ok=1
    if [ ! -s "$sl" ] || ! grep -q '^trace-begin' "$sl"; then
        fail "$c (stock trace empty or invalid)"
        ok=0
    fi
    if [ ! -s "$nl" ] || ! grep -q '^trace-begin' "$nl"; then
        fail "$c (replacement trace empty or invalid)"
        ok=0
    fi
    if ! cmp -s "$so" "$no"; then
        fail "$c (stdout differs)"
        diff -u "$so" "$no" | sed -n '1,40p'
        ok=0
    fi
    if ! cmp -s "$sl" "$nl"; then
        fail "$c (trace differs)"
        diff -u "$sl" "$nl" | sed -n '1,60p'
        ok=0
    fi
    local req
    for req in "$@"; do
        case "$req" in
        ioctl\ * | usleep\ * | open\ /dev/fm* | close\ /dev/fm* | dlopen\ * | prop_get\ * | \
            read\ /dev/fm*)
            if ! grep -q -- "$req" "$sl"; then
                fail "$c (stock trace lacks expected line: $req)"
                ok=0
            fi
            if ! grep -q -- "$req" "$nl"; then
                fail "$c (replacement trace lacks expected line: $req)"
                ok=0
            fi
            ;;
        *)
            if ! grep -q -- "$req" "$so"; then
                fail "$c (stock stdout lacks expected line: $req)"
                ok=0
            fi
            if ! grep -q -- "$req" "$no"; then
                fail "$c (new stdout lacks expected line: $req)"
                ok=0
            fi
            ;;
        esac
    done
    if [ $ok -eq 1 ]; then
        pass "$c"
    else
        FAIL=1
    fi
}

jni_case() {
    local c=$1 sc=$2 prop=$3 events=$4 dev=$5 cust=$6
    shift 6
    local so=$LOGS/$c.stock.out sl=$LOGS/$c.stock.trace
    local no=$LOGS/$c.new.out nl=$LOGS/$c.new.trace
    local -a envs
    envs=(-E "FMREC_PROP_CHIPID=$prop" -E "FMREC_RDS_EVENTS=$events"
          -E "FMREC_CHIP_ID=$FM_CHIP_ID" -E "FMREC_DESENSE_RSSI_TH=$DESENSE_TH"
          -E "LD_PRELOAD=$SHIM")
    [ -n "$dev" ] && envs+=(-E "FMREC_DEV_ERR=$dev")
    [ -n "${JNI_EXTRA:-}" ] && envs+=(-E "$JNI_EXTRA")

    local stock_cust=/system/lib/libfmcust.so
    [ "$cust" = MISSING ] && stock_cust=MISSING
    "$RUN32" "${envs[@]}" -E "FMREC_LOG=$sl" \
        -E "FMREC_CUST_PATH=$stock_cust" \
        "$B/fm_jni_driver" /system/lib/libfmjni.so "$sc" >"$so" 2>&1
    local rc1=$?
    "$RUN32" "${envs[@]}" -E "FMREC_LOG=$nl" \
        -E "FMREC_CUST_PATH=$cust" \
        "$B/fm_jni_driver" "$NEW_JNI" "$sc" >"$no" 2>&1
    local rc2=$?
    if [ $rc1 -ne 0 ] || [ $rc2 -ne 0 ]; then
        fail "$c (driver exit stock=$rc1 new=$rc2)"
        return
    fi
    compare "$c" "$so" "$sl" "$no" "$nl" "$@"
}

cust_case() {
    local c=$1 prop=$2
    local so=$LOGS/$c.stock.out sl=$LOGS/$c.stock.trace
    local no=$LOGS/$c.new.out nl=$LOGS/$c.new.trace
    local nco=$LOGS/$c.noconfig.out ncl=$LOGS/$c.noconfig.trace
    "$RUN32" -E "FMREC_LOG=$sl" -E "FMREC_PROP_CHIPID=$prop" \
        -E "LD_PRELOAD=$SHIM" \
        "$B/fm_cust_driver" /system/lib/libfmcust.so >"$so" 2>&1
    local rc1=$?
    "$RUN32" -E "FMREC_LOG=$nl" -E "FMREC_PROP_CHIPID=$prop" \
        -E "LD_PRELOAD=$SHIM" \
        "$B/fm_cust_driver" "$NEW_CUST" >"$no" 2>&1
    local rc2=$?
    "$RUN32" -E "FMREC_LOG=$ncl" -E "FMREC_PROP_CHIPID=$prop" \
        -E "LD_PRELOAD=$SHIM" \
        "$B/fm_cust_driver" "$NEW_CUST_NOCONFIG" >"$nco" 2>&1
    local rc3=$?
    if [ $rc1 -ne 0 ] || [ $rc2 -ne 0 ] || [ $rc3 -ne 0 ]; then
        fail "$c (driver exit stock=$rc1 new=$rc2 noconfig=$rc3)"
        return
    fi
    compare "$c" "$so" "$sl" "$no" "$nl" "prop_get persist.mtk.wcn.combo.chipid"
    compare "$c/noconfig" "$so" "$sl" "$nco" "$ncl" "prop_get persist.mtk.wcn.combo.chipid"
}

# ---- libfmcust: every property row, unknown value and unset ----------------
for prop in 0x0321 0x6628 0x6620 0x6572 0x6582 0x6592 0x8127 0x6752 \
            0x0335 0x0337 0x6735 0x8163 0x6755 0x0326 0x6580 0x6630 \
            0xdead UNSET; do
    cust_case "cust_$prop" "$prop"
done

# ---- runtime configuration overrides ---------------------------------------
"$RUN32" -E "FMREC_LOG=$LOGS/override.trace" -E "FMREC_PROP_CHIPID=0x6628" \
    -E "LD_PRELOAD=$SHIM" \
    "$B/fm_cust_driver" "$NEW_CUST_OVERRIDE" >"$LOGS/override.out" 2>&1
cat >"$B/override.expected" <<'EOF'
chip=0x6628 band=3 low=7600 high=9000 space=5 max_scan=20 seek_lev=7 sort=2 short_ana=0 rssi_l2=-90
fake_size=3
fake[0]=9600,-107,-1
fake[1]=10400,-107,-1
fake[2]=10750,-224,-1
EOF
if diff -u "$B/override.expected" "$LOGS/override.out" >"$B/override.diff" &&
    grep -q '^prop_get test.fm.chipid ' "$LOGS/override.trace"; then
    pass "fm.conf keys override the platform defaults"
else
    fail "fm.conf overrides, see $B/override.diff and $LOGS/override.trace"
fi

# ---- libfmjni scenarios ----------------------------------------------------
jni_case jni_basic basic "$PROP_CHIPID" 0xCA "" "$NEW_CUST" \
    "call openDev -> 1" "call powerUp(87.5) -> 1" "call readRds -> 202" \
    "call getPs -> len=8 hex=5445535420464d20" \
    "call getLrText -> len=12 hex=48656c6c6f20464d20313233" \
    "ioctl /dev/fm req=0xc004f500" "ioctl /dev/fm req=0xc004f50a" \
    "ioctl /dev/fm req=0xc004f502"

jni_case jni_seek_scan seek_scan "$PROP_CHIPID" 0xCA "" "$NEW_CUST" \
    "call seek(87.50,1) -> 88.00" "call seek(107.00,0) -> 104.00" \
    "call seek(107.00,1) -> 88.00" \
    "call autoScan -> len=5 vals=880,910,980,1010,1040" \
    "ioctl /dev/fm req=0xc004f53f" "ioctl /dev/fm req=0xc004f540" \
    "ioctl /dev/fm req=0xc004f52d" "ioctl /dev/fm req=0xc004f52e"

jni_case jni_rds_af rds_af "$PROP_CHIPID" 0xCA "" "$NEW_CUST" \
    "call readRds -> 202" "call activeAf -> 9100" "call activeAf -> 8800" \
    "ioctl /dev/fm req=0xc004f50e" "usleep 250000"

JNI_EXTRA=FMREC_AF_SW=8800
jni_case jni_rds_af_keep rds_af_keep "$PROP_CHIPID" 0xCA "" "$NEW_CUST" \
    "call readRds -> 202" "call activeAf -> 9800" \
    "ioctl /dev/fm req=0xc004f50e" "usleep 250000"
unset JNI_EXTRA

jni_case jni_rds_noaf rds_noaf "$PROP_CHIPID" 0x08 "" "$NEW_CUST" \
    "call readRds -> 8" "call getLrText -> NULL" "call activeAf -> 0"

jni_case jni_rds_rt rds_rt "$PROP_CHIPID" 0x40 "" "$NEW_CUST" \
    "call readRds -> 64" "call getPs -> NULL" \
    "call getLrText -> len=12 hex=48656c6c6f20464d20313233" "call activeAf -> 0"

jni_case jni_errors errors "$PROP_CHIPID" 0xCA "" "$NEW_CUST" \
    "call tune(88.0) -> 0" "call setMute(1) -> 0" "call powerUp(87.5) -> 1" \
    "call setMute(0) -> 0"

jni_case jni_dev_fail dev_fail "$PROP_CHIPID" 0xCA ENOENT "$NEW_CUST" \
    "call openDev -> 0" "open /dev/fm flags=0x2 -> -1 errno=2"

jni_case jni_chip_mismatch chip_mismatch 0x6628 0xCA "" "$NEW_CUST" \
    "call openDev -> 1" "ioctl /dev/fm req=0xc004f50a" "close /dev/fm -> 0"

jni_case jni_cust_missing cust_missing "$PROP_CHIPID" 0xCA "" MISSING \
    "jni_onload=-1" "dlopen libfmcust.so -> fail"

jni_case jni_direct direct "$PROP_CHIPID" 0xCA "" "$NEW_CUST" \
    "direct is_rdsrx_support ret=0 value=1" "direct get_pi ret=0 pi=0x3412" \
    "direct get_ps ret=0 len=8 off=272" "direct get_rt ret=0 len=12 off=482" \
    "direct com_seek ret=-1 errno=1002" "direct get_cqi_valid ret=-1 errno=1002" \
    "ioctl /dev/fm req=0xc004f527" "ioctl /dev/fm req=0xc004f503" \
    "direct getAFList -> len=0 vals=" "direct strerr=-5" \
    "direct is_rdsrx_badfd ret=-1007 value=-1" \
    "direct soft_mute_off ret=-1 errno=1 rssi=0 valid=0" \
    "direct pre_search_off ret=-1 errno=1002"

# ---- emulated kernel answers ------------------------------------------------
CHIP_LE=$(python3 -c 'import sys; v=int(sys.argv[1],0); print("%02x%02x" % (v & 0xff, (v >> 8) & 0xff))' "$FM_CHIP_ID")
for who in stock new; do
    tr=$LOGS/jni_basic.$who.trace
    grep -q "^open /dev/fm flags=0x2 -> [0-9]" "$tr" ||
        fail "basic/$who: /dev/fm open did not return an fd"
    grep -q "^ioctl /dev/fm req=0xc004f50a -> ret=0 out=$CHIP_LE$" "$tr" ||
        fail "basic/$who: GETCHIPID did not return the test-world chip id"
    grep -q '^ioctl /dev/fm req=0xc004f513 -> ret=0 out=01000000$' "$tr" ||
        fail "basic/$who: RDS_SUPPORT did not return 1"
    grep -q '^ioctl /dev/fm req=0xc004f500  in=000101002e22 -> ret=0 out=000101002e22$' "$tr" ||
        fail "basic/$who: POWERUP argument or copy-back differs from the ABI"
    grep -q '^read /dev/fm len=688 -> 688 ' "$tr" ||
        fail "basic/$who: RDS read did not return 688 bytes"
    tr=$LOGS/jni_dev_fail.$who.trace
    grep -q '^open /dev/fm flags=0x2 -> -1 errno=2$' "$tr" ||
        fail "dev_fail/$who: missing /dev/fm did not give ENOENT"
    tr=$LOGS/jni_seek_scan.$who.trace
    grep -q '^ioctl /dev/fm req=0xc004f53f in_freq=8800 -> ret=0 out_rssi=-180 out_freq=8800 out_valid=1$' "$tr" ||
        fail "seek_scan/$who: SOFT_MUTE_TUNE answer differs from the model"
    if [ -280 -lt "$DESENSE_TH" ]; then expect_dese=1; else expect_dese=0; fi
    grep -q "ioctl /dev/fm req=0xc004f540  in=80250000e8feffff -> ret=$expect_dese$" "$tr" ||
        fail "seek_scan/$who: DESENSE_CHECK(9600,-280) did not answer per the test world"
    tr=$LOGS/jni_direct.$who.trace
    if [ -300 -lt "$DESENSE_TH" ]; then expect_dese=1; else expect_dese=0; fi
    grep -q "ioctl /dev/fm req=0xc004f540  in=80250000d4feffff -> ret=$expect_dese$" "$tr" ||
        fail "direct/$who: DESENSE_CHECK(9600,-300) did not answer per the test world"
    grep -q '^ioctl /dev/fm req=0xc004f540  in=28230000d4feffff -> ret=0$' "$tr" ||
        fail "direct/$who: DESENSE_CHECK(9000,-300) did not answer 0"
done

if [ "$FAIL" = 0 ]; then
    echo "RESULT: PASS"
else
    echo "RESULT: FAIL"
fi
exit "$FAIL"
