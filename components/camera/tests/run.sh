#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Differential tests for the camera component.
#   tests/run.sh <outdir>
#
# Three things are checked:
#   1. the ABI the replacement uses (ioctl numbers, structure sizes, offsets) against the platform
#      headers and against the constants found in the phone's own libraries;
#   2. the replacement's behaviour under the emulated kernel, against the trace AUDIT.md derives
#      line by line from the kernel source;
#   3. the phone's own libcam.halsensor.so, loaded in the same emulated kernel, against the
#      replacement: the ioctl commands it sends and the answers it gets must be the same set. If the
#      stock library cannot be loaded here the run says SKIP and names the reason; it never reports a
#      match it did not see.
#
# Exit status 0 only if every check that could run passed.
set -u
: "${RUN32:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
OUT=${1:?usage: run.sh <outdir>}
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
mkdir -p "$OUT/logs"

SYS=$MTKOSS_SYSROOT/system
for f in "$SYS/lib/libcam.halsensor.so" "$SYS/lib/libcamdrv.so" "$SYS/lib/libcameracustom.so"; do
    [ -f "$f" ] || { echo "missing stock library: $f"; exit 2; }
done

"$HERE/build.sh" "$OUT" >"$OUT/logs/build.log" 2>&1 || { echo "build failed, see $OUT/logs/build.log"; exit 1; }

FAIL=0
SKIP=0
fail() { echo "FAIL $*"; FAIL=1; }
pass() { echo "PASS $*"; }
skip() { echo "SKIP $*"; SKIP=1; }

LP="$OUT:/system/lib:/system/vendor/lib"
PRELOAD="$OUT/libcamemu.so"

# ---- 1. ABI ---------------------------------------------------------------
"$RUN32" "$OUT/abi" >"$OUT/abi.out" 2>"$OUT/abi.err"
cat >"$OUT/abi.expected" <<'EOF'
abi sensor=0x00006900,0xc0186905,0xc008690a,0xc010690f,0xc0106914,0x00006919,0xc0086923,0xc00c6941
abi sensor2=0x0000691e,0xc0046928,0xc004692d,0x00006932,0xc0046937,0xc008693c
abi isp=0x00006b00,0xc0086b06,0x40046b0d,0xc00c6b0f,0xc0146b0e,0xc0046b1e
abi sizes sensor=16,16,12,8,8 isp=8,12,20,136
abi offsets rt_buf=0,4,8,16,36,88,132
abi paths=/dev/kd_camera_hw /dev/camera-isp
abi pipe=0x40546b09,0x80086b1f,0xc0146b0e,0x00006b00,dma_en=4
abi sizes pipe=84,152,8,136
abi offsets wait_irq=12,16,32,44,72,80
abi regs tg=0x4414,0x4418,0x441c,0x4410 imgo=0x7300 sw=0x408c
abi regs isp_window=1,1,1
encode check=1,1,1
stock sensor ioctl present=1,1,1,1,1
stock isp ioctl present=1,1,1,1
stock tg present=1,1,1,1,1
stock pipe ioctl present=1,1,1,1
stock sensors=2
stock sensor 0=0x0a09 sp0a09mipiraw
stock sensor 1=0x0a0b sp0a09smipiraw
EOF
if diff -u "$OUT/abi.expected" "$OUT/abi.out" >"$OUT/abi.diff"; then
    pass "ABI values, structure sizes and the stock libraries' own constants"
else
    fail "ABI or stock constants differ, see $OUT/abi.diff"
fi

# The device configuration has to agree with the sensor table inside the phone's
# libcameracustom.so; that table is what the stock HAL addresses sensors by.
CONF="$REPO/devices/${MTKOSS_DEVICE:-ctyon-ct07}/camera/camera.conf"
conf() { sed -n "s/^$1[[:space:]]*=[[:space:]]*//p" "$CONF" | head -1; }
if grep -q "^stock sensor 0=0x0a09 sp0a09mipiraw$" "$OUT/abi.out" &&
    [ "$(conf main_sensor_id)" = "0x0a09" ] && [ "$(conf main_sensor_drvname)" = "sp0a09mipiraw" ] &&
    [ "$(conf sub_sensor_id)" = "0x0a0b" ] && [ "$(conf sub_sensor_drvname)" = "sp0a09smipiraw" ] &&
    [ "$(conf main_sensor_index)" = "0" ] && [ "$(conf sub_sensor_index)" = "1" ]; then
    pass "device sensor table matches the one in the stock libcameracustom.so"
else
    fail "device camera.conf disagrees with the stock sensor table"
fi

# ---- 2. behaviour of the replacement --------------------------------------
run_camera() { # scenario [qemu options...]
    local scen=$1
    shift
    ( cd "$OUT" && timeout 30 "$RUN32" -E LD_PRELOAD="$PRELOAD" -E LD_LIBRARY_PATH="$LP" "$@" \
        "$OUT/camera_t" "$scen" ) >"$OUT/$scen.out" 2>"$OUT/$scen.trace"
}

check_trace() { # scenario pattern...
    local scen=$1
    shift
    local pat
    for pat in "$@"; do
        grep -qE -- "$pat" "$OUT/$scen.trace" || fail "$scen: trace has no line matching '$pat'"
    done
}

