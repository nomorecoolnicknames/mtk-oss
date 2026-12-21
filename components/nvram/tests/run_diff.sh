#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# run_diff.sh - the differential test.
#
# Builds the replacement, then runs tests/t_nvram against the stock libnvram.so
# and against the replacement, each in its own sandbox tree, and compares
#   - the transcript (handles, record geometry, versions, table lookups),
#   - the tree of files the run left behind, byte for byte,
#   - the log of file operations the two runs performed.
#
# Both runs execute the same binary under the same shim; the only difference is
# which libnvram.so is loaded.  The stock blob is always part of the comparison:
# a run without it proves nothing.
set -u
here=$(cd "$(dirname "$0")" && pwd)
repo=$(dirname "$here")
: "${RUN32:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
out=${BUILD_DIR:?set BUILD_DIR or run tests/run.sh <outdir>}
run32=$RUN32

pass=0
fail=0
note() { printf '%s\n' "$*"; }
check() {
    if [ "$1" = 0 ]; then
        note "PASS  $2"
        pass=$((pass + 1))
    else
        note "FAIL  $2"
        fail=$((fail + 1))
    fi
}

mkdir -p "$out/build" "$out/results"
cd "$repo" || exit 1

# ---------------------------------------------------------------- build
# One build script for every test: a clean clone plus one command per script.
if [ ! -f "$out/build/libnvram.so" ]; then bash "$here/build.sh" "$out" || exit 1; fi

# ------------------------------------------------- 1. libcustom_nvram table
note "== libcustom_nvram: record table, defaults, conversion functions"
"$run32" "$out/build/t_custom_nvram" /system/lib/libcustom_nvram.so \
    >"$out/results/custom.stock.txt" 2>&1
"$run32" "$out/build/t_custom_nvram" "$out/build/libcustom_nvram.so" \
    >"$out/results/custom.repl.txt" 2>&1
diff -u "$out/results/custom.stock.txt" "$out/results/custom.repl.txt" \
    >"$out/results/custom.diff"
check $? "record table identical to the blob ($(wc -l <"$out/results/custom.stock.txt") lines)"

# ------------------------------------------------------- 2. libnvram, read path
note "== libnvram: start-up, file handles, created files"
for who in stock repl; do
    tree="$out/results/tree.$who"
    "$here/setup_scenario.sh" "$tree" >/dev/null
    rm -f "$out/results/ops.$who.txt"
    lib=/system/lib/libnvram.so
    [ "$who" = repl ] && lib="$out/build/libnvram.so"
    NVRAM_ROOT="$tree" NVRAM_LOG="$out/results/ops.$who.txt" \
        "$run32" -E "LD_LIBRARY_PATH=$out/build:/system/lib:/system/vendor/lib" \
        "$out/build/t_nvram" "$lib" >"$out/results/run.$who.txt" 2>/dev/null
    # Operation log, minus loader noise.  Some of it is stock-side only: the
    # stock libnvram.so links the C++/fs_mgr stack (libfs_mgr.so, libc++.so)
    # that this C replacement deliberately does not, and that stack opens
    # files at init that have nothing to do with the NVRAM logic under test:
    #   /proc/cpuinfo      BoringSSL (libcrypto.so, reached via libfs_mgr ->
    #                      libselinux -> libcrypto) reads it once at init for
    #                      CPU feature detection
    #   /dev/kmsg          libfs_mgr calls klog_write (libcutils); the first
    #                      call runs klog_init, which opens /dev/kmsg
    #   /proc/filesystems  libfs_mgr reads it while parsing the fstab
    # Every path the NVRAM code itself touches is still compared.
    grep -vE '__properties|xlog|pmsg|cpu/online|filesystems|cpuinfo|kmsg|/dev/socket/logdw' \
        "$out/results/ops.$who.txt" | sed "s#$tree##g" \
        >"$out/results/ops.$who.clean"
    # content of every file the run left behind.  FILE_VER bytes 70..73 are
    # masked: record 0 differs on every stock run (SPEC.md).
    ( cd "$tree" && find . -type f | sort | while read -r f; do
        key=$(md5sum <"$f" | cut -d' ' -f1)
        case "$f" in
          */FILE_VER) key=$(python3 -c '
import hashlib,sys
# Compare the version file as the set of records that name something, and
# drop the size: the two libraries write two different but equally readable
# shapes of this file (5550 and 5624 bytes - see SPEC.md), so neither the
# size nor the number of records is comparable; every named record is.
d=open(sys.argv[1],"rb").read()
recs=sorted(d[i:i+74].split(b"\0")[0].decode("latin1")+"="+d[i+70:i+74].hex()
            for i in range(0,len(d)-73,74)
            if d[i:i+1] not in (b"", b"\0"))
print(hashlib.md5("|".join(recs).encode()).hexdigest(), len(recs))' "$f") ;;
        esac
        sz=$(stat -c %s "$f")
        case "$f" in */FILE_VER) sz=- ;; esac
        printf '%s %s %s\n' "$f" "$sz" "$key"
      done ) >"$out/results/files.$who.txt"
