#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Differential test for the venc component: the stock H.264 encoder driver
# (libvcodecdrv.so + libvcodec_utility.so + libvcodec_oal.so) against the
# open driver (components/venc/src) on the same inputs, under qemu-arm with
# the emulated kernel (tests/probe/venc_emu.c).
#
#   source tools/emu/env.sh
#   components/venc/tests/run.sh <outdir>
#
# Every case runs the same harness (tests/probe/enc2_t.c) twice — linked
# against the stock libraries and against the open driver — with identical
# environment, and compares:
#   * the emulated kernel's trace (EMU_TRACE): every ioctl with its
#     argument fields, every register write and read (address, value, in
#     program order), the M4U port configuration;
#   * the harness's semantic output: return codes, result fields
#     (msg/key/bsSize), the SPS/PPS bytes dumped after header writes, the
#     buffer sizes and physical addresses;
#   * a hash of every ION buffer the engine would read (EMU_BUF), taken at
#     every WAITISR — this is what proves the RCPU image the open driver
#     loaded is byte-identical to the one the stock driver copies out of
#     its own .rodata.
#
# Deliberate differences (SPEC.md 11), whitelisted here:
#   * cache maintenance: the stock driver's ION_CACHE_FLUSH_ALL lines are
#     replaced by the open driver's by-handle FLUSH_BY_RANGE /
#     INVALID_BY_RANGE lines — all "ION cache_sync" trace lines are
#     excluded from the comparison (SPEC.md 11.1);
#   * the driver-private context buffers (872/256/200 bytes) are excluded
#     from the buffer hashes (their contents are implementation detail the
#     engine never reads; tests/probe/venc_emu.c documents this).
#
# The emulator cannot run the RCPU, so no bitstream is produced in either
# run: the produced-size register is answered by the model
# (EMU_VENC_BYTE_COUNT / EMU_VENC_BYTE_SEQ) and both drivers must react to
# it identically.  The bitstream itself is only produced on the phone —
# see NOTES.md and tools/ct07_venctest.
#
# Exit status 0 only if every case is identical.
set -u
: "${RUN32:?source tools/emu/env.sh first}"
: "${ARMCC:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
OUT=${1:?usage: run.sh <outdir>}
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
OUT=$(mkdir -p "$OUT" && cd "$OUT" && pwd)
STOCK=$MTKOSS_SYSROOT/system/lib
VENc=$REPO/components/venc
CONF=$REPO/devices/ctyon-ct07/venc/venc.conf

fail=0
note() { echo "FAIL: $*" >&2; fail=1; }
ok() { echo "ok: $*"; }

# ---- build ----------------------------------------------------------------
"$ARMCC" --so -O1 -w -I"$HERE/probe" "$HERE/probe/venc_emu.c" \
    -o "$OUT/libvencemu.so" -ldl || exit 1
"$ARMCC" -O1 -w -I"$HERE/probe" "$HERE/probe/enc2_t.c" -o "$OUT/enc2_stock" \
    -L"$STOCK" -lvcodecdrv -lvcodec_utility -lvcodec_oal || exit 1
"$ARMCC" --so -O2 -std=c17 -Wall -Wextra -Werror -fvisibility=hidden \
    -I"$VENc/include" -I"$VENc/src" -I"$REPO/common/config" \
    -I"$REPO/common/blob" -I"$REPO/platform/${MTKOSS_PLATFORM_DIRNAME:-mt6735-k3.18}" \
    "$VENc"/src/venc_drv.c "$VENc"/src/venc_reg.c "$VENc"/src/venc_ion.c \
    "$VENc"/src/venc_rcpu.c "$VENc"/src/venc_header.c "$REPO"/common/blob/mtkoss_blob.c \
    "$REPO"/common/config/mtkoss_config.c \
    -o "$OUT/libmtkoss_venc.so" || exit 1
"$ARMCC" -O1 -w -I"$HERE/probe" "$HERE/probe/enc2_t.c" -o "$OUT/enc2_open" \
    -L"$OUT" -lmtkoss_venc -Wl,-rpath,"$OUT" || exit 1