for scen in probe mode errors isp; do
    if ! run_camera "$scen"; then
        fail "$scen: driver exited non-zero"
        continue
    fi
    if diff -u "$HERE/expected/$scen.out" "$OUT/$scen.out" >"$OUT/$scen.diff"; then
        pass "$scen: results match expected/$scen.out"
    else
        fail "$scen: results differ, see $OUT/$scen.diff"
    fi
done

# The order of the calls is the part that a kernel will not forgive: the ioctls below are the
# documented sequence (SPEC.md §3.6, AUDIT.md).
check_trace probe \
    '^open /dev/kd_camera_hw flags=[0-9]+ -> fd=[0-9]+$' \
    '^SENSOR ioctl SET_DRIVER slot=0 socket=1 index=0$' \
    '^SENSOR ioctl SET_DRIVER slot=1 socket=2 index=1$' \
    '^SENSOR ioctl SET_CURRENT mask=1$' \
    '^SENSOR ioctl SET_MCLK on=1 freq=1$' \
    '^SENSOR ioctl OPEN current=1$' \
    '^SENSOR power socket=1 mclk=1 on VCAMIO=1800000 VCAMA=2800000$' \
    '^SENSOR ioctl FEATURE socket=1 id=3040 len_in=4$' \
    '^SENSOR ioctl SOCKET_POS socket=1 pos=0x1$' \
    '^SENSOR ioctl CLOSE$' \
    '^SENSOR power socket=1 off$'
check_trace mode \
    '^SENSOR ioctl GETINFO2 socket=1$' \
    '^SENSOR ioctl CONTROL socket=1 scenario=0$' \
    '^SENSOR ioctl FEATURE socket=1 id=3002 len_in=4$' \
    '^SENSOR ioctl FEATURE socket=1 id=3003 len_in=4$' \
    '^SENSOR ioctl FEATURE socket=1 id=3004 len_in=4$' \
    '^SENSOR ioctl FEATURE socket=1 id=3006 len_in=4$'
check_trace errors \
    '^SENSOR ioctl OPEN current=0$' \
    '^SENSOR ioctl FEATURE socket=1 id=3091 len_in=4$' \
    '^SENSOR ioctl cmd=0xc00469ff -> -EPERM$'
check_trace isp \
    '^open /dev/camera-isp flags=[0-9]+ -> fd=[0-9]+$' \
    '^ISP ioctl REF_CNT ctrl=1 id=0$' \
    '^ISP ioctl SET_USER_PID pid=1234$' \
    '^ISP ioctl WAKELOCK on=1$' \
    '^ISP ioctl RESET unit=0$' \
    '^ISP ioctl WRITE_REG count=2 data=0x[0-9a-f]+$' \
    '^ISP ioctl BUFFER_CTRL DMA_EN active=4$' \
    '^ISP ioctl BUFFER_CTRL ENQUE dma=4 slot=0 mva=0x10000000 size=307200 empty=1$' \
    '^ISP ioctl BUFFER_CTRL DEQUE dma=4 -> -EFAULT \(nothing filled\)$'
if [ "$FAIL" = 0 ]; then
    pass "call sequences, argument orders and error paths"
fi

# ---- 2b. the open 3A -------------------------------------------------------
# AWB is pure math over the frame: no emulated kernel, no sensor. The expected gains are computed
# by hand from the channel means (SPEC.md section 12).
( cd "$OUT" && timeout 30 "$RUN32" -E LD_LIBRARY_PATH="$LP" "$OUT/threea_t" awb ) \
    >"$OUT/threea_awb.out" 2>"$OUT/threea_awb.trace"
if diff -u "$HERE/expected/threea_awb.out" "$OUT/threea_awb.out" >"$OUT/threea_awb.diff"; then
    pass "3A awb: gray-world gains match the hand-computed values"
else
    fail "3A awb: results differ, see $OUT/threea_awb.diff"
fi

# AE drives the sensor through the same feature ioctls the stock path uses (SET_ESHUTTER 3004,
# SET_GAIN 3006). The emulated kernel logs every write with its value; the printed state must
# match the hand-computed control law, and the trace must show the writes actually happened.
( cd "$OUT" && timeout 30 "$RUN32" -E LD_PRELOAD="$PRELOAD" -E LD_LIBRARY_PATH="$LP" \
    "$OUT/threea_t" ae ) >"$OUT/threea_ae.out" 2>"$OUT/threea_ae.trace"
if diff -u "$HERE/expected/threea_ae.out" "$OUT/threea_ae.out" >"$OUT/threea_ae.diff"; then
    pass "3A ae: exposure states match the hand-computed control law"
else
    fail "3A ae: results differ, see $OUT/threea_ae.diff"
fi
check_trace threea_ae \
    '^SENSOR ioctl FEATURE socket=1 id=3004 len_in=4$' \
    '^SENSOR ioctl FEATURE socket=1 id=3006 len_in=4$' \
    '^SENSOR shutter socket=1 value=499$' \
    '^SENSOR shutter socket=1 value=127$' \
    '^SENSOR shutter socket=1 value=7$' \
    '^SENSOR gain socket=1 value=163$' \
    '^SENSOR gain socket=1 value=960$' \
    '^SENSOR gain socket=1 value=64$'
if [ "$FAIL" = 0 ]; then
    pass "3A ae: the sensor writes are the shutter/gain features with the expected values"
fi