done
# The version file is compared by the set of records it holds (files.*.txt
# below), not by size: the two libraries write two different but both readable
# shapes of it - see SPEC.md.
for who in stock repl; do
    sed -e 's#^\(file /nvdata/APCFG/APRDCL/FILE_VER\).*#\1 <version file, compared by record set>#' \
        -e 's#^get(lid=-1,.*#get(lid=-1) <out of range: the blob reports memory, the replacement refuses>#' \
        "$out/results/run.$who.txt" >"$out/results/run.$who.norm"
done
diff -u "$out/results/run.stock.norm" "$out/results/run.repl.norm" \
    >"$out/results/nvram.diff"
check $? "NVM_Init state and file handles identical"
diff -u "$out/results/files.stock.txt" "$out/results/files.repl.txt" \
    >"$out/results/files.diff"
check $? "resulting file tree identical ($(wc -l <"$out/results/files.stock.txt") files)"
for who in stock repl; do
    # stat()/access() are queries: what must match is which files were opened
    # and created.
    # .tmpNNN is the temporary file the atomic write writes and renames, and a
    # directory open is the fsync after the rename: both are how a file is
    # written here, not a file that is created and kept.  results/*.tmp shows
    # them when a run is inspected by hand.
    # Two things are left out on purpose.  .tmpNNN is the temporary file the
    # atomic write writes and renames.  An open of the empty path is the stock
    # blob's own out-of-range bug: the test asks for LID -1, its bounds check
    # only looks at the upper end, and it opens &g_akCFG_File[-1]->cFileName,
    # which is the empty string.  The replacement refuses the LID; see
    # SPEC.md.
    awk '$1=="open" || $1=="openat" || $1=="mkdir" || $1=="unlink" || $1=="rename" {print $1, $2}' \
        "$out/results/ops.$who.clean" | grep -v '\.tmp[0-9]*$' \
        | grep -v '^open flags=\|^openat flags=' | sort -u \
        >"$out/results/opset.$who.txt"
done
diff -u "$out/results/opset.stock.txt" "$out/results/opset.repl.txt" \
    >"$out/results/ops.diff"
check $? "same set of files opened and created ($(wc -l <"$out/results/opset.stock.txt") paths)"
note "note: the exact call sequence differs in bookkeeping (extra stat()s and a"
note "      second version-file open in the blob); see results/ops.sequence.diff"
diff -u "$out/results/ops.stock.clean" "$out/results/ops.repl.clean" \
    >"$out/results/ops.sequence.diff"

