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

# shellcheck source=/dev/null
. "$HERE/device_env.sh"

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
         system/lib/libnvramagentclient.so system/bin/nvram_daemon; do
    [ -f "$MTKOSS_SYSROOT/$f" ] || { echo "no stock file $MTKOSS_SYSROOT/$f"; exit 2; }
done
# The binder agent is not shipped by every phone: the M5c has no
# nvram_agent_binder (its nvram_daemon is a oneshot and no rc publishes
# NvRAMAgentService), so the agent step has no stock counterpart there.
HAVE_AGENT=1
[ -f "$MTKOSS_SYSROOT/system/bin/nvram_agent_binder" ] || HAVE_AGENT=0

# Same host limitation as components/audio/tests/run.sh: 32-bit bionic stores
# a thread id in the 16-bit owner field of pthread_mutex_t and aborts at the
# first mutex lock when the host tid exceeds 65535, so on a host whose PID
# counter is above 65535 every run -- stock blob and replacement alike -- dies
# before doing anything, and identical deaths would look like a pass.
check_host_pid() {
    local last
    last=$(cat /proc/sys/kernel/ns_last_pid 2>/dev/null) || return 0
    [ -n "$last" ] || return 0
    [ "$last" -le 65535 ] && return 0
    echo "host pid counter is at $last, above the 65535 that 32-bit bionic accepts"
    echo "every guest would abort at its first mutex lock instead of running the scenario"
    echo "run this suite while the host PID counter is below 65535 (see docs/TESTING.md)"
    return 1
}
check_host_pid || exit 2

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
if [ "$HAVE_AGENT" = 1 ]; then
    run_step agent "$HERE/run_agent.sh"
else
    echo "SKIP  agent: no stock system/bin/nvram_agent_binder on this device"
fi
run_step hwm "$HERE/run_hwm.sh"

# Audit of the emulated kernel: each answer below is what the kernel does at
# the line cited in platform/$MTKOSS_PLATFORM_DIR/nvram_kernel.h.
kernel=${MTKOSS_KERNEL_VERSION:-3.18}
echo "== emulated kernel answers"
if [ "$kernel" = 3.18 ]; then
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
            "$RESULTS/misc.erase.stock/dev/block/mmcblk0p$NVRAM_NVRAM_PART"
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
else
    # Kernel 4.9: citations are platform/mt6735-k4.9/nvram_kernel.h.
    audit_tree=$RESULTS/audit.tree
    "$HERE/setup_scenario.sh" "$audit_tree" >/dev/null
    [ -f "$audit_tree/sys/class/BOOT/BOOT/boot/boot_mode" ] &&
        [ "$(stat -c %a "$audit_tree/sys/class/BOOT/BOOT/boot/boot_mode")" = 644 ] &&
        [ "$(cat "$audit_tree/sys/class/BOOT/BOOT/boot/boot_mode")" = 0 ]
    check $? "boot_mode sysfs exists 0644 with NORMAL_BOOT=0 (mtk_boot_common.c:170,191)"
    [ -e "$audit_tree/dev/mtk-adc-cali" ]
    check $? "AUXADC node exists (mtk_auxadc.c:155,1746-1762)"
    [ -e "$audit_tree/dev/gsensor" ] && [ -e "$audit_tree/dev/als_ps" ] &&
        [ ! -e "$audit_tree/dev/gyroscope" ]
    check $? "gsensor and als_ps nodes exist, no gyroscope (m5c_defconfig:1450,1452,1404; mc3410.c:3257-3259; stk3x1x.c:4867)"
    [ -L "$audit_tree/data/nvram" ] &&
        [ "$(readlink "$audit_tree/data/nvram")" = "../nvdata" ]
    check $? "data nvram is a symlink to nvdata"

    # MEMGETINFO/MEMERASE are a modeled superset on this kernel: no driver in
    # the 4.9 tree answers them for the NVRAM partitions (the 3.18 dum-char
    # driver is absent; only drivers/mtd/mtdchar.c:712,726 implements them,
    # and no MTD chip or char driver is enabled, m5c_defconfig:1097-1161).
    # The test world keeps the 3.18 emulation so stock and replacement see
    # identical answers and the differential comparison stays valid, but on
    # the phone these ioctls would fail and the blob's fallback is unknown --
    # settle with an on-phone adb run. Hence NOTE lines, not PASSes.
    if grep -q 'info type=4 flags=0x400 ' "$RESULTS/misc.boot.stock.out" &&
        grep -q '^GetDeviceInfo(backup)=1$' "$RESULTS/misc.boot.stock.out"; then
        echo "NOTE  MEMGETINFO geometry comes from the emulated dum-char answer, not"
        echo "      from this 4.9 kernel (mtdchar.c:712 only, no MTD chip driver"
        echo "      enabled, m5c_defconfig:1097-1161); on-phone behavior unknown"
    else
        check 1 "MEMGETINFO geometry line missing from misc.boot.stock.out"
    fi
    if grep -q '^ioctl MEMERASE start=131072 len=131072$' "$RESULTS/misc.erase.stock.log" &&
        grep -q '^EraseDeviceBlock(backup, 0x20000+0x20000)=1$' "$RESULTS/misc.erase.stock.out"; then
        echo "NOTE  MEMERASE 0xFF-fill is the emulated dum-char answer, not this 4.9"
        echo "      kernel's (mtdchar.c:726 only, no MTD chip driver enabled);"
        echo "      on-phone behavior unknown"
    else
        check 1 "MEMERASE emulation log line missing from misc.erase.stock.log"
    fi
    grep -q 'ioctl adc 0x40046b01 36 bytes:' "$RESULTS/daemon.fresh.stock.log" &&
        grep -q 'ioctl adc 0x40046b02 36 bytes:' "$RESULTS/daemon.fresh.stock.log" &&
        grep -q 'ioctl adc 0x40046b03 4 bytes:' "$RESULTS/daemon.fresh.stock.log"
    check $? "AUXADC ioctls copy 36/36/4 bytes (mtk_auxadc.c:587-613)"
    grep -q 'ioctl gsensor 0x400c8506' "$RESULTS/daemon.fresh.stock.log"
    check $? "gsensor set-cali ioctl reached the mc3410 handler (mc3410.c:2899-2923)"

    # libhwm emulation (tests/hwm_sandbox.c), mc3410-new model: SET_CALI
    # accumulates into the driver's software calibration and GET_CALI returns
    # it, so with the single SET_CALI this scenario issues, GET must echo the
    # exact 12 argument bytes.
    python3 - "$RESULTS/hwm.none.stock.log" <<'EOF'