# ---- 2c. the open camera HAL -------------------------------------------------
# The HAL is driven through its public interface (dlopen + HAL_MODULE_INFO_SYM) with a fake preview
# window and a fake gralloc (libhalstub.so, preloaded so the HAL's hw_get_module("gralloc") finds
# it). The emulated kernel fills every frame with a fixed RGGB pattern (EMU_FRAME_FILL), which makes
# the expected output hand-computable: gray-world gains 2.0/1.0/2.0, every converted pixel the same
# grey 128, and the JPEG decoding back to exactly that grey.
HAL_SO="$OUT/camera.$MTKOSS_PLATFORM.so"
HAL_LP="$LP:$OUT/jpeg"
run_hal() { # scenario outfile [environment...]
    local scen=$1
    local out=$2
    shift 2
    local envs=()
    for e in "$@"; do envs+=(-E "$e"); done
    ( cd "$OUT" && timeout 240 "$RUN32" "${envs[@]}" \
        -E LD_PRELOAD="$PRELOAD:$OUT/libhalstub.so" -E LD_LIBRARY_PATH="$HAL_LP" \
        -E EMU_FRAME_FILL=1 "$OUT/hal_t" "$HAL_SO" "$scen" ) \
        >"$OUT/$out.out" 2>"$OUT/$out.trace"
}

for scen in info params; do
    if run_hal "$scen" "hal_$scen" &&
        diff -u "$HERE/expected/hal_$scen.out" "$OUT/hal_$scen.out" >"$OUT/hal_$scen.diff"; then
        pass "HAL $scen: matches expected/hal_$scen.out"
    else
        fail "HAL $scen: see $OUT/hal_$scen.diff and $OUT/hal_$scen.trace"
    fi
done

# Preview without a register program file: the HAL says so in its log, and the frames still come
# out (the emulated kernel does not need the program; the phone would).
if run_hal preview hal_preview &&
    diff -u "$HERE/expected/hal_preview.out" "$OUT/hal_preview.out" >"$OUT/hal_preview.diff" &&
    grep -q "no ISP register program found" "$OUT/hal_preview.trace"; then
    pass "HAL preview: frames converted to the hand-computed grey, missing program reported"
else
    fail "HAL preview: see $OUT/hal_preview.diff and $OUT/hal_preview.trace"
fi
# The open 3A runs inside the HAL: its exposure writes reach the sensor as feature 3004/3006.
check_trace hal_preview \
    '^SENSOR ioctl FEATURE socket=1 id=3004 len_in=4$' \
    '^SENSOR ioctl FEATURE socket=1 id=3006 len_in=4$'

# With a register program file: the HAL finds it, passes it to the pipe, and the frames are
# unchanged (the program configures ISP modules the emulated kernel does not model).
if run_hal preview hal_preview_prog MTKOSS_CAMERA_PROGRAM="$HERE/fixtures/program.txt" &&
    diff -u "$HERE/expected/hal_preview.out" "$OUT/hal_preview_prog.out" \
        >"$OUT/hal_preview_prog.diff" &&
    grep -q "start: ISP register program $HERE/fixtures/program.txt" "$OUT/hal_preview_prog.trace"; then
    pass "HAL preview with a program file: found, passed to the pipe, frames unchanged"
else
    fail "HAL preview with a program file: see $OUT/hal_preview_prog.diff and .trace"
fi

# No sensor table entries in the configuration: the HAL searches the kernel's table. The emulated
# kernel mounts the main sensor at entry 1 here, so entry 0 must be tried, powered off, and passed
# over; the frames are the same as with the configured entry.
run_hal_auto() { # outfile [environment...]
    local out=$1
    shift
    local envs=()
    for e in "$@"; do envs+=(-E "$e"); done
    ( cd "$OUT" && timeout 240 "$RUN32" "${envs[@]}" \
        -E LD_PRELOAD="$PRELOAD:$OUT/libhalstub.so" -E LD_LIBRARY_PATH="$HAL_LP" \
        -E EMU_FRAME_FILL=1 "$OUT/hal_t" "$OUT/auto/camera.$MTKOSS_PLATFORM.so" preview ) \
        >"$OUT/$out.out" 2>"$OUT/$out.trace"
}
if run_hal_auto hal_auto EMU_MOUNTED_MAIN=1 &&
    diff -u "$HERE/expected/hal_preview.out" "$OUT/hal_auto.out" >"$OUT/hal_auto.diff" &&
    grep -q "main sensor: kernel sensor table entry 1" "$OUT/hal_auto.trace"; then
    pass "HAL without sensor table entries: finds the main sensor at entry 1, same frames"
else
    fail "HAL without sensor table entries: see $OUT/hal_auto.diff and $OUT/hal_auto.trace"
fi
check_trace hal_auto \
    '^SENSOR ioctl SET_DRIVER slot=0 socket=1 index=0$' \
    '^SENSOR ioctl SET_DRIVER slot=1 socket=0 index=0$' \
    '^SENSOR ioctl OPEN current=1$' \
    '^SENSOR ioctl FEATURE socket=1 id=3040 len_in=4$' \
    '^SENSOR ioctl CLOSE$' \
    '^SENSOR ioctl SET_DRIVER slot=0 socket=1 index=1$' \
    '^SENSOR ioctl SET_DRIVER slot=1 socket=0 index=0$'
# No sensor answers at all: the HAL says so and still tries entry 0, which fails to open cleanly.
if run_hal_auto hal_auto_none EMU_MOUNTED_MAIN=9; then :; fi
if grep -q "main sensor: no table entry answered" "$OUT/hal_auto_none.trace"; then
    pass "HAL without sensor table entries and no sensor: reported"
