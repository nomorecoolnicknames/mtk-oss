#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# run_hwm.sh - libhwm differential test: the stock blob against the open
# replacement, driven through the same scripted scenario on the same seeded
# NVRAM tree under the same emulated kernel (hwm_sandbox.c).
#
# Compares, byte for byte: everything the library printed (stdout), the
# emulated-kernel log (opens, reads, writes, ioctl numbers and argument
# bytes, log priorities and messages, FileOp calls), and the record files
# the write paths leave behind.  Three fault modes: none, a failing record
# read (EIO), a failing record write (ENOSPC).
#
# Both sides link the same stock libnvram (LD_LIBRARY_PATH=/system/lib) so
# the only variable is libhwm itself; the open-libhwm + open-libnvram
# pairing is covered end to end by run_daemon.sh.
#
# One command, no arguments, non-zero exit on any difference.
# Run:  bash tests/run_hwm.sh   (BUILD_DIR must be set, as in run.sh)
set -u
here=$(cd "$(dirname "$0")" && pwd)
repo=$(dirname "$here")
: "${RUN32:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
out=${BUILD_DIR:?set BUILD_DIR or run tests/run.sh <outdir>}
run32=$RUN32
results=$out/results
pass=0
fail=0

check() {
    if [ "$1" = 0 ]; then echo "PASS  $2"; pass=$((pass + 1))
    else echo "FAIL  $2"; fail=$((fail + 1)); fi
}

mkdir -p "$out/build" "$results"
if [ ! -f "$out/build/t_hwm" ] || [ ! -f "$out/build/libhwm.so" ]; then
    bash "$here/build.sh" "$out" || exit 1
fi

# ro.hardware for the shim: the value setup_scenario.sh used to name the
# fstab file it installed (device nvram.conf, platform default mt6735).
CONF=$out/config/nvram.conf
hw=$(sed -n "s/^[[:space:]]*hardware[[:space:]]*=[[:space:]]*//p" "$CONF" 2>/dev/null | tail -1 \
    | sed 's/[[:space:]]*$//')
[ -n "$hw" ] || hw=mt6735

stock_lib=$MTKOSS_SYSROOT/system/lib/libhwm.so
repl_lib=$out/build/libhwm.so
stock_custom=$MTKOSS_SYSROOT/system/lib/libcustom_nvram.so
[ -f "$stock_lib" ] || { echo "no stock libhwm.so"; exit 2; }

# Seed tree: every record file present with non-default bytes and a valid
# checksum, the version file matching the table (t_populate "new").
base=$results/hwm.base
rm -rf "$base"
"$here/setup_scenario.sh" "$base" >/dev/null
NVRAM_ROOT="$base" "$run32" "$out/build/t_populate" "$stock_custom" new >/dev/null 2>&1

tree_sums() { # <tree>
    ( cd "$1" && find . \( -type f -o -type l \) -print | LC_ALL=C sort | \
      while read -r f; do
          if [ -f "$f" ]; then md5sum "$f"; else echo "link $f -> $(readlink "$f")"; fi
      done )
}

run_side() { # <mode> <side> <lib>
    local mode=$1 side=$2 lib=$3
    local tree=$results/hwm.$mode.$side
    local log=$results/hwm.$mode.$side.log
    rm -rf "$tree"
    cp -a "$base" "$tree"
    rm -f "$log"
    if [ "$mode" = none ]; then
        HWM_ROOT="$tree" HWM_LOG="$log" HWM_HARDWARE="$hw" HWM_PIN_TIME=1765430400 \
            "$run32" -E "LD_LIBRARY_PATH=/system/lib" \
            "$out/build/t_hwm" "$lib" >"$results/hwm.$mode.$side.out" 2>&1
    else
        HWM_ROOT="$tree" HWM_LOG="$log" HWM_FAULT="$mode" HWM_HARDWARE="$hw" \
            HWM_PIN_TIME=1765430400 \
            "$run32" -E "LD_LIBRARY_PATH=/system/lib" \
            "$out/build/t_hwm" "$lib" >"$results/hwm.$mode.$side.out" 2>&1
    fi
    echo "status=$?" >>"$results/hwm.$mode.$side.out"
    tree_sums "$tree" >"$results/hwm.$mode.$side.sums"
}