# The Codec2 component's driver wrapper (src/c2/MtkossVenCore.cpp), linked
# against both drivers; the core-* cases below compare the two runs.
"$ARMCC" -O2 -std=c++17 -Wall -Wextra -Werror \
    -I"$VENc/include" -I"$VENc/src" -I"$VENc/src/c2" \
    "$HERE/c2/core_t.cpp" "$VENc/src/c2/MtkossVenCore.cpp" \
    -o "$OUT/core_stock" -L"$STOCK" -lvcodecdrv -lvcodec_utility -lvcodec_oal -llog || exit 1
"$ARMCC" -O2 -std=c++17 -Wall -Wextra -Werror \
    -I"$VENc/include" -I"$VENc/src" -I"$VENc/src/c2" \
    "$HERE/c2/core_t.cpp" "$VENc/src/c2/MtkossVenCore.cpp" \
    -o "$OUT/core_open" -L"$OUT" -lmtkoss_venc -llog -Wl,-rpath,"$OUT" || exit 1

# ---- one case -------------------------------------------------------------
# run_case <name> [env...]
run_case() {
    local name=$1; shift
    local base_env=(EMU_hw_code="6737\n" EMU_sw_ver="0000\n"
                    EMU_DEVINFO_HW=337 EMU_DEVINFO_FUNC=0)
    # stock
    env "${base_env[@]}" "$@" \
        EMU_LOG=$OUT/$name.stock.log EMU_TRACE=$OUT/$name.stock.trace \
        EMU_BUF=$OUT/$name.stock.buf \
        LD_PRELOAD=$OUT/libvencemu.so \
        "$RUN32" "$OUT/enc2_stock" > "$OUT/$name.stock.out" 2>&1
    local rc_stock=$?
    # open
    env "${base_env[@]}" "$@" V_CONF="$CONF" \
        EMU_LOG=$OUT/$name.open.log EMU_TRACE=$OUT/$name.open.trace \
        EMU_BUF=$OUT/$name.open.buf \
        LD_PRELOAD=$OUT/libvencemu.so \
        "$RUN32" "$OUT/enc2_open" > "$OUT/$name.open.out" 2>&1
    local rc_open=$?

    local bad=0
    [ "$rc_stock" = "$rc_open" ] || { note "$name: exit codes differ ($rc_stock vs $rc_open)"; bad=1; }

    # 1. the kernel trace, minus the documented cache-op difference
    if ! diff -q <(grep -v "ION cache_sync" "$OUT/$name.stock.trace") \
                 <(grep -v "ION cache_sync" "$OUT/$name.open.trace") > /dev/null; then
        note "$name: kernel trace differs (ioctls / register program / M4U)"
        diff <(grep -v "ION cache_sync" "$OUT/$name.stock.trace") \
             <(grep -v "ION cache_sync" "$OUT/$name.open.trace") | head -10 >&2
        bad=1
    fi

    # 2. the harness's semantic output (pointers normalized: the CPU
    #    mapping addresses are process-specific; the physical addresses
    #    are compared as part of the trace).  Unanchored grep -o because
    #    the stock library's log lines sometimes glue a harness printf
    #    onto a VDO_LOG line without a newline.
    sem() {
        grep -oE "(create ret=[0-9-]+ handle=[0-9]+|init ret=[0-9-]+|setParam\(PARAM_ENC\) ret=[0-9-]+|setParam\(INIT_QP=[0-9]+\) ret=[0-9-]+|preopt [0-9]+|encode idx=[0-9-]+ opt=[0-9]+ ret=[0-9-]+ msg=[0-9-]+ key=[0-9-]+ hwtime=[0-9]+ bsSize=[0-9]+|deinit ret=[0-9-]+|release ret=[0-9-]+|alloc (frame|bitstream) size=[0-9]+ ret=[0-9-]+ va=0x[0-9a-f]+ pa=0x[0-9a-f]+|  after bs\[0\.\.[0-9]+\]:( [0-9a-f]{2})*)" "$1" \
            | sed -e 's/va=0x[0-9a-f]*//g' -e 's/handle=[0-9]*//g'
    }
    if ! diff -q <(sem "$OUT/$name.stock.out") <(sem "$OUT/$name.open.out") > /dev/null; then
        note "$name: harness output differs (return codes / results / header bytes)"
        diff <(sem "$OUT/$name.stock.out") <(sem "$OUT/$name.open.out") | head -10 >&2
        bad=1
    fi

    # 3. the buffers the engine would read (driver-private blocks excluded
    #    by the emulator itself)
    if ! diff -q "$OUT/$name.stock.buf" "$OUT/$name.open.buf" > /dev/null; then
        note "$name: engine buffer contents differ"
        diff "$OUT/$name.stock.buf" "$OUT/$name.open.buf" | head -6 >&2
        bad=1
    fi

    [ "$bad" = 0 ] && ok "$name"
    return $bad
}