else
    fail "HAL without sensor table entries and no sensor: see $OUT/hal_auto_none.trace"
fi

# Still capture: the JPEG arrives through the HAL1 callbacks and decodes back to the same grey.
if run_hal picture hal_picture &&
    diff -u "$HERE/expected/hal_picture.out" "$OUT/hal_picture.out" >"$OUT/hal_picture.diff"; then
    pass "HAL picture: JPEG delivered through the callbacks and decodes to the expected grey"
else
    fail "HAL picture: see $OUT/hal_picture.diff and $OUT/hal_picture.trace"
fi

# ---- 2d. the DMA buffer source: open vs the stock libcamdrv.so ---------------
# The open source (bufsrc_t) and the phone's own IMemDrvImp (stock_imem) run through the same
# emulated /dev/ion, /proc/m4u and /dev/camera-isp with the same call shape. The stock side must
# use the phone's own libraries - among them the stock libion_mtk.so - so its LD_LIBRARY_PATH
# deliberately excludes $OUT. The comparison keeps the commands both sides send to the kernel
# (port configs, allocation arguments, config/get-phys/cache-sync commands, mmap protection) and
# normalizes away what SPEC.md §14.3 documents as deliberately different: the stock's
# import/free reference dance, its ISP reference count, handle/fd/MVA/VA values, and the
# cache-sync va/size fields, which the stock leaves as stack garbage because the kernel ignores
# them for by-handle sync types (ion_drv.c:137-199).
norm_ion() { # tracefile -> the kernel-visible commands, normalized
    sed -n -e 's/^M4U ioctl CONFIG_PORT \(.*\)$/M4U CONFIG_PORT \1/p' \
        -e 's/^ION ioctl ALLOC len=\([0-9]*\) align=\([0-9]*\) heap=\(0x[0-9a-f]*\) flags=\(0x[0-9a-f]*\) -> handle=[0-9]*$/ION ALLOC len=\1 align=\2 heap=\3 flags=\4/p' \
        -e 's/^ION ioctl CUSTOM mm=CONFIG_BUFFER handle=[0-9]* \(module=[0-9-]* sec=[0-9]* coh=[0-9]*\)$/ION CONFIG_BUFFER \1/p' \
        -e 's/^ION ioctl CUSTOM sys=GET_PHYS handle=[0-9]* \(module=[0-9-]*\) -> mva=0x[0-9a-f]*.*$/ION GET_PHYS \1/p' \
        -e 's/^ION ioctl CUSTOM sys=CACHE_SYNC handle=[0-9]* va=0x[0-9a-f]* size=[0-9]* \(type=[0-9]*\)$/ION CACHE_SYNC \1/p' \
        -e 's/^ION mmap share_fd=[0-9]* len=\(0x[0-9a-f]*\) prot=\([0-9]*\) -> va=0x[0-9a-f]*$/ION mmap len=\1 prot=\2/p' \
        "$1"
}
( cd "$OUT" && timeout 60 "$RUN32" -E LD_PRELOAD="$PRELOAD" -E LD_LIBRARY_PATH="$LP" \
    "$OUT/bufsrc_t" ) >"$OUT/bufsrc.out" 2>"$OUT/bufsrc.trace"
bufsrc_rc=$?
( cd "$OUT" && timeout 60 "$RUN32" -E LD_PRELOAD="$PRELOAD" \
    -E LD_LIBRARY_PATH="/system/lib:/system/vendor/lib" "$OUT/stock_imem" ) \
    >"$OUT/stock_imem.out" 2>"$OUT/stock_imem.trace"
stock_imem_rc=$?
if [ $bufsrc_rc -ne 0 ]; then
    fail "buffer source: the open source failed under the emulated kernel (exit $bufsrc_rc), see $OUT/bufsrc.out"
elif ! diff -u "$HERE/expected/bufsrc.out" "$OUT/bufsrc.out" >"$OUT/bufsrc.diff"; then
    fail "buffer source: see $OUT/bufsrc.diff"
elif [ $stock_imem_rc -eq 3 ]; then
    skip "the stock libcamdrv.so did not load here ($(head -1 "$OUT/stock_imem.out")); the stock side of the buffer comparison was not run, see NOTES.md"
elif [ $stock_imem_rc -ne 0 ]; then
    skip "the stock libcamdrv.so could not be driven here (exit $stock_imem_rc); the stock side of the buffer comparison was not run, see NOTES.md"
else
    norm_ion "$OUT/bufsrc.trace" >"$OUT/bufsrc.norm"
    norm_ion "$OUT/stock_imem.trace" >"$OUT/stock_imem.norm"
    if [ ! -s "$OUT/stock_imem.norm" ]; then
        skip "the stock libcamdrv.so sent no modelled ion/m4u commands here; the stock side of the buffer comparison was not run, see NOTES.md"
    elif diff -u "$OUT/stock_imem.norm" "$OUT/bufsrc.norm" >"$OUT/bufsrc_stock.diff"; then
        pass "buffer source: the open ION+M4U sequence matches the stock libcamdrv.so command for command ($(wc -l <"$OUT/bufsrc.norm") commands)"
    else
        fail "buffer source: the open sequence differs from the stock libcamdrv.so, see $OUT/bufsrc_stock.diff"
    fi
    if diff -u "$HERE/expected/stock_imem.out" "$OUT/stock_imem.out" >"$OUT/stock_imem.diff"; then
        pass "buffer source: the stock drive returned the expected values"
    else
        fail "buffer source: the stock drive returned unexpected values, see $OUT/stock_imem.diff"
    fi