for mode in none read write; do
    run_side "$mode" stock "$stock_lib"
    run_side "$mode" repl "$repl_lib"

    cmp -s "$results/hwm.$mode.stock.out" "$results/hwm.$mode.repl.out"
    check $? "hwm/$mode: stdout identical (returns, output buffers, record file dumps)"

    cmp -s "$results/hwm.$mode.stock.log" "$results/hwm.$mode.repl.log"
    check $? "hwm/$mode: kernel log identical (opens, ioctls+args, log prios, FileOp)"

    cmp -s "$results/hwm.$mode.stock.sums" "$results/hwm.$mode.repl.sums"
    check $? "hwm/$mode: tree identical (record files, version file)"
done

# The scenario must actually have exercised the interesting paths; a test
# that passes because both sides did nothing proves nothing.  Which sensor
# nodes exist comes from the effective sensor_nodes list -- the device
# conf's override, else the platform default -- the same list
# setup_scenario.sh created the test world from.  The gsensor driver name
# comes from the platform header's behavior model (nvram_kernel.h).
# shellcheck source=/dev/null
. "$here/device_env.sh"
sensor_nodes=$(nvram_cfg_get "$(nvram_conf)" sensor_nodes \
    "$(nvram_plat_str NVRAM_DEFAULT_SENSOR_NODES '/dev/gsensor /dev/gyroscope /dev/als_ps')")
gsensor_model=$(grep -oE 'NVRAM_GSENSOR_MODEL_[A-Z0-9]+' "$NVRAM_PLAT/nvram_kernel.h" | head -1)
case $gsensor_model in
    *MIR3DA)  gsensor_driver=mir3da ;;
    *MC3410)  gsensor_driver=mc3410-new ;;
    *)        gsensor_driver="gsensor driver" ;;
esac

grep -q 'gsensor_open ret=0 fd=[0-9]' "$results/hwm.none.stock.out"
check $? "hwm: gsensor node opened ($gsensor_driver built in this kernel)"
if echo " $sensor_nodes " | grep -q ' /dev/gyroscope '; then
    grep -q 'gyroscope_open ret=0' "$results/hwm.none.stock.out"
    check $? "hwm: gyroscope open succeeds (node in the effective sensor_nodes)"
else
    grep -q 'gyroscope_open ret=-2 fd=-1' "$results/hwm.none.stock.out"
    check $? "hwm: gyroscope open fails ENOENT (no gyroscope driver in defconfig)"
fi
if echo " $sensor_nodes " | grep -q ' /dev/als_ps '; then
    grep -qE 'alsps_open ret=[0-9]' "$results/hwm.none.stock.out"
    check $? "hwm: alsps open succeeds (als_ps in the effective sensor_nodes)"
else
    grep -q 'alsps_open ret=-1' "$results/hwm.none.stock.out"
    check $? "hwm: alsps open fails (no als_ps driver in defconfig)"
fi
grep -q 'ioctl gsensor SET_CALI args=' "$results/hwm.none.stock.log"
check $? "hwm: SET_CALI ioctl reached the emulated $gsensor_driver with 12 argument bytes"
grep -q 'ioctl gsensor GET_CALI' "$results/hwm.none.stock.log"
check $? "hwm: GET_CALI ioctl reached the emulated $gsensor_driver"
grep -q 'FileOp_BackupToBinRegion_All' "$results/hwm.none.stock.log"
check $? "hwm: write paths called FileOp_BackupToBinRegion_All"
grep -q 'fault=read' "$results/hwm.read.stock.log"
check $? "hwm/read: the read fault was actually injected"
grep -q 'fault=write' "$results/hwm.write.stock.log"
check $? "hwm/write: the write fault was actually injected"
grep -q 'nvram read = 5(' "$results/hwm.read.stock.out"
check $? "hwm/read: the read error path printed (EIO=5)"
grep -q 'nvram write = 28(' "$results/hwm.write.stock.out"
check $? "hwm/write: the write error path printed (ENOSPC=28)"

echo
echo "passed $pass, failed $fail"
[ "$fail" = 0 ]
