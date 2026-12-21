#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Differential test for the media libraries:
#   tests/run.sh <outdir>
#
# Builds everything first (profile tables, replacements with and without
# configuration, emulated kernel shim, ABI probe and drivers), runs stock and
# replacement under run32/qemu-arm on the same inputs and compares stdout,
# exit status and the complete emulated kernel trace. It also checks the
# emulator's own answers against the kernel ABI, runs a no-configuration
# module against the stock normal behaviour and checks that media.conf keys
# take effect. Exit status 0 only if every check passes.
set -u
: "${RUN32:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
DEV=$REPO/devices/${MTKOSS_DEVICE:-ctyon-ct07}/media
OUT=${1:?usage: run.sh <outdir>}
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
STOCK_M4U=$MTKOSS_SYSROOT/system/lib/libm4u.so
[ -f "$STOCK_M4U" ] || STOCK_M4U=$MTKOSS_SYSROOT/system/vendor/lib/libm4u.so
STOCK_BWC=$MTKOSS_SYSROOT/system/lib/libbwc.so
[ -f "$STOCK_BWC" ] || STOCK_BWC=$MTKOSS_SYSROOT/system/vendor/lib/libbwc.so
for f in "$STOCK_M4U" "$STOCK_BWC"; do
    [ -f "$f" ] || { echo "missing stock library: $f"; exit 2; }
done

"$HERE/build.sh" "$OUT" || exit 1
FAIL=0
fail() {
    echo "FAIL $*"
    FAIL=1
}
pass() { echo "PASS $*"; }

mkdir -p "$OUT/mods/new" "$OUT/mods/noconfig" "$OUT/mods/override"
cp "$OUT/libm4u.so" "$OUT/libbwc.so" "$OUT/mods/new/"
cp "$OUT/libbwc.so" "$OUT/mods/noconfig/libbwc.so"
cp "$OUT/libbwc.override.so" "$OUT/mods/override/libbwc.so"

# ---- platform ABI and emulated kernel answers ------------------------------
"$RUN32" -E LD_PRELOAD="$OUT/libemu.so" "$OUT/answers" \
    >"$OUT/answers.out" 2>"$OUT/answers.trace"
cat >"$OUT/answers.expected" <<'EOF'
abi m4u=0x40046700,0xc0046704,0x40046705,0x4004670a,0x4004670b,0x40046717,0x4004671a,0x4004671d
abi m4u2=0x40046703,0x4004670e,0x4004670f,0x40046715,0x4004671b,0x4004671c
abi bwc=0x40084f18,0xc00c4f1c,0xc0384f1d,0x401c4f58
abi sizes m4u=28,20,24,24,20,8,51 bwc=8,12,56,28
abi paths=/proc/m4u /dev/MTK_SMI /sys/bus/platform/drivers/mem_bw_ctrl/concurrency_scenario /sys/bus/platform/drivers/ddr_type/ddr_type
abi ports=0,48,-1 scenarios=14,20 ovl=0xdd7c00
m4u open=fd
m4u alloc ret=0 mva_set=1
m4u alloc_zero ret=-1 errno=EINVAL
m4u alloc_fix0 ret=-1 errno=EINVAL
m4u alloc_fix ret=0 mva=0x80000000
m4u alloc_fix_overlap ret=-1 errno=EINVAL
m4u cache_match ret=0
m4u cache_mismatch ret=-1 errno=EPERM
m4u cache_invalid_all ret=-1 errno=EPERM
m4u dma_match ret=0
m4u dma_mismatch ret=-1 errno=EPERM
m4u config_port ret=0
m4u config_mau ret=-1 errno=ENOTTY
m4u config_tf ret=-1 errno=ENOTTY
m4u dump_pagetable ret=-1 errno=ENOTTY
m4u sec_init ret=-1 errno=EINVAL
m4u unknown ret=-1 errno=ENOTTY
m4u dealloc ret=0
m4u dealloc_again ret=-1 errno=EINVAL
smi open=fd
smi config_ok ret=0
smi config_bad ret=-1 errno=EPERM
smi info_set ret=0
smi info_get ret=0 sensor=640x480 ovl=0xdd7c00
smi mmdvfs_set ret=0 cmd_ret=0
smi mmdvfs_query_high ret=0 cmd_ret=5
smi mmdvfs_query_low ret=0 cmd_ret=3
smi mmdvfs_set_bad ret=0 cmd_ret=-1
smi mmdvfs_mmsys ret=0 cmd_ret=0x77
smi unknown ret=-1 errno=ENOTTY
ddr open=fd read=LPDDR3_1600
emi open=fd write=17
prop=0
EOF
if diff -u "$OUT/answers.expected" "$OUT/answers.out" >"$OUT/answers.diff"; then
    pass "platform ABI values and emulator answers"