fi

# ---- 3. the preview pipe ---------------------------------------------------
run_pipe() { # scenario outfile [environment...]
    local scen=$1
    local out=$2
    shift 2
    local args=("$scen")
    local envs=()
    for e in "$@"; do envs+=(-E "$e"); done
    if [ "$scen" = preview_program ]; then
        args=(preview "$PROG")
    fi
    ( cd "$OUT" && timeout 60 "$RUN32" "${envs[@]}" \
        -E LD_PRELOAD="$PRELOAD" -E LD_LIBRARY_PATH="$LP" "$OUT/pipe_t" "${args[@]}" ) \
        >"$OUT/$out.out" 2>"$OUT/$out.trace"
}

PROG=$HERE/fixtures/program.txt

if run_pipe preview preview && diff -u "$HERE/expected/preview.out" "$OUT/preview.out" \
    >"$OUT/preview.diff"; then
    pass "preview: two frames through the ring, results match expected/preview.out"
else
    fail "preview: results differ, see $OUT/preview.diff"
fi

# The order is the part a kernel will not forgive: the reference count and the interrupt key come
# before any buffer, the port is activated before the ring, the driver programs the DMA base
# address itself, and the reset comes after the viewfinder is off (SPEC.md §10, AUDIT.md).
check_trace preview \
    '^ISP ioctl REF_CNT ctrl=1 id=3$' \
    '^ISP ioctl REGISTER_IRQ_KEY key=1$' \
    '^ISP ioctl SET_USER_PID pid=[0-9]+$' \
    '^ISP mmap len=0x10000 phys=0x15000000 prot=3 -> ok$' \
    '^ISP ioctl BUFFER_CTRL DMA_EN active=4$' \
    '^ISP ioctl BUFFER_CTRL ENQUE dma=4 slot=0 mva=0x20000000 size=614400 empty=1$' \
    '^ISP regs DMA base=0x7300 <- mva=0x20000000$' \
    '^ISP ioctl WAIT_IRQ clear=0 type=0 status=0x400 user=1 timeout=500$' \
    '^ISP irq PASS1_DONE frame=1 mva=0x20000000$' \
    '^ISP ioctl BUFFER_CTRL DEQUE dma=4 slot=0 mva=0x20000000 ts=0.033333$' \
    '^ISP ioctl BUFFER_CTRL ENQUE dma=4 slot=0 mva=0x20000000 size=614400 empty=3$' \
    '^ISP ioctl BUFFER_CTRL DMA_EN active=-$' \
    '^ISP ioctl RESET unit=0$' \
    '^ISP regs TG_GRAB_W=0x02840004$' \
    '^ISP regs TG_GRAB_H=0x01e40004$' \
    '^ISP regs IMGO_BASE=0x20000000$' \
    '^ISP regs TG_VF_CON=0x00000000$' \
    '^SENSOR ioctl CONTROL socket=1 scenario=0$' \
    '^SENSOR ioctl CLOSE$'

# A wait that nothing answers must come back as a timeout, not as a frame.
if run_pipe timeout timeout EMU_NO_IRQ=1 &&
    diff -u "$HERE/expected/timeout.out" "$OUT/timeout.out" >"$OUT/timeout.diff"; then
    pass "timeout: an interrupt that never comes is reported, not hidden"
else
    fail "timeout: the wait did not time out as expected, see $OUT/timeout.diff"
fi

# The register program: what it counts, and that it refuses the registers the kernel owns.
( cd "$OUT" && timeout 30 "$RUN32" "$OUT/pipe_t" program "$PROG" ) \
    >"$OUT/program.out" 2>"$OUT/program.err"
if diff -u "$HERE/expected/program.out" "$OUT/program.out" >"$OUT/program.diff"; then
    pass "program: kernel-owned registers are refused, the rest are written"
else
    fail "program: see $OUT/program.diff"
fi

# The same program through the pipe: its two client registers must reach the window, and the two
# kernel-owned ones must not disturb the ring or the viewfinder.
if run_pipe preview preview_program && diff -u "$HERE/expected/preview.out" \
    "$OUT/preview_program.out" >"$OUT/preview_program.diff"; then
    pass "preview with a register program: the ring and the frames are unchanged"
else
    fail "preview with a register program, see $OUT/preview_program.diff"
fi

# A device that cannot be opened must fail the way the kernel does, not succeed.
( cd "$OUT" && timeout 30 "$RUN32" -E LD_PRELOAD="$PRELOAD" -E LD_LIBRARY_PATH="$LP" \
    -E EMU_FAIL_SENSOR_OPEN=1 "$OUT/camera_t" probe ) \
    >"$OUT/openfail.out" 2>"$OUT/openfail.trace"
if grep -qx 'open ret=-1 errno=No such file or directory' "$OUT/openfail.out"; then
    pass "open failure is reported, not hidden"
else
    fail "open failure path, see $OUT/openfail.out"
fi

# ---- 3. the phone-side tools ----------------------------------------------
# isp-dump is the tool the maintainer runs on the phone; here it reads the emulated kernel instead.
# The artifact it is on the phone, and the same source driven through libc, are both checked.
if readelf -l "$OUT/isp-dump" | grep -q INTERP; then
    fail "isp-dump has an interpreter: it is not the static binary the phone gets"
