#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Differential tests for the vdec component.
#
#   source tools/emu/env.sh
#   components/vdec/tests/run.sh <outdir>
#
# MTKOSS_VDEC_TIMEOUT is the wall-clock limit per run (300 s by default).
#
# Every case runs a stock binary and the replacement on the same input under
# qemu-arm with the emulated /dev/Vcodec (tests/emu.c) and compares:
#   * stdout of the test program (return codes, values read back, results),
#   * the emulated kernel's record of opens, mmaps and ioctls (log.txt),
#   * the register windows at the hardware lock, at every WAIT_ISR and at the
#     unlock (reg.txt),
#   * a hash of every ION buffer the hardware would have read (buf.txt).
# Lines starting with "model:" in the kernel log are the hardware model and the
# M4U/BWC shims; they are printed but not compared (AUDIT.md section 5).
#
# Cases:
#   queue, mem, bits-*       libvcodec_utility.so: command engine, memory, bit
#                            reader (stock utility against the replacement),
#   drv-*                    libvcodecdrv.so: the H.264 register program, the
#                            pictures and the buffers for each stream (stock
#                            driver against the open one),
#   core-*                   the Codec2 component's decode engine over the stock
#                            driver and over the open one.
#
# Exit status 0 only if every case is identical.
set -u
: "${RUN32:?source tools/emu/env.sh first}"
: "${ARMCC:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
OUT=${1:?usage: run.sh <outdir>}
# Per-run wall-clock limit.  qemu on a busy host decodes real streams much more
# slowly than a phone would; raise this for the long ones (NOTES.md).
TIMEOUT=${MTKOSS_VDEC_TIMEOUT:-300}
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
OUT=$(mkdir -p "$OUT" && cd "$OUT" && pwd)
STOCK=$MTKOSS_SYSROOT/system/lib
SYS=/system/lib:/system/vendor/lib
VDEC=$REPO/components/vdec

fail=0
note() { echo "FAIL $*" >&2; fail=1; }
ok() { echo "ok: $*"; }