# ---- cases ------------------------------------------------------------------
# The grid of SPEC.md 8-10: every parameter point a register formula or a
# behaviour claim was proven on, plus the frame-level behaviours (IDR period,
# parity rotation, header writes, rejections).
run_case base       EMU_VENC_BYTE_COUNT=1234 V_FRAMES=8 V_DUMP=0 || fail=1
run_case seq        EMU_VENC_BYTE_SEQ=100,5000,100,5000,100,5000,100,5000 V_FRAMES=8 V_DUMP=0 || fail=1
run_case big        EMU_VENC_BYTE_COUNT=20000 V_FRAMES=8 V_DUMP=0 || fail=1
run_case small      EMU_VENC_BYTE_COUNT=100 V_FRAMES=8 V_DUMP=0 || fail=1
run_case long       EMU_VENC_BYTE_COUNT=1234 V_FRAMES=35 V_DUMP=0 || fail=1
run_case preopts    EMU_VENC_BYTE_COUNT=1234 V_FRAMES=2 V_PREOPTS=1,2,3 V_DUMP=128 || fail=1
run_case keyframe   EMU_VENC_BYTE_COUNT=1234 V_FRAMES=3 V_OPTS=5,4,4 V_DUMP=0 || fail=1
run_case initqp     EMU_VENC_BYTE_COUNT=1234 V_FRAMES=3 V_INITQP=20 V_DUMP=0 || fail=1
run_case q640       EMU_VENC_BYTE_COUNT=1234 V_FRAMES=2 V_W=640 V_H=480 V_BITRATE=2000000 V_DUMP=0 || fail=1
run_case q176       EMU_VENC_BYTE_COUNT=1234 V_FRAMES=2 V_W=176 V_H=144 V_BITRATE=64000 V_DUMP=0 || fail=1
run_case r240x320   EMU_VENC_BYTE_COUNT=1234 V_FRAMES=2 V_W=240 V_H=320 V_DUMP=0 || fail=1
run_case r320x180   EMU_VENC_BYTE_COUNT=1234 V_FRAMES=2 V_W=320 V_H=180 V_DUMP=0 || fail=1
run_case w200h180   EMU_VENC_BYTE_COUNT=1234 V_FRAMES=2 V_W=200 V_H=180 V_DUMP=0 || fail=1
run_case p2         EMU_VENC_BYTE_COUNT=1234 V_FRAMES=2 V_PROFILE=2 V_DUMP=0 || fail=1
run_case p4         EMU_VENC_BYTE_COUNT=1234 V_FRAMES=2 V_PROFILE=4 V_DUMP=0 || fail=1
run_case p16        EMU_VENC_BYTE_COUNT=1234 V_FRAMES=2 V_PROFILE=16 V_DUMP=0 || fail=1
run_case fps15      EMU_VENC_BYTE_COUNT=1234 V_FRAMES=2 V_FPS=15 V_DUMP=0 || fail=1
run_case intra15    EMU_VENC_BYTE_COUNT=1234 V_FRAMES=2 V_INTRA=15 V_DUMP=0 || fail=1
run_case b64k       EMU_VENC_BYTE_COUNT=1234 V_FRAMES=1 V_BITRATE=64000 V_DUMP=0 || fail=1
run_case b128k      EMU_VENC_BYTE_COUNT=1234 V_FRAMES=1 V_BITRATE=128000 V_DUMP=0 || fail=1
run_case b1m        EMU_VENC_BYTE_COUNT=1234 V_FRAMES=1 V_BITRATE=1000000 V_DUMP=0 || fail=1
run_case b2m        EMU_VENC_BYTE_COUNT=1234 V_FRAMES=1 V_BITRATE=2000000 V_DUMP=0 || fail=1
# IDR period follows u4IntraFrameRate, not u4NumPFrm+1 (SPEC.md 8.3)
run_case idr15n29   EMU_VENC_BYTE_COUNT=1234 V_FRAMES=20 V_INTRA=15 V_NUMP=29 V_DUMP=0 || fail=1
run_case idr10n2    EMU_VENC_BYTE_COUNT=1234 V_FRAMES=15 V_INTRA=10 V_NUMP=2 V_DUMP=0 || fail=1
# The driver-side rate control (SPEC.md 8.2): at 384000 bps @ 30 fps the
# target is 1600 bytes/frame; these byte-count models walk register 0x50
# through its stepping range (steps -1..+7, clamps at 35/51) after frame 16.
run_case rc_below   EMU_VENC_BYTE_COUNT=800 V_BITRATE=384000 V_FRAMES=40 V_DUMP=0 || fail=1
run_case rc_target  EMU_VENC_BYTE_COUNT=1600 V_BITRATE=384000 V_FRAMES=40 V_DUMP=0 || fail=1
run_case rc_above1  EMU_VENC_BYTE_COUNT=1700 V_BITRATE=384000 V_FRAMES=40 V_DUMP=0 || fail=1
run_case rc_above4  EMU_VENC_BYTE_COUNT=2400 V_BITRATE=384000 V_FRAMES=40 V_DUMP=0 || fail=1
run_case rc_seq     EMU_VENC_BYTE_SEQ=1200,2000,1200,2000,1200,2000,1200,2000,1200,2000,1200,2000,1200,2000,1200,2000,1200,2000,1200,2000,1200,2000,1200,2000,1200,2000,1200,2000,1200,2000,1200,2000,1200,2000,1200,2000,1200,2000,1200,2000 V_BITRATE=384000 V_FRAMES=40 V_DUMP=0 || fail=1
run_case rc_down    EMU_VENC_BYTE_SEQ=3000,3000,3000,3000,3000,3000,3000,3000,3000,3000,3000,3000,3000,3000,3000,3000,3000,1500,1500,1500,1500,1500,1500,1500,1500,1500,1500,1500,1500,1500,1500,1500,1500,1500,1500,1500,1500,1500,1500,1500 V_BITRATE=384000 V_FRAMES=40 V_DUMP=0 || fail=1
# SPS/PPS bytes across the parameter grid (SPEC.md 9)
run_case sps_base    EMU_VENC_BYTE_COUNT=1234 V_FRAMES=0 V_PREOPTS=1 V_DUMP=64 || fail=1
run_case sps_q640    EMU_VENC_BYTE_COUNT=1234 V_FRAMES=0 V_PREOPTS=1 V_W=640 V_H=480 V_DUMP=64 || fail=1
run_case sps_q176    EMU_VENC_BYTE_COUNT=1234 V_FRAMES=0 V_PREOPTS=1 V_W=176 V_H=144 V_DUMP=64 || fail=1
run_case sps_p4      EMU_VENC_BYTE_COUNT=1234 V_FRAMES=0 V_PREOPTS=1 V_PROFILE=4 V_DUMP=64 || fail=1
run_case sps_p16     EMU_VENC_BYTE_COUNT=1234 V_FRAMES=0 V_PREOPTS=1 V_PROFILE=16 V_DUMP=64 || fail=1
run_case sps_240x320 EMU_VENC_BYTE_COUNT=1234 V_FRAMES=0 V_PREOPTS=1 V_W=240 V_H=320 V_DUMP=64 || fail=1
run_case sps_320x180 EMU_VENC_BYTE_COUNT=1234 V_FRAMES=0 V_PREOPTS=1 V_W=320 V_H=180 V_DUMP=64 || fail=1
run_case sps_l40     EMU_VENC_BYTE_COUNT=1234 V_FRAMES=0 V_PREOPTS=1 V_LEVEL=40 V_DUMP=64 || fail=1
# Width cropping in the SPS (SPEC.md 9): a width that is not a multiple of
# 16 carries frame_crop_right_offset next to the bottom crop.
run_case sps_w200h180 EMU_VENC_BYTE_COUNT=1234 V_FRAMES=0 V_PREOPTS=1 V_W=200 V_H=180 V_DUMP=64 || fail=1
run_case sps_w200    EMU_VENC_BYTE_COUNT=1234 V_FRAMES=0 V_PREOPTS=1 V_W=200 V_H=240 V_DUMP=64 || fail=1
# The largest grid point; also the configuration most likely to need H.264
# emulation-prevention bytes inside the SPS (none seen so far, SPEC.md 9).
run_case sps_w1600   EMU_VENC_BYTE_COUNT=1234 V_FRAMES=0 V_PREOPTS=1 V_W=1600 V_H=480 V_DUMP=64 || fail=1
# Register 0x68 is the bitstream buffer size in 128-byte units
# (SPEC.md 8.2), not the constant round 1 recorded with a fixed 256 KiB
# buffer.
run_case bs128k      EMU_VENC_BYTE_COUNT=1234 V_FRAMES=2 V_BS_SIZE=131072 V_DUMP=0 || fail=1
run_case bs300k      EMU_VENC_BYTE_COUNT=1234 V_FRAMES=2 V_BS_SIZE=307200 V_DUMP=0 || fail=1