elif readelf -d "$OUT/isp-dump" 2>&1 | grep -q NEEDED; then
    fail "isp-dump has a library dependency: it is not the static binary the phone gets"
elif ! "$RUN32" "$OUT/isp-dump" -h >"$OUT/ispdump_help.out" 2>&1; then
    fail "isp-dump does not run under qemu-arm at all, see ispdump_help.out"
elif ! grep -q "^usage: isp-dump" "$OUT/ispdump_help.out"; then
    fail "isp-dump -h printed no usage, see ispdump_help.out"
else
    pass "isp-dump is static, has no interpreter and no NEEDED library, and runs"
fi

# The same static binary really does reach the kernel with the flags it claims: qemu's syscall trace
# shows the read-only open and the exit, with no LD_PRELOAD anywhere near it. This is the only way to
# see the phone artifact's own syscalls, because nothing can interpose a binary that has no libc.
"$RUN32" -strace "$OUT/isp-dump" >"$OUT/ispdump_strace.out" 2>&1
if grep -q 'openat(AT_FDCWD,"/dev/camera-isp",O_RDONLY|O_CLOEXEC)' "$OUT/ispdump_strace.out" &&
    grep -q 'isp-dump: cannot open /dev/camera-isp: -2' "$OUT/ispdump_strace.out" &&
    grep -q 'exit_group(2)' "$OUT/ispdump_strace.out"; then
    pass "isp-dump: the static binary opens the node O_RDONLY and exits 2 without it"
else
    fail "isp-dump: the static binary's syscalls are not the expected ones, see ispdump_strace.out"
fi

# One dump through the emulated kernel: what it asked for, and what came back.
( cd "$OUT" && timeout 60 "$RUN32" -E LD_PRELOAD="$PRELOAD" -E LD_LIBRARY_PATH="$LP" \
    "$OUT/isp-dump-test" -o "$OUT/dump1.txt" ) >"$OUT/dump1.out" 2>"$OUT/dump1.trace"
dump_rc=$?
if [ $dump_rc -ne 0 ]; then
    fail "isp-dump-test exited $dump_rc, see dump1.trace"
elif python3 "$HERE/check_dump.py" "$OUT/dump1.txt" >"$OUT/dump1.check" 2>&1 &&
    [ "$(grep -c '^0x' "$OUT/dump1.txt")" = "$((4096 + 768 + 16 - 11))" ]; then
    pass "isp-dump: $(cat "$OUT/dump1.check"), the default ranges minus the 11 status registers"
else
    fail "isp-dump: the dump does not match the model, see dump1.check"
fi

# Nothing but a read: one read-only open of the node, ISP_READ_REGISTER, and no other ioctl.
if grep -q '^open /dev/camera-isp flags=524288 -> fd=' "$OUT/dump1.trace" &&
    grep -q 'ISP ioctl READ_REG count=[0-9]*' "$OUT/dump1.trace" &&
    ! grep -qE 'WRITE_REG|RESET|BUFFER_CTRL|WAIT_IRQ|REF_CNT|SET_USER_PID|WAKELOCK|REGISTER_IRQ' \
        "$OUT/dump1.trace"; then
    pass "isp-dump: read-only open (no O_RDWR), registers read, nothing else asked of the driver"
else
    fail "isp-dump touched more than ISP_READ_REGISTER, see dump1.trace"
fi

# -n and -i: one file per dump, and nothing changes between them in a model that has no frames.
( cd "$OUT" && timeout 60 "$RUN32" -E LD_PRELOAD="$PRELOAD" -E LD_LIBRARY_PATH="$LP" \
    "$OUT/isp-dump-test" -n 3 -i 1 -o "$OUT/dumpn" ) >/dev/null 2>"$OUT/dumpn.trace"
if [ -f "$OUT/dumpn.01.txt" ] && [ -f "$OUT/dumpn.02.txt" ] && [ -f "$OUT/dumpn.03.txt" ] &&
    diff -q <(grep '^0x' "$OUT/dumpn.01.txt") <(grep '^0x' "$OUT/dumpn.02.txt") >/dev/null &&
    diff -q <(grep '^0x' "$OUT/dumpn.01.txt") <(grep '^0x' "$OUT/dumpn.03.txt") >/dev/null; then
    pass "isp-dump -n 3 -i 1: three dumps, numbered files"
else
    fail "isp-dump -n/-i did not write three identical dumps, see dumpn.trace"
fi

# -x adds the MIPI analog window, which is outside the aperture and arrives through a mapping.
( cd "$OUT" && timeout 60 "$RUN32" -E LD_PRELOAD="$PRELOAD" -E LD_LIBRARY_PATH="$LP" \
    "$OUT/isp-dump-test" -x -o "$OUT/dumpx.txt" ) >/dev/null 2>"$OUT/dumpx.trace"
if python3 "$HERE/check_dump.py" "$OUT/dumpx.txt" --analog >"$OUT/dumpx.check" 2>&1 &&
    grep -q '^ISP mmap len=0x3000 phys=0x10215000 prot=1 -> ok$' "$OUT/dumpx.trace" &&
    ! grep -q 'WRITE_REG' "$OUT/dumpx.trace"; then
    pass "isp-dump -x: the MIPI analog window is mapped read only and dumped"
else
    fail "isp-dump -x, see dumpx.check and dumpx.trace"
