#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Differential test entry point: builds the replacement and runs the stock
# binaries and the replacement over the same emulated kernel, then audits the
# emulated kernel answers against the platform header's kernel citations.
# Usage: tests/run.sh <outdir>
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
: "${RUN32:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
OUT=${1:?usage: run.sh <outdir>}
export BUILD_DIR="$OUT"
RESULTS=$OUT/results
mkdir -p "$OUT" "$RESULTS"

check() { # <status-command-status> <message>
    if [ "$1" = 0 ]; then
        echo "PASS  $2"
        return 0
    fi
    echo "FAIL  $2"
    FAIL=1
    return 1
}

for f in system/lib/libnvram.so system/lib/libcustom_nvram.so \
         system/lib/libnvramagentclient.so system/bin/nvram_daemon \
         system/bin/nvram_agent_binder; do
    [ -f "$MTKOSS_SYSROOT/$f" ] || { echo "no stock file $MTKOSS_SYSROOT/$f"; exit 2; }
done

bash "$HERE/build.sh" "$OUT" || exit 1
FAIL=0
run_step() { # <name> <script>
    local name=$1 script=$2
    echo "== $name"
    bash "$script" >"$RESULTS/$name.log" 2>&1
    local rc=$?
    grep -E '^(PASS|FAIL|passed)' "$RESULTS/$name.log" | tail -80
    if [ "$rc" != 0 ]; then
        echo "FAIL  $name (see $RESULTS/$name.log)"
        FAIL=1
    fi
}

run_step diff "$HERE/run_diff.sh"
run_step defaults "$HERE/run_defaults.sh"
run_step matrix "$HERE/run_matrix.sh"
run_step faults "$HERE/run_faults.sh"
run_step loss2 "$HERE/nvram-loss2.sh"
run_step misc "$HERE/run_misc.sh"
run_step exports "$HERE/run_exports.sh"
run_step restore "$HERE/run_restore.sh"
run_step daemon "$HERE/run_daemon.sh"
run_step agent "$HERE/run_agent.sh"
run_step hwm "$HERE/run_hwm.sh"

# Audit of the emulated kernel: each answer below is what the kernel does at
# the line cited in platform/mt6735-k3.18/nvram_kernel.h.
echo "== emulated kernel answers"
audit_tree=$RESULTS/audit.tree
"$HERE/setup_scenario.sh" "$audit_tree" >/dev/null
[ -f "$audit_tree/sys/class/BOOT/BOOT/boot/boot_mode" ] &&
    [ "$(stat -c %a "$audit_tree/sys/class/BOOT/BOOT/boot/boot_mode")" = 644 ] &&
    [ "$(cat "$audit_tree/sys/class/BOOT/BOOT/boot/boot_mode")" = 0 ]
check $? "boot_mode sysfs exists 0644 with NORMAL_BOOT=0 (mt_boot_common.c:144,192-205)"
[ -e "$audit_tree/dev/mtk-adc-cali" ]
check $? "AUXADC node exists (mt_auxadc.c:1706-1709)"
[ -e "$audit_tree/dev/gsensor" ] && [ ! -e "$audit_tree/dev/gyroscope" ] &&
    [ ! -e "$audit_tree/dev/als_ps" ]
check $? "only the mir3da gsensor node exists (arm64 defconfig:225-229)"
[ -L "$audit_tree/data/nvram" ] &&
    [ "$(readlink "$audit_tree/data/nvram")" = "../nvdata" ]
check $? "data nvram is a symlink to nvdata"

grep -q 'info type=4 flags=0x400 .* erasesize=0x20000 writesize=0x200 oobsize=0' \
    "$RESULTS/misc.boot.stock.out" &&
    grep -q '^GetDeviceInfo(backup)=1$' "$RESULTS/misc.boot.stock.out"
check $? "MEMGETINFO returns the dumchar fields (dumchar.c:617-627)"
grep -q '^ioctl MEMERASE start=131072 len=131072$' "$RESULTS/misc.erase.stock.log" &&
    grep -q '^EraseDeviceBlock(backup, 0x20000+0x20000)=1$' "$RESULTS/misc.erase.stock.out" &&
    python3 -c 'import sys; d=open(sys.argv[1],"rb").read()[0x20000:0x40000]; sys.exit(0 if d and all(b==0xff for b in d) else 1)' \
        "$RESULTS/misc.erase.stock/dev/block/mmcblk0p2"
check $? "MEMERASE 0xFF-fills the range and returns 512 (dumchar.c:628-698)"
grep -q 'ioctl adc 0x40046b01 36 bytes:' "$RESULTS/daemon.fresh.stock.log" &&
    grep -q 'ioctl adc 0x40046b02 36 bytes:' "$RESULTS/daemon.fresh.stock.log" &&
    grep -q 'ioctl adc 0x40046b03 4 bytes:' "$RESULTS/daemon.fresh.stock.log"
check $? "AUXADC ioctls copy 36/36/4 bytes (mt_auxadc.c:557-594)"
grep -q 'ioctl gsensor 0x400c8506' "$RESULTS/daemon.fresh.stock.log"
check $? "gsensor set-cali ioctl answered 0 (mir3da_cust.c:741-769)"

# libhwm emulation (tests/hwm_sandbox.c), audited against the same kernel
grep -q 'ioctl gsensor SET_CALI args=[0-9a-f]\{24\}' "$RESULTS/hwm.none.stock.log" &&
    grep -q 'ioctl gsensor GET_CALI -> {1000, -1000, 12345}' "$RESULTS/hwm.none.stock.log"
check $? "mir3da SET_CALI/GET_CALI move 12 bytes (mir3da_cust.c:741-797)"
grep -q 'ioctl gsensor req=0x400c8604 -> -1 EINVAL' "$RESULTS/hwm.none.stock.log" &&
    grep -q 'ioctl gsensor req=0x40048412 -> -1 EINVAL' "$RESULTS/hwm.none.stock.log"
check $? "unknown gsensor ioctls return -EINVAL (mir3da_cust.c:804-805)"
grep -q 'open /dev/gyroscope flags=0 -> -1' "$RESULTS/hwm.none.stock.log" &&
    grep -q 'open /dev/als_ps flags=0 -> -1' "$RESULTS/hwm.none.stock.log"
check $? "gyroscope/als_ps nodes absent, open fails ENOENT (ct07_go_defconfig:227,229)"
grep -q '^  history record at 16524288: 7b7b5a5a0100000012' "$RESULTS/misc.logs.stock.out" &&
    grep -q '^  history record at 16646144: 7b7b5a5a0000000013' "$RESULTS/misc.logs.stock.out" &&
    grep -q '^  misc record on misc at 804864: 4e56524d0100000023' "$RESULTS/misc.logs.stock.out"
check $? "journal lands on the device geometry pages (SPEC.md journal geometry)"

echo
if [ "$FAIL" = 0 ]; then
    echo "all tests passed"
else
    echo "SOME TESTS FAILED"
fi
exit "$FAIL"