# ---- negative cases: the open driver refuses what has no evidence --------
# NV12: the stock driver accepts the parameter and aborts the encode
# mid-program leaving the lock held (SPEC.md 8.5, 11.2); the open driver
# refuses at setParam.  This is a documented difference, checked here for
# the open side only.
env EMU_hw_code="6737\n" EMU_sw_ver="0000\n" EMU_DEVINFO_HW=337 EMU_DEVINFO_FUNC=0 \
    EMU_VENC_BYTE_COUNT=1234 V_FRAMES=2 V_YUV=6 V_DUMP=0 V_CONF="$CONF" \
    EMU_LOG=$OUT/nv12.open.log EMU_TRACE=$OUT/nv12.open.trace \
    LD_PRELOAD=$OUT/libvencemu.so \
    "$RUN32" "$OUT/enc2_open" > "$OUT/nv12.open.out" 2>&1
if grep -q "setParam(PARAM_ENC) ret=1" "$OUT/nv12.open.out" && \
   ! grep -q "LOCKHW" "$OUT/nv12.open.trace"; then
    ok "nv12-refused (open driver refuses format 6 at setParam, no lock taken)"
else
    note "nv12-refused: open driver did not refuse format 6 at setParam"
    fail=1
fi

# ---- core cases: the Codec2 component's driver wrapper --------------------
# The same MtkossVenCore object code against both drivers; compares the
# kernel trace, the wrapper's output (parameter mapping, header bytes,
# per-frame sizes and key flags) and the engine's buffer hashes.
# run_core_case <name> [env...]
run_core_case() {
    local name=$1; shift
    local base_env=(EMU_hw_code="6737\n" EMU_sw_ver="0000\n"
                    EMU_DEVINFO_HW=337 EMU_DEVINFO_FUNC=0)
    env "${base_env[@]}" "$@" \
        EMU_LOG=$OUT/$name.stock.log EMU_TRACE=$OUT/$name.stock.trace \
        EMU_BUF=$OUT/$name.stock.buf \
        LD_PRELOAD=$OUT/libvencemu.so \
        "$RUN32" "$OUT/core_stock" > "$OUT/$name.stock.out" 2>&1
    local rc_stock=$?
    env "${base_env[@]}" "$@" V_CONF="$CONF" \
        EMU_LOG=$OUT/$name.open.log EMU_TRACE=$OUT/$name.open.trace \
        EMU_BUF=$OUT/$name.open.buf \
        LD_PRELOAD=$OUT/libvencemu.so \
        "$RUN32" "$OUT/core_open" > "$OUT/$name.open.out" 2>&1
    local rc_open=$?

    local bad=0
    [ "$rc_stock" = "$rc_open" ] || { note "$name: exit codes differ ($rc_stock vs $rc_open)"; bad=1; }

    if ! diff -q <(grep -v "ION cache_sync" "$OUT/$name.stock.trace") \
                 <(grep -v "ION cache_sync" "$OUT/$name.open.trace") > /dev/null; then
        note "$name: kernel trace differs (ioctls / register program / M4U)"
        diff <(grep -v "ION cache_sync" "$OUT/$name.stock.trace") \
             <(grep -v "ION cache_sync" "$OUT/$name.open.trace") | head -10 >&2
        bad=1
    fi

    # The wrapper's semantic output; unanchored grep -o for the same
    # glued-line reason as sem() above.
    coresem() {
        grep -oE "(init ret=[a-z0-9]+( [0-9]+x[0-9]+ fps=[0-9]+ bitrate=[0-9]+ intra=[0-9]+ profile=[0-9]+)?|geometry ystride=[0-9]+ cstride=[0-9]+ bscap=[0-9]+|header n=[0-9]+ bytes=([0-9a-f]{2})*|encode idx=[0-9]+ key=[0-9]+ bsSize=[0-9]+|encode idx=[0-9]+ ret=fail|release ret=ok)" "$1"
    }
    if ! diff -q <(coresem "$OUT/$name.stock.out") <(coresem "$OUT/$name.open.out") > /dev/null; then
        note "$name: wrapper output differs (mapping / header / frame results)"
        diff <(coresem "$OUT/$name.stock.out") <(coresem "$OUT/$name.open.out") | head -10 >&2
        bad=1
    fi

    if ! diff -q "$OUT/$name.stock.buf" "$OUT/$name.open.buf" > /dev/null; then
        note "$name: engine buffer contents differ"
        diff "$OUT/$name.stock.buf" "$OUT/$name.open.buf" | head -6 >&2
        bad=1
    fi

    [ "$bad" = 0 ] && ok "$name"
    return $bad
}

