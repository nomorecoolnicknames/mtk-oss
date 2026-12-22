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
#
# All of it runs once for the 32-bit libraries, in <outdir>, and at the same
# time once for the 64-bit ones, in <outdir>/arm64, when the phone has them.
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

stock_lib() { # libdir name
    local f=$MTKOSS_SYSROOT/system/$1/$2
    [ -f "$f" ] || f=$MTKOSS_SYSROOT/system/vendor/$1/$2
    echo "$f"
}

if [ -z "${MEDIA_TEST_BITS:-}" ]; then
    if [ ! -f "$(stock_lib lib64 libbwc.so)" ] || [ ! -f "$(stock_lib lib64 libm4u.so)" ]; then
        echo "no 64-bit stock libraries: 32-bit only"
        MEDIA_TEST_BITS=32 exec bash "$0" "$OUT"
    fi
    mkdir -p "$OUT/arm64"
    MEDIA_TEST_BITS=64 bash "$0" "$OUT/arm64" >"$OUT/arm64.log" 2>&1 &
    pid64=$!
    echo "== 32-bit"
    MEDIA_TEST_BITS=32 bash "$0" "$OUT"
    rc32=$?
    wait "$pid64"
    rc64=$?
    echo "== 64-bit"
    cat "$OUT/arm64.log"
    [ "$rc32" = 0 ] && [ "$rc64" = 0 ]
    exit
fi

LIB=lib
if [ "$MEDIA_TEST_BITS" = 64 ]; then
    RUN32=${RUN64:?source tools/emu/env.sh first}
    LIB=lib64
fi
STOCK_M4U=$(stock_lib $LIB libm4u.so)
STOCK_BWC=$(stock_lib $LIB libbwc.so)
for f in "$STOCK_M4U" "$STOCK_BWC"; do
    [ -f "$f" ] || { echo "missing stock library: $f"; exit 2; }
done

"$HERE/build.sh" "$OUT" || exit 1
PLAT=$(cat "$OUT/platform-dir")
for f in media-answers.expected media-answers.trace.pats media-ddr-types; do
    [ -f "$PLAT/$f" ] || { echo "missing platform test data: $PLAT/$f"; exit 2; }
done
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
if [ "$MEDIA_TEST_BITS" = 64 ]; then
    # The structures that hold a user address (platform/*/media_m4u.h).
    sed 's/^abi sizes m4u=28,20,24,/abi sizes m4u=40,24,32,/' "$PLAT/media-answers.expected" \
        >"$OUT/answers.expected"
else
    cp "$PLAT/media-answers.expected" "$OUT/answers.expected"
fi
if diff -u "$OUT/answers.expected" "$OUT/answers.out" >"$OUT/answers.diff"; then
    pass "platform ABI values and emulator answers"
else
    fail "platform ABI or emulator answers, see $OUT/answers.diff"
fi
while IFS= read -r pat; do
    [ -n "$pat" ] || continue
    grep -q -- "$pat" "$OUT/answers.trace" || fail "emulator trace missing '$pat'"
done <"$PLAT/media-answers.trace.pats"

# ---- stock scenario numbers -------------------------------------------------
# Where the platform kernel numbers the SMI scenarios differently from the
# kernel of the stock library, check the conversion list by name against the
# header of that older kernel line.
STOCK_ABI=
if grep -q 'define MEDIA_BWC_STOCK_SCENARIOS' "$PLAT/media_bwc.h"; then
    STOCK_ABI=1
    OLD=$REPO/platform/mt6735-k3.18/media_bwc.h
    sed -n '/define MEDIA_BWC_STOCK_SCENARIOS/,/^$/s/^ *X(\([0-9]*\), \([A-Z0-9_]*\)).*/\2 \1/p' \
        "$PLAT/media_bwc.h" |
        sort >"$OUT/scenarios.list"
    sed -n 's/^ *MEDIA_SMI_BWC_SCEN_\([A-Z0-9_]*\) = \([0-9]*\).*/\1 \2/p' "$OLD" |
        grep -v '^CNT ' | sort >"$OUT/scenarios.old"
    if [ -s "$OUT/scenarios.old" ] && diff "$OUT/scenarios.old" "$OUT/scenarios.list" \
        >"$OUT/scenarios.diff"; then
        pass "stock scenario numbers match the 3.18 kernel header"
    else
        fail "stock scenario numbers, see $OUT/scenarios.diff"
    fi
fi

# ---- differential runs -----------------------------------------------------
run_one() { # prefix moddir driver scenario [qemu options...]
    local prefix=$1 moddir=$2 driver=$3 scen=$4
    shift 4
    local lp abi=
    if [ "$moddir" = stock ]; then
        # The stock library may speak the ABI of an older kernel (emu.c).
        [ -n "$STOCK_ABI" ] && abi="-E EMU_STOCK_ABI=1"
        lp="/system/$LIB:/system/vendor/$LIB"
    else
        lp="$moddir:/system/$LIB:/system/vendor/$LIB"
    fi
    ( cd "$OUT" && timeout 30 "$RUN32" -E LD_PRELOAD="$OUT/libemu.so" \
        -E LD_LIBRARY_PATH="$lp" $abi "$@" "$OUT/$driver" "$scen" ) \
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
for ddr in $(cat "$PLAT/media-ddr-types"); do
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

if [ -n "$STOCK_ABI" ]; then
    # Why the conversion exists: this kernel refuses the stock command.
    STOCK_ABI=
    run_one bwc_mmdvfs.stock-raw stock bwc_t mmdvfs
    STOCK_ABI=1
    if grep -q 'SMI ioctl cmd=0x401c4f58 -> -ENOTTY' "$OUT/bwc_mmdvfs.stock-raw.trace" &&
        ! grep -q 'cmd=0x401c4f58' "$OUT/bwc_mmdvfs.new.trace"; then
        pass "the platform kernel refuses the stock MMDVFS command, not ours"
    else
        fail "MMDVFS command size, see $OUT/bwc_mmdvfs.stock-raw.trace"
    fi
fi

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