else
    fail "platform ABI or emulator answers, see $OUT/answers.diff"
fi
for pat in \
    '^open /proc/m4u flags=0 -> fd=' \
    '^M4U ioctl ALLOC port=26 va=0x1000 size=4096 .* -> mva=' \
    '^M4U ioctl ALLOC port=26 va=0x0 size=0 -> -EINVAL$' \
    '^M4U ioctl cmd=0x4004671b -> -ENOTTY$' \
    '^M4U ioctl cmd=0x40046732 -> -EINVAL$' \
    '^M4U ioctl DEALLOC port=26 mva=0x10000000 -> 0$' \
    '^M4U ioctl DEALLOC port=26 mva=0x10000000 -> -EINVAL$' \
    '^open /dev/MTK_SMI flags=0 -> fd=' \
    '^SMI ioctl CONFIG scen=0 on=1 -> 0$' \
    '^SMI ioctl CONFIG scen=14 on=1 -> -1 (EPERM)$' \
    '^SMI ioctl INFO_GET .* ovl=14515200 -> 0$' \
    '^SMI ioctl MMDVFS type=1 scen=8 .* -> ret=5$' \
    '^SMI ioctl MMDVFS type=1 scen=0 .* -> ret=3$' \
    '^SMI ioctl cmd=0x40084f99 -> -ENOTTY$' \
    '^open /sys/bus/platform/drivers/ddr_type/ddr_type flags=0 -> fd=' \
    '^write fd=[0-9]* len=17 data="CON_SCE_NORMAL ON" -> 17$' \
    '^property_get "mtk.m4u.mau.enable" -> "0"$'; do
    grep -q -- "$pat" "$OUT/answers.trace" || fail "emulator trace missing '$pat'"
done

# ---- differential runs -----------------------------------------------------
run_one() { # prefix moddir driver scenario [qemu options...]
    local prefix=$1 moddir=$2 driver=$3 scen=$4
    shift 4
    local lp
    if [ "$moddir" = stock ]; then
        lp="/system/lib:/system/vendor/lib"
    else
        lp="$moddir:/system/lib:/system/vendor/lib"
    fi
    ( cd "$OUT" && timeout 30 "$RUN32" -E LD_PRELOAD="$OUT/libemu.so" \
        -E LD_LIBRARY_PATH="$lp" "$@" "$OUT/$driver" "$scen" ) \
        >"$OUT/$prefix.out" 2>"$OUT/$prefix.trace"
}

compare() { # case driver scenario [qemu options...]
    local name=$1 driver=$2 scen=$3
    shift 3
    local ok=1
    run_one "$name.stock" stock "$driver" "$scen" "$@"
    local r1=$?
    run_one "$name.new" "$OUT/mods/new" "$driver" "$scen" "$@"
    local r2=$?
    if [ $r1 -ne 0 ] || [ $r2 -ne 0 ]; then
        fail "$name: driver exit stock=$r1 new=$r2"
        return
    fi
    for kind in out trace; do
        if ! diff -u "$OUT/$name.stock.$kind" "$OUT/$name.new.$kind" \
            >"$OUT/$name.$kind.diff"; then
            fail "$name: $kind differs, see $OUT/$name.$kind.diff"
            ok=0
        fi
    done
    if [ $ok -eq 1 ]; then pass "$name ($*)"; fi
}

