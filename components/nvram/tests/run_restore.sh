#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# run_restore.sh - the branch NVM_GetFileDesc takes when a record file is
# missing, on a tree that has a /data/nvram/RestoreFlag.
#
# Why this scenario and not another empty tree: FileOp_RecoveryData writes
# /data/nvram/RestoreFlag (4 bytes, 12 34 56 78) after a successful bin-region
# restore, and nothing on this phone ever deletes it - not libnvram.so, not
# libfile_op.so, not nvram_daemon, not any init script.  So on any phone that
# has booted once, access("/data/nvram/RestoreFlag") succeeds for ever, and
# every record file that goes missing afterwards takes the restore branch.
#
# The stock library treats the restore as an attempt only: when it fails it
# falls through to "create the file from the table defaults".  The replacement
# used to answer fd -1 and never create the file, which on the phone means a
# calibration record that can never come back.
#
# Compare: the handle each LID gets, the bytes at the head of each record, and
# every file the run left behind.  Not the internal log text - see the note at
# the bottom.
#
# Run:  bash tests/run_restore.sh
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

LIDS=1,2,53,54

for side in stock repl; do
    tree=$results/restore.$side
    lib=/system/lib/libnvram.so
    [ "$side" = repl ] && lib="$out/build/libnvram.so"
    rm -rf "$tree"
    "$here/setup_scenario.sh" "$tree" >/dev/null
    # The flag FileOp_RecoveryData leaves behind, with its payload.
    printf '\x12\x34\x56\x78' >"$tree/nvdata/RestoreFlag"
    # No record files: every one of these LIDs has to come from somewhere.
    rm -f "$tree"/nvdata/APCFG/*/* 2>/dev/null
    rm -f "$results/restore.$side.log"
    NVRAM_ROOT="$tree" NVRAM_LOG="$results/restore.$side.log" \
        "$run32" -E "LD_LIBRARY_PATH=$out/build:/system/lib" \
        "$out/build/t_files" "$lib" get "$LIDS" \
        >"$results/restore.$side.txt" 2>&1
    echo $? >"$results/restore.$side.status"
    ( cd "$tree" && find . \( -type f -o -type l \) -print | LC_ALL=C sort \
        | while read -r f; do
              if [ -L "$f" ]; then echo "link  $(readlink "$f")  $f"
              else printf 'file  %8d  %s\n' "$(wc -c <"$f")" \
                       "$(md5sum <"$f" | cut -d' ' -f1)"; fi
          done ) >"$results/restore.$side.files"
    tr -d '\r' <"$results/restore.$side.log" | grep '^log NVRAM' \
        | sed -e 's/ FD [0-9][0-9]*/ FD N/' -e 's/0x[0-9a-f][0-9a-f]*/ADDR/g' \
        | sort -u >"$results/restore.$side.lines"
done

# The stock blob has to have run, or the comparison proves nothing.
check "$([ "$(cat "$results/restore.stock.status")" = 0 ] && echo 0 || echo 1)" \
      "the stock library ran"

diff -u "$results/restore.stock.txt" "$results/restore.repl.txt" \
    >"$results/restore.handles.diff"
check $? "same handles and record geometry as the stock library"

diff -u "$results/restore.stock.files" "$results/restore.repl.files" \
    >"$results/restore.files.diff"
check $? "same files left behind ($(wc -l <"$results/restore.stock.files") files)"

# The point of the scenario, stated as a check of its own so a regression is
# unmistakable: every record asked for must exist afterwards on both sides.
missing=0
for side in stock repl; do
    n=$(find "$results/restore.$side/nvdata/APCFG" -type f -name '*' 2>/dev/null | wc -l)
    [ "$n" -ge 4 ] || missing=$((missing + 1))
done
check "$([ "$missing" = 0 ] && echo 0 || echo 1)" \
      "both sides created every record that was asked for"

# The internal log text is not part of the comparison: two implementations of
# the same interface trace different steps, and asserting on it would only pin
# the tracing.  "$results/restore.lines.diff" is kept for reading.
diff -u "$results/restore.stock.lines" "$results/restore.repl.lines" \
    >"$results/restore.lines.diff"

echo
echo "passed $pass, failed $fail"
[ "$fail" = 0 ] || exit 1