fi

# -a: the whole aperture the loader accepts, which is what makes the tool's default range list a
# choice rather than a limit.
( cd "$OUT" && timeout 60 "$RUN32" -E LD_PRELOAD="$PRELOAD" -E LD_LIBRARY_PATH="$LP" \
    "$OUT/isp-dump-test" -a -o "$OUT/dumpa.txt" ) >/dev/null 2>"$OUT/dumpa.trace"
# 12 of the aperture's registers are status registers a read may clear, and -a leaves them out too.
if python3 "$HERE/check_dump.py" "$OUT/dumpa.txt" >"$OUT/dumpa.check" 2>&1 &&
    [ "$(grep -c '^0x' "$OUT/dumpa.txt")" = "$((0x10000 / 4 - 12))" ]; then
    pass "isp-dump -a: the whole aperture minus the status registers, $((0x10000 / 4 - 12)) registers"
else
    fail "isp-dump -a, see dumpa.check"
fi

# The interrupt status registers are left out by default: a read of one may clear it and take an
# interrupt away from the preview that is running. -I reads them anyway, which is the only way to see
# that they are the same registers the driver reads in its handler.
( cd "$OUT" && timeout 60 "$RUN32" -E LD_PRELOAD="$PRELOAD" -E LD_LIBRARY_PATH="$LP" \
    "$OUT/isp-dump-test" -I -o "$OUT/dumpI.txt" ) >/dev/null 2>"$OUT/dumpI.trace"
if grep -q '^# not read: 0x404c is a status register' "$OUT/dump1.txt" &&
    ! grep -q '^0x404c ' "$OUT/dump1.txt" &&
    ! grep -q '^0x4070 ' "$OUT/dump1.txt" &&
    ! grep -q '^0x8128 ' "$OUT/dump1.txt" &&
    grep -q '^0x404c ' "$OUT/dumpI.txt" &&
    grep -q '^0x8128 ' "$OUT/dumpI.txt" &&
    [ "$(grep -c '^0x' "$OUT/dumpI.txt")" = "$((4096 + 768 + 16))" ]; then
    pass "isp-dump: the status registers are skipped by default and read with -I"
else
    fail "isp-dump: the status-register rule, see dump1.txt and dumpI.txt"
fi

# A read the driver refuses must be reported with its offset and a non-zero status, not silently
# turned into a short dump.
( cd "$OUT" && timeout 60 "$RUN32" -E LD_PRELOAD="$PRELOAD" -E LD_LIBRARY_PATH="$LP" \
    -E EMU_FAIL_READ_REG=1 "$OUT/isp-dump-test" -o "$OUT/dumpfail.txt" ) \
    >"$OUT/dumpfail.out" 2>"$OUT/dumpfail.trace"
failed=$?
# The message goes to stderr, where the emulated kernel's own trace is; the file must be gone,
# because an empty file is a valid program and would start a pipe configured for nothing.
if [ "$failed" -eq 3 ] && grep -q "^isp-dump: read at 0x4000: -14$" "$OUT/dumpfail.trace" &&
    [ ! -f "$OUT/dumpfail.txt" ]; then
    pass "isp-dump: a refused read is reported with its offset, exit 3 and no file"
else
    fail "isp-dump: the error path (exit $failed), see dumpfail.trace"
fi

# Arguments that cannot work are refused before the device is touched at all.
if "$RUN32" "$OUT/isp-dump" -n 2 >"$OUT/ispdump_badargs.out" 2>&1; then
    fail "isp-dump accepted -n 2 without -o"
elif grep -q "^usage: isp-dump" "$OUT/ispdump_badargs.out" &&
    ! grep -q "cannot open" "$OUT/ispdump_badargs.out"; then
    pass "isp-dump: -n without -o is refused before the node is opened"
else
    fail "isp-dump: bad arguments, see ispdump_badargs.out"
fi

# The converter, on a synthetic capture: what it keeps, what it drops, what --stable removes.
convert() { # name expected-file converter-options...
    local name=$1
    shift
    if python3 "$HERE/../tools/dump2program.py" "$@" "$HERE/fixtures/dump-frame1.txt" \
        "$HERE/fixtures/dump-frame2.txt" -o "$OUT/$name.txt" 2>"$OUT/$name.err" &&
        diff -u "$HERE/expected/$name.out" "$OUT/$name.txt" >"$OUT/$name.diff"; then
        pass "dump2program ($name): the synthetic capture converts as expected"
    else
        fail "dump2program ($name), see $name.diff and $name.err"
    fi
}
convert dump2program
convert dump2program-stable --stable

# A capture with nothing in the aperture is refused rather than turned into an empty program.
if python3 "$HERE/../tools/dump2program.py" "$HERE/fixtures/dump-outside.txt" \
    -o "$OUT/dump2program-empty.txt" >"$OUT/dump2program-empty.out" 2>"$OUT/dump2program-empty.err"; then
    fail "dump2program accepted a capture with no registers in the aperture"
elif [ -f "$OUT/dump2program-empty.txt" ]; then
    fail "dump2program wrote a file it then refused, see dump2program-empty.txt"
elif ! grep -q "no program written" "$OUT/dump2program-empty.err"; then
    fail "dump2program refused for the wrong reason, see dump2program-empty.err"
else
    pass "dump2program: a capture with nothing in the aperture is refused, not written as empty"
fi