# libm4u
compare m4u_normal m4u_t normal
compare m4u_openfail m4u_t openfail -E EMU_M4U_FAIL_OPEN=1
compare m4u_allocfail m4u_t allocfail -E EMU_M4U_FAIL_ALLOC=1
compare m4u_deallocfail m4u_t deallocfail -E EMU_M4U_FAIL_DEALLOC=1

# libbwc
compare bwc_normal bwc_t normal
compare bwc_setget bwc_t setget
compare bwc_change bwc_t change
compare bwc_change_fail_config bwc_t change -E EMU_SMI_FAIL_CONFIG=1
compare bwc_ddr bwc_t ddr
for ddr in LPDDR3_1600 LPDDR2_1066 LPDDR2 DDR3 LPDDR3 mDDR HBM; do
    compare "bwc_ddr_$ddr" bwc_t ddr -E EMU_DDR_TYPE=$ddr
done
compare bwc_ddr_openfail bwc_t ddr -E EMU_FAIL_DDR_OPEN=1
compare bwc_ctrl bwc_t ctrl
compare bwc_ctrl_fail_config bwc_t ctrl -E EMU_SMI_FAIL_CONFIG=1
compare bwc_ctrl_fail_membw_open bwc_t ctrl -E EMU_FAIL_MEMBW_OPEN=1
compare bwc_ctrl_fail_smi_open bwc_t ctrl -E EMU_FAIL_SMI_OPEN=1
compare bwc_setget_fail_smi_open bwc_t setget -E EMU_FAIL_SMI_OPEN=1
compare bwc_mmdvfs bwc_t mmdvfs
compare bwc_mmdvfs_fail bwc_t mmdvfs -E EMU_SMI_FAIL_MMDVFS=1
compare bwc_helpers bwc_t helpers

# ---- no configuration file at all -----------------------------------------
[ -f "$OUT/config/media.conf" ] || fail "device media.conf not installed"
if ls "$OUT/noconfig"/*.conf >/dev/null 2>&1; then
    fail "no-configuration directory contains a configuration file"
else
    pass "no configuration: test directory is empty"
fi
run_one bwc_setget.noconfig "$OUT/mods/noconfig" bwc_t setget
rc=$?
if [ $rc -ne 0 ]; then
    fail "noconfig: driver exited $rc"
else
    for kind in out trace; do
        if diff -u "$OUT/bwc_setget.stock.$kind" "$OUT/bwc_setget.noconfig.$kind" \
            >"$OUT/noconfig.$kind.diff"; then
            pass "no configuration: $kind matches stock with platform defaults"
        else
            fail "noconfig: $kind differs from stock, see $OUT/noconfig.$kind.diff"
        fi
    done
fi

# ---- runtime configuration keys take effect --------------------------------
cat >"$OUT/override/media.conf" <<'EOF'
monitor_smi_bw_state = 12345
monitor_hwc_max_pixel = 54321
EOF
run_one bwc_override1 "$OUT/mods/override" bwc_t normal
if grep -q '^monitor state=12345 query=12345 ctorstate=-1$' "$OUT/bwc_override1.out"; then
    pass "configuration: monitor_smi_bw_state overrides the state and query values"
else
    fail "configuration: monitor_smi_bw_state override not seen"
fi
cat >"$OUT/override/media.conf" <<'EOF'
monitor_smi_bw_state = 0
monitor_hwc_max_pixel = 54321
EOF
run_one bwc_override2 "$OUT/mods/override" bwc_t normal
if grep -q '^monitor state=0 query=54321 ctorstate=-1$' "$OUT/bwc_override2.out"; then
    pass "configuration: monitor_hwc_max_pixel is used when the state is zero"
else
    fail "configuration: monitor_hwc_max_pixel fallback not seen"
fi

if [ "$FAIL" = 0 ]; then
    echo "RESULT: PASS"
else
    echo "RESULT: FAIL"
fi
exit "$FAIL"