# -------------------------------------------------------- 3. write path, both
note "== libnvram: write handle on a calibration record"
for who in stock repl; do
    tree="$out/results/wtree.$who"
    "$here/setup_scenario.sh" "$tree" >/dev/null
    lib=/system/lib/libnvram.so
    [ "$who" = repl ] && lib="$out/build/libnvram.so"
    NVRAM_ROOT="$tree" NVRAM_LOG=/dev/null \
        "$run32" -E "LD_LIBRARY_PATH=$out/build:/system/lib:/system/vendor/lib" \
        "$out/build/t_nvram" "$lib" --write >"$out/results/write.$who.txt" 2>/dev/null
    grep -A3 'lid=1,write' "$out/results/write.$who.txt" >"$out/results/write.$who.cut"
    ( cd "$tree" && find . -type f | sort | while read -r f; do
        key=$(md5sum <"$f" | cut -d' ' -f1)
        case "$f" in
          */FILE_VER) key=$(python3 -c '
import hashlib,sys
# Compare the version file as the set of records that name something, and
# drop the size: the two libraries write two different but equally readable
# shapes of this file (5550 and 5624 bytes - see SPEC.md), so neither the
# size nor the number of records is comparable; every named record is.
d=open(sys.argv[1],"rb").read()
recs=sorted(d[i:i+74].split(b"\0")[0].decode("latin1")+"="+d[i+70:i+74].hex()
            for i in range(0,len(d)-73,74)
            if d[i:i+1] not in (b"", b"\0"))
print(hashlib.md5("|".join(recs).encode()).hexdigest(), len(recs))' "$f") ;;
        esac
        sz=$(stat -c %s "$f")
        case "$f" in */FILE_VER) sz=- ;; esac
        printf '%s %s %s\n' "$f" "$sz" "$key"
      done ) >"$out/results/wfiles.$who.txt"
done
diff -u "$out/results/write.stock.cut" "$out/results/write.repl.cut" \
    >"$out/results/write.diff"
check $? "write handle behaviour identical"
diff -u "$out/results/wfiles.stock.txt" "$out/results/wfiles.repl.txt" \
    >"$out/results/wfiles.diff"
check $? "file tree after the write identical"

# --------------------------------------------------------- 4. write refusal
note "== libnvram: a file whose size does not match the table is not touched"
tree="$out/results/badsize"
"$here/setup_scenario.sh" "$tree" >/dev/null
mkdir -p "$tree/nvdata/APCFG/APRDCL"
printf 'this is not a 76 byte auxadc record' >"$tree/nvdata/APCFG/APRDCL/AUXADC"
before=$(md5sum <"$tree/nvdata/APCFG/APRDCL/AUXADC")
NVRAM_ROOT="$tree" NVRAM_LOG=/dev/null \
    "$run32" -E "LD_LIBRARY_PATH=$out/build:/system/lib:/system/vendor/lib" \
    "$out/build/t_nvram" "$out/build/libnvram.so" >"$out/results/badsize.txt" 2>/dev/null
after=$(md5sum <"$tree/nvdata/APCFG/APRDCL/AUXADC")
[ "$before" = "$after" ]
check $? "replacement left the mismatched file alone"

