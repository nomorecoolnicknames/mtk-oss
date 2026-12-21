#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# run_misc.sh - the libnvram entry points no other test reaches, stock against
# replacement, on the same tree.
#
# Calls the libnvram exports the other tests do not reach on both libraries and
# compares answers, raw-partition bytes and the files they create.
#
# One command, no arguments, empty output directory, non-zero exit on any
# difference.  Run:  bash tests/run_misc.sh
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
cd "$repo" || exit 1
if [ ! -f "$out/build/libnvram.so" ]; then bash "$here/build.sh" "$out" || exit 1; fi

# shellcheck source=/dev/null
. "$here/device_env.sh"

# The "state" command probes two out-of-range LIDs.  They are derived from
# the device's own record table: the first LID past the end and one far
# beyond it (CT07: 74 and 99, the values the probe has always used).
nlids=$(nvram_lid_count)
probe1=$nlids
probe2=$((nlids + 25))

# The transcript of one run: what the library printed, plus the state of the
# tree it was pointed at.  The partition image is compared as a hash: it is
# where the journal, the backup flags and the counters live, and a single
# different byte there is a different library.
run_one() { # <command> <side> <lib>
    local cmd=$1 side=$2 lib=$3 tree=$results/misc.$1.$side
    rm -rf "$tree"
    "$here/setup_scenario.sh" "$tree" >/dev/null
    NVRAM_ROOT="$tree" NVRAM_LOG="$results/misc.$1.$side.log" NVRAM_LOG_IO=1 \
    NVRAM_PIN_TIME=1765430400 \
        "$run32" -E "LD_LIBRARY_PATH=$out/build:/system/lib" \
        "$out/build/t_misc" "$lib" "$cmd" "$probe1" "$probe2" \
        >"$results/misc.$1.$side.out" 2>&1
    echo "status=$?" >>"$results/misc.$1.$side.out"
    # The log the library writes through the sandbox: which paths it opened,
    # in order.  The journal timestamp and the sequence counter are the only
    # non-deterministic fields; the .out carries the journal bytes.
    if [ -f "$results/misc.$1.$side.log" ]; then
        sed -e 's/\b[0-9a-f]\{8\}//g' -e 's/fd=[0-9]*//' \
            "$results/misc.$1.$side.log" >"$results/misc.$1.$side.paths"
    else
        : >"$results/misc.$1.$side.paths"
    fi
    # The tree the run left behind, and the raw partition as a hash.
    # The version file is compared as the set of records it names, not as a
    # size: the two libraries write two different but both readable shapes of
    # it (one header record plus one per LID, and one more unused record
    # first - SPEC.md), and the update shape has four bytes the blob never
    # initialises.  Byte 70..73 of record 0 are masked for the same reason;
    # run_diff.sh does the same.
    ( cd "$tree" && find . \( -type f -o -type l \) -print | LC_ALL=C sort \
        | while read -r f; do
              if [ -L "$f" ]; then echo "link $f -> $(readlink "$f")"
              elif [ "$(basename "$f")" = FILE_VER ]; then
                  echo "file $f $(python3 -c '
import hashlib,sys
d=open(sys.argv[1],"rb").read()
recs=sorted(d[i:i+74].split(b"\0")[0].decode("latin1")+"="+d[i+70:i+74].hex()
            for i in range(0,len(d)-73,74)
            if d[i:i+1] not in (b"", b"\0"))
print(hashlib.md5("|".join(recs).encode()).hexdigest(), len(recs))' "$f") $(stat -c %a "$f")"
              else echo "file $f $(stat -c %s "$f") $(stat -c %a "$f")"; fi
          done ) >"$results/misc.$1.$side.files"
    sha256sum <"$tree/dev/block/mmcblk0p$NVRAM_NVRAM_PART" | cut -d' ' -f1 \
        >"$results/misc.$1.$side.part"
}

compare() { # <command> <description>
    local cmd=$1
    diff -u "$results/misc.$cmd.stock.out" "$results/misc.$cmd.repl.out" \
        >"$results/misc.$cmd.out.diff"
    check $? "$cmd: same answers ($(grep -c . "$results/misc.$cmd.stock.out") lines)"
    diff -u "$results/misc.$cmd.stock.files" "$results/misc.$cmd.repl.files" \
        >"$results/misc.$cmd.files.diff"
    check $? "$cmd: same files left behind ($(grep -c . "$results/misc.$cmd.stock.files") entries)"
    diff -u "$results/misc.$cmd.stock.part" "$results/misc.$cmd.repl.part" \
        >"$results/misc.$cmd.part.diff"
    check $? "$cmd: same raw nvram partition"
}

for cmd in boot backup logs restore flags version erase state; do
    echo "== $cmd"
    for side in stock repl; do
        lib=/system/lib/libnvram.so
        [ "$side" = repl ] && lib="$out/build/libnvram.so"
        run_one "$cmd" "$side" "$lib"
    done
    compare "$cmd"
done

echo
echo "passed $pass, failed $fail"
[ "$fail" = 0 ]