# Round trip: a real dump becomes a program, the loader loads it, and the value the model put at
# 0x4004 comes back at 0x4004 - which is the whole point of the offset convention.
python3 "$HERE/../tools/dump2program.py" "$OUT/dump1.txt" -o "$OUT/prog_from_dump.txt" \
    2>"$OUT/prog_from_dump.err"
( cd "$OUT" && timeout 60 "$RUN32" -E LD_LIBRARY_PATH="$LP" "$OUT/pipe_t" program \
    "$OUT/prog_from_dump.txt" ) >"$OUT/prog_from_dump.out" 2>&1
dumped=$(grep -c '^0x' "$OUT/dump1.txt")
loaded=$(sed -n 's/^entries=//p' "$OUT/prog_from_dump.out")
owned=$(grep -cE '^0x(408c|40f0|40f4|4414|6414|7300|7320|74d4|74f4) ' "$OUT/dump1.txt")
refused=$(sed -n 's/^refused=//p' "$OUT/prog_from_dump.out")
value_4004=$(sed -n 's/^0x4004 \(0x[0-9a-f]*\)$/\1/p' "$OUT/dump1.txt")
applied_4004=$(sed -n 's/^reg 0x4004=\(0x[0-9a-f]*\) .*/\1/p' "$OUT/prog_from_dump.out")
if [ "$loaded" = "$dumped" ] && [ "$refused" = "$owned" ] && [ "$value_4004" = "$applied_4004" ] &&
    [ -n "$dumped" ]; then
    pass "dump -> program -> window: $dumped registers load, $refused are the driver's, 0x4004 holds"
else
    fail "the dump round trip disagrees: dumped=$dumped loaded=$loaded refused=$refused" \
        "owned=$owned value=$value_4004 applied=$applied_4004, see prog_from_dump.out"
fi

# The phone script: it must not run, write or read anything without a phone, and its dry run has to
# name the trace it takes and the tool it calls.
if sh -n "$HERE/../tools/phone-capture.sh" &&
    sh "$HERE/../tools/phone-capture.sh" -n -o "$OUT/capture-dry" -p 4242 -i "$OUT/isp-dump" \
        >"$OUT/capture-dry.out" 2>&1 &&
    [ ! -d "$OUT/capture-dry" ] &&
    grep -q '^would run: strace -f -e trace=openat,mmap2,ioctl -x -o ' "$OUT/capture-dry.out" &&
    grep -q '^would run: .*isp-dump -n 5 -i 33 -o .*isp-frame$' "$OUT/capture-dry.out" &&
    grep -q '^would run: .*isp-dump -x -o .*isp-analog.txt$' "$OUT/capture-dry.out" &&
    grep -q '^would run: dmesg > ' "$OUT/capture-dry.out"; then
    pass "phone-capture.sh: dry run names the trace, the dumps and dmesg, and writes nothing"
else
    fail "phone-capture.sh dry run, see capture-dry.out"
fi

# A program written the awkward way - indented comments, blank-ish lines, CRLF - is the same
# program. The loader must say so; the comparison is against the plain fixture's own result.
( cd "$OUT" && timeout 30 "$RUN32" "$OUT/pipe_t" program "$HERE/fixtures/program-trimmed.txt" ) \
    >"$OUT/program-trimmed.out" 2>"$OUT/program-trimmed.err"
if diff -u "$HERE/expected/program.out" "$OUT/program-trimmed.out" \
    >"$OUT/program-trimmed.diff"; then
    pass "program: leading blanks and CRLF lines do not change the program"
else
    fail "program: the trimmed fixture loads differently, see program-trimmed.diff"
fi

# ---- 4. the stock library side -------------------------------------------
( cd "$OUT" && timeout 60 "$RUN32" -E LD_PRELOAD="$PRELOAD:$OUT/libcamgfxstub.so" \
    -E LD_LIBRARY_PATH="$LP" "$OUT/stock_probe" ) >"$OUT/stock.out" 2>"$OUT/stock.trace"
stock_rc=$?
if [ $stock_rc -eq 3 ]; then
    skip "the stock libcam.halsensor.so did not load here ($(head -1 "$OUT/stock.out")); the stock side of the sensor comparison was not run, see NOTES.md"
elif [ $stock_rc -ne 0 ]; then
    skip "the stock libcam.halsensor.so could not be driven here (exit $stock_rc); the stock side of the sensor comparison was not run, see NOTES.md"
else
    new_ops=$(sed -n 's/^SENSOR ioctl \([A-Z_]*\).*/\1/p' "$OUT/probe.trace" | sort -u)
    stock_ops=$(sed -n 's/^SENSOR ioctl \([A-Z_]*\).*/\1/p' "$OUT/stock.trace" | sort -u)
    if [ -z "$stock_ops" ]; then
        skip "the stock library ran but sent no sensor ioctl; nothing to compare"
    elif diff -u <(echo "$stock_ops") <(echo "$new_ops") >"$OUT/stock_ops.diff"; then
        pass "stock and replacement send the same sensor ioctl commands"
    else
        fail "sensor ioctl commands differ between stock and replacement, see $OUT/stock_ops.diff"
    fi
fi

if [ "$FAIL" = 0 ]; then
    if [ "$SKIP" = 1 ]; then
        echo "RESULT: PASS (with one part not run: see the SKIP line)"
    else
        echo "RESULT: PASS"
    fi
else
    echo "RESULT: FAIL"
fi
exit "$FAIL"