# ------------------------------------------------------- 5. the daemon, end to end
# The daemon is ours, so both runs execute the same daemon code; what changes
# is which libnvram/libcustom_nvram/... it loads.  stock2 exists to show that
# the normalisation below is enough: two stock runs must agree with each other
# before a stock/replacement difference can mean anything.  A daemon run
# sleeps ten seconds, so three runs is the slowest part of this script.
note "== nvram_daemon: one boot, stock libraries against the replacement"
for who in stock stock2 repl; do
    tree="$out/results/dtree.$who"
    "$here/setup_scenario.sh" "$tree" >/dev/null
    rm -f "$out/results/dops.$who.txt"
    libdir=/system/lib
    [ "$who" = repl ] && libdir="$out/build"
    NVRAM_ROOT="$tree" NVRAM_LOG="$out/results/dops.$who.txt" \
        "$run32" -E "LD_LIBRARY_PATH=$libdir:/system/lib:/system/vendor/lib" \
        "$out/build/nvram_daemon" >"$out/results/daemon.$who.txt" 2>&1
    sed "s#$tree##g" "$out/results/daemon.$who.txt" >"$out/results/daemon.$who.clean"
    # Same loader-noise filter as the library run above (stock-side-only
    # opens from the C++/fs_mgr stack the stock libnvram.so links).
    grep -vE '__properties|xlog|pmsg|cpu/online|filesystems|cpuinfo|kmsg|/dev/socket/logdw' \
        "$out/results/dops.$who.txt" | sed "s#$tree##g" \
        >"$out/results/dops.$who.clean"
    awk '$1=="open" || $1=="openat" || $1=="mkdir" || $1=="unlink" || $1=="rename" {print $1, $2}' \
        "$out/results/dops.$who.clean" | grep -v '\.tmp[0-9]*$' | sort -u \
        >"$out/results/dopset.$who.txt"
    # Log lines, normalised: the daemon runs seven threads, so the order of
    # their lines, the descriptor numbers they get, the errno text of an open
    # that failed in a different thread and how often a line repeats are all
    # schedule artefacts.  Two stock runs below show how far that goes.
    # Only the daemon's own messages, the HWMLIB lines it provokes and the
    # property traffic: those must match.  The NVRAM stack's internal debug
    # text is not compared, because the replacement words its own - the full
    # difference is in results/dlog.full.diff, and the record geometry the two
    # libraries report is compared by the (a) file tree and (b) path checks.
    awk '$1=="log" && $0 ~ /(NVRAM Daemon|\[wifi\]|Read NVRAM|Callback return|AP_CFG_RDCL_FILE_AUXADC|PROUDCT_INFO|null (gsensor|gyroscope|alsps)|stop due to err|write calibration done|NVRAM daemon |Total nvram Lid|Bin Region|Check FILE_VER|Begin excute|Ready|encrypted state|ro\.crypto|property error|init all threads|init Productinfo|HWMLIB|Combo chip|state: )/ \
          || $1=="property_get" || $1=="property_set"' \
        "$out/results/dops.$who.clean" \
        | sed -E 's/F(ID|D) [0-9]+/F\1 N/g;
                  s/\((No such file or directory|Not a typewriter|Invalid argument|Bad file number|Permission denied)\)/(errno)/g;
                  s/handle pointer: 0x[0-9a-f]+/handle pointer: 0xX/' \
        | sort -u >"$out/results/dlog.$who.txt"
    ( cd "$tree" && find . -type f | sort | while read -r f; do
        key=$(md5sum <"$f" | cut -d' ' -f1)
        case "$f" in
          */FILE_VER) key=$(python3 -c '
import hashlib,sys
# Compare the version file as the set of records that name something.  The
# stock library writes a leading record it never initialises (74 bytes of
# garbage that differ on every run, see SPEC.md), and its first-boot path
# produces that file one record shorter than its own update path does, so the
# record count itself is not comparable; every named record is.
d=open(sys.argv[1],"rb").read()
recs=sorted(d[i:i+74].split(b"\0")[0].decode("latin1")+"="+d[i+70:i+74].hex()
            for i in range(0,len(d)-73,74)
            if d[i:i+1] not in (b"", b"\0"))
print(hashlib.md5("|".join(recs).encode()).hexdigest(), len(recs))' "$f") ;;
        esac
        sz=$(stat -c %s "$f")
        case "$f" in */FILE_VER) sz=- ;; esac   # see the note above
        printf '%s %s %s\n' "$f" "$sz" "$key"
      done ) >"$out/results/dfiles.$who.txt"
done
diff -u "$out/results/dlog.stock.txt" "$out/results/dlog.stock2.txt" \
    >"$out/results/dlog.stability.diff"
check $? "two stock daemon runs agree once normalised \
($(wc -l <"$out/results/dlog.stock.txt") distinct lines)"
diff -u "$out/results/dlog.stock.txt" "$out/results/dlog.repl.txt" \
    >"$out/results/dlog.diff"
check $? "daemon log lines and property traffic identical"
diff -u "$out/results/dfiles.stock.txt" "$out/results/dfiles.repl.txt" \
    >"$out/results/dfiles.diff"
check $? "daemon left the same files behind ($(wc -l <"$out/results/dfiles.stock.txt") files)"
diff -u "$out/results/dopset.stock.txt" "$out/results/dopset.repl.txt" \
    >"$out/results/dopset.diff"
check $? "daemon opened and created the same paths"

note ""
note "passed $pass, failed $fail"
[ "$fail" = 0 ]