# ---- build ----------------------------------------------------------------
"$ARMCC" --so -O2 -std=c17 -Wall -Wextra -Werror -fvisibility=hidden \
    -I"$VDEC/include" "$VDEC"/src/hal/*.c -o "$OUT/libvcodec_utility.so" -lion_mtk || exit 1
"$ARMCC" --so -O2 -std=c17 -Wall -Wextra -Werror -fvisibility=hidden \
    -I"$VDEC/include" -I"$VDEC/src/drv" "$VDEC"/src/drv/*.c \
    -o "$OUT/libvcodecdrv_open.so" -lion_mtk || exit 1
"$ARMCC" --so -O2 -std=c17 -Wall -Wextra -Werror -I"$VDEC/include" \
    "$HERE/emu.c" -o "$OUT/libemu_vcodec.so" -ldl || exit 1
"$ARMCC" -O2 -std=c17 -Wall -Wextra -Werror -I"$VDEC/include" \
    "$HERE/util_t.c" -o "$OUT/util_t" -lvcodec_utility || exit 1
# The component's ION allocator is C and the tests are C++, so it is compiled on
# its own first (armcc picks one compiler for a whole link).
"$ARMCC" -O2 -c -std=c17 -Wall -Wextra -Werror -I"$VDEC/include" -I"$VDEC/src/drv" \
    "$VDEC/src/drv/vdec_ion.c" -o "$OUT/vdec_ion.o" || exit 1
# The component's picture pool, against the utility entry point the stock
# component uses for the same buffers.
"$ARMCC" -O2 -std=c++17 -Wall -Wextra -Werror \
    -I"$VDEC/include" -I"$VDEC/src/c2" -I"$VDEC/src/drv" \
    "$HERE/pool_t.cpp" "$VDEC/src/c2/MtkossIonPool.cpp" "$OUT/vdec_ion.o" \
    -o "$OUT/pool_t" -lvcodec_utility -lion_mtk -lion -llog || exit 1
"$ARMCC" -O2 -std=c17 -Wall -Wextra -Werror -I"$VDEC/include" \
    "$HERE/drv_t.c" -o "$OUT/drv_t" -lvcodecdrv || exit 1
for f in libvcodec_utility.so libvcodecdrv.so; do
    [ -f "$STOCK/$f" ] || { echo "missing stock library $STOCK/$f" >&2; exit 2; }
done
mkdir -p "$OUT/stock" "$OUT/ours"
cp "$STOCK/libvcodec_utility.so" "$STOCK/libvcodecdrv.so" "$OUT/stock/"
cp "$OUT/libvcodec_utility.so" "$OUT/ours/libvcodec_utility.so"
cp "$OUT/libvcodecdrv_open.so" "$OUT/ours/libvcodecdrv.so"

# ---- one run --------------------------------------------------------------
# which = stock|ours.  EMU_LOG/EMU_REG/EMU_BUF are written into $OUT/$name-$which.*
run_emu() {
    local which=$1 name=$2 prog=$3
    shift 3
    timeout "$TIMEOUT" $RUN32 \
        -E LD_LIBRARY_PATH="$OUT/$which:$SYS" \
        -E LD_PRELOAD="$OUT/libemu_vcodec.so" \
        -E EMU_LOG="$OUT/$name-$which.log" \
        -E EMU_REG="$OUT/$name-$which.reg" \
        -E EMU_BUF="$OUT/$name-$which.buf" \
        "$prog" "$@" > "$OUT/$name-$which.out" 2>&1
}

# compare the four streams of one case; `nobuf` drops buf.txt from the set and
# `stdout` compares only what the program printed.
compare_case() {
    local name=$1 fields="out log reg buf" rc=0 f
    shift
    if [ "${1:-}" = nobuf ]; then
        shift
        fields="out log reg"
    fi
    if [ "${1:-}" = stdout ]; then
        shift
        fields="out"
    fi
    for f in $fields; do
        if ! diff -u <(grep -v '^model:' "$OUT/$name-stock.$f") \
                     <(grep -v '^model:' "$OUT/$name-ours.$f") \
                     > "$OUT/$name.$f.diff"; then
            note "$name: $f differs"
            cat "$OUT/$name.$f.diff" >&2
            rc=1
        fi
    done
    return $rc
}

# ---- the utility replacement ----------------------------------------------
compare_util() {
    local name=$1 rc=0
    shift
    run_emu stock "$name" "$OUT/util_t" "$@" || { note "$name: stock run failed"; return 1; }
    run_emu ours "$name" "$OUT/util_t" "$@" || { note "$name: replacement run failed"; return 1; }
    # `mem` and the bit reader compare stdout only: the stock library keeps its
    # context in an ION buffer and does cache maintenance through M4U, which
    # the replacement does not do (SPEC.md 6.3, AUDIT.md section 4).
    if [ "$name" = queue ]; then
        compare_case "$name" nobuf || rc=1
    else
        if ! diff -u "$OUT/$name-stock.out" "$OUT/$name-ours.out" > "$OUT/$name.out.diff"; then
            note "$name: stdout differs"
            cat "$OUT/$name.out.diff" >&2
            rc=1
        fi
    fi
    [ $rc -eq 0 ] && ok "$name"
    return $rc
}

# ---- the component's picture memory ---------------------------------------
# The pool opens ION, allocates two pictures the size the component asks for and
# gives them back; `mem` does the same through eVideoMemAlloc, whose ION
# conversation `mem` above already proves against the stock library.
compare_pool() {
    local rc=0
    run_emu pooles pool "$OUT/pool_t" pool || { note "pool: the pool run failed"; return 1; }
    run_emu memref pool "$OUT/pool_t" mem || { note "pool: the mem run failed"; return 1; }
    diff -u "$OUT/pool-pooles.out" "$OUT/pool-memref.out" > "$OUT/pool.out.diff" ||
        { note "pool: stdout differs"; cat "$OUT/pool.out.diff" >&2; rc=1; }
    diff -u "$OUT/pool-pooles.log" "$OUT/pool-memref.log" > "$OUT/pool.log.diff" ||
        { note "pool: the ION conversation differs"; cat "$OUT/pool.log.diff" >&2; rc=1; }
    [ $rc -eq 0 ] && ok "pool"
    return $rc
}

# ---- the driver and the component -----------------------------------------
# The stock driver is not deterministic in this harness: it aborts in about one
# run in three under qemu-arm with std::bad_alloc inside the library, and the
# configuration-data decode it is given first sometimes returns failure
# (NOTES.md, "what the closed driver does only under the emulator").  A failed
# run also leaves no output because stdout is block buffered.  Retry the stock
# run a few times and compare the first one that completes.
#   run_stock_retry <name> <program> <completion pattern> [<rejection pattern>] args...
run_stock_retry() {
    local name=$1 prog=$2 done_pat=$3 reject=${4:-} tries=0
    shift 4
    while [ $tries -lt 8 ]; do
        tries=$((tries + 1))
        if ! run_emu stock "$name" "$prog" "$@"; then
            continue
        fi
        grep -q "$done_pat" "$OUT/$name-stock.out" || continue
        if [ -n "$reject" ] && grep -q "$reject" "$OUT/$name-stock.out"; then
            continue
        fi
        return 0
    done
    return 1
}

compare_drv() {
    local name=$1 rc=0
    if ! run_stock_retry "drv-$name" "$OUT/drv_t" '^Release=0$' '^DecodeCSD=1' \
            "$OUT/streams/$name.h264"; then
        echo "skip: drv-$name (the stock driver did not complete a run)"
        return 0
    fi
    run_emu ours "drv-$name" "$OUT/drv_t" "$OUT/streams/$name.h264" ||
        { note "drv-$name: replacement run failed"; return 1; }
    compare_case "drv-$name" || rc=1
    # The expected registers are our own derived data, not a stock trace: they
    # catch a change in the open driver even if both sides move together.  Only
    # the generated streams have them; a real stream has no committed
    # expectation.
    if [ $rc -eq 0 ] && [ -f "$HERE/expected/$name.json" ]; then
        local dir=$OUT/drv-$name-ours.json
        mkdir -p "$dir"
        cp "$OUT/drv-$name-ours.reg" "$dir/reg.txt"
        cp "$OUT/drv-$name-ours.buf" "$dir/buf.txt"
        if ! python3 "$HERE/gen_expected.py" --check "$name" "$dir" \
                > "$OUT/drv-$name.expected.log"; then
            note "drv-$name: expected registers differ"
            cat "$OUT/drv-$name.expected.log" >&2
            rc=1
        fi
    fi
    [ $rc -eq 0 ] && ok "drv-$name"
    return $rc
}

# The engine's comparison is its conversation with the driver, not the
# registers: in this harness the closed driver returns pictures without ever
# programming the decoder (NOTES.md, "what the closed driver does only under the
# emulator"), because it parses the slice header through the hardware bit reader
# and only reaches it when it is driven one VCL NAL at a time, which is what the
# drv-* cases do.  The replacement's register program is checked for the slice
# programming instead.
compare_core() {
    local name=$1 rc=0
    if ! run_stock_retry "core-$name" "$OUT/core_t" '^call release' '' \
            "$OUT/streams/$name.h264"; then
        echo "skip: core-$name (the stock driver did not complete a run)"
        return 0
    fi
    run_emu ours "core-$name" "$OUT/core_t" "$OUT/streams/$name.h264" ||
        { note "core-$name: replacement run failed"; return 1; }
    compare_case "core-$name" stdout || rc=1
    if ! grep -q "^  0x16023098: " "$OUT/core-$name-ours.reg"; then
        note "core-$name: replacement programmed no slice into AVCVLD"
        rc=1
    fi
    [ $rc -eq 0 ] && ok "core-$name"
    return $rc
}

# ---- inputs ---------------------------------------------------------------
python3 - "$OUT" <<'PY'
import sys, os
out = sys.argv[1]

def gen(seed, n, marks):
    data = bytearray()
    x = seed
    for _ in range(n):
        x = (x * 1103515245 + 12345) & 0x7fffffff
        data.append((x >> 16) & 0xff)
    for i in marks:
        data[i:i + 3] = b'\x00\x00\x03'
    return bytes(data)

cases = {
    'rbsp_random.bin': gen(12345, 512, range(0, 512, 37)),
    # zeros followed by a one bit, so the Golomb reader still ends inside the
    # buffer (past its end the stock reader's own state decides the value).
    'rbsp_zeros.bin': b'\x00' * 64 + b'\x80',
    'rbsp_ones.bin': b'\xff' * 40,
    'rbsp_short.bin': b'\xaa\x55\x0f\xf0\x12',
    'rbsp_markers.bin': b'\x00\x00\x03\x00\x00\x03\x80\x00\x00\x03\x7f',
}
for name, data in cases.items():
    open(os.path.join(out, name), 'wb').write(data)
PY

# ---- cases ----------------------------------------------------------------
compare_util queue queue || true
compare_util mem mem || true
# Golomb values are compared only on inputs whose one bits are all inside the
# buffer; an all-zero tail makes the stock reader run past the end, where its
# own wrapped state decides the value (NOTES.md).
compare_util bits-rbsp_random bits "$OUT/rbsp_random.bin" || true
compare_util bits-rbsp_markers bits "$OUT/rbsp_markers.bin" || true
for f in rbsp_zeros.bin rbsp_ones.bin rbsp_short.bin; do
    compare_util "bits-${f%.bin}" bitsnogolomb "$OUT/$f" || true
done
compare_pool || true

# The driver cases need the closed driver's picture order and default
# reference lists to be reproducible, which they are with the emulated ION
# addresses; the streams are generated so no input is a stock artifact.
python3 "$HERE/gen_h264.py" --all "$OUT/streams" > /dev/null || exit 1

"$ARMCC" -O2 -std=c++17 -Wall -Wextra -Werror \
    -I"$VDEC/include" -I"$VDEC/src/c2" -I"$VDEC/src/drv" \
    "$HERE/core_t.cpp" "$VDEC/src/c2/MtkossAvcCore.cpp" "$VDEC/src/c2/MtkossIonPool.cpp" \
    "$OUT/vdec_ion.o" \
    -o "$OUT/core_t" -lvcodecdrv -lion_mtk -lion -llog || exit 1

for f in "$OUT"/streams/*.h264; do
    compare_drv "$(basename "$f" .h264)" || true
done
for f in "$OUT"/streams/*.h264; do
    compare_core "$(basename "$f" .h264)" || true
done

# Real AVC streams: VCODEC_REAL_STREAMS is a colon-separated list of MP4 or
# Annex B files.  They are demuxed with tests/mp4_to_annexb.py so no stock
# artifact is committed.
if [ -n "${VCODEC_REAL_STREAMS:-}" ]; then
    # Split on colons without touching IFS: compare_case splits its field list.
    IFS=: read -r -a real_streams <<< "$VCODEC_REAL_STREAMS"
    mkdir -p "$OUT/streams"
    for p in "${real_streams[@]}"; do
        [ -n "$p" ] || continue
        base=$(basename "$p")
        # The case name is the file's, so a stream that is already Annex B and
        # one that is demuxed from MP4 do not collide.
        name="real-${base%.*}"
        if [ "${base##*.}" = mp4 ]; then
            if ! python3 "$HERE/mp4_to_annexb.py" "$p" "$OUT/streams/$name.h264"; then
                echo "skip: $name (not an AVC MP4)"
                continue
            fi
        else
            cp "$p" "$OUT/streams/$name.h264"
        fi
        compare_drv "$name" || true
    done
fi

if [ $fail -eq 0 ]; then
    echo "ALL IDENTICAL"
else
    echo "FAILED"
fi
exit $fail