import re, struct, sys
log = open(sys.argv[1]).read()
m = re.search(r'SET_CALI args=([0-9a-f]{24})', log)
g = re.search(r'GET_CALI -> \{(-?\d+), (-?\d+), (-?\d+)\}', log)
if not m or not g:
    sys.exit(1)
sent = struct.unpack('<3i', bytes.fromhex(m.group(1)))
got = tuple(int(x) for x in g.groups())
sys.exit(0 if sent == got else 1)
EOF
    check $? "mc3410 SET_CALI accumulates, GET_CALI returns it (mc3410.c:2914-2916,2943-2945)"
    grep -q 'ioctl gsensor req=0x400c8604 -> -1 ENOTTY' "$RESULTS/hwm.none.stock.log" &&
        grep -q 'ioctl gsensor req=0x40048412 -> -1 ENOTTY' "$RESULTS/hwm.none.stock.log"
    check $? "unknown gsensor ioctls return ENOTTY (mc3410.c:3101-3104, fs/ioctl.c:44-45)"
    grep -q 'open /dev/gyroscope flags=0 -> -1' "$RESULTS/hwm.none.stock.log" &&
        grep -qE 'open /dev/als_ps flags=0 -> [0-9]+' "$RESULTS/hwm.none.stock.log"
    check $? "gyroscope node absent, als_ps present (m5c_defconfig:1404,1452; stk3x1x.c:4867)"
    grep -q '^  history record at 16524288: 7b7b5a5a0100000012' "$RESULTS/misc.logs.stock.out" &&
        grep -q '^  history record at 16646144: 7b7b5a5a0000000013' "$RESULTS/misc.logs.stock.out" &&
        grep -qE '^  misc record on misc at [0-9]+: 4e56524d' "$RESULTS/misc.logs.stock.out"
    check $? "journal records carry the magics; addresses follow the test-world partition geometry (M5c sizes are placeholders, see NOTES.md)"
fi

echo
if [ "$FAIL" = 0 ]; then
    echo "all tests passed"
else
    echo "SOME TESTS FAILED"
fi
exit "$FAIL"