run_core_case core_base    EMU_VENC_BYTE_COUNT=1234 V_FRAMES=8 || fail=1
run_core_case core_long    EMU_VENC_BYTE_COUNT=1234 V_FRAMES=35 || fail=1
run_core_case core_rc      EMU_VENC_BYTE_COUNT=2400 V_FRAMES=40 || fail=1
run_core_case core_q640    EMU_VENC_BYTE_COUNT=1234 V_FRAMES=2 V_W=640 V_H=480 V_BITRATE=2000000 || fail=1
run_core_case core_w200    EMU_VENC_BYTE_COUNT=1234 V_FRAMES=2 V_W=200 V_H=180 || fail=1
run_core_case core_fps15   EMU_VENC_BYTE_COUNT=1234 V_FRAMES=2 V_FPS=15 || fail=1
run_core_case core_intra15 EMU_VENC_BYTE_COUNT=1234 V_FRAMES=20 V_INTRA=15 || fail=1
run_core_case core_main    EMU_VENC_BYTE_COUNT=1234 V_FRAMES=2 V_PROFILE=4 || fail=1
run_core_case core_high    EMU_VENC_BYTE_COUNT=1234 V_FRAMES=2 V_PROFILE=16 || fail=1

echo
if [ "$fail" = 0 ]; then
    echo "PASS: all cases identical (modulo the documented differences, SPEC.md 11)"
else
    echo "FAIL: differences found (see above; raw runs in $OUT)"
fi
exit $fail
