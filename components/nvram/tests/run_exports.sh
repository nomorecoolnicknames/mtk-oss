#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# run_exports.sh - does every blob in the system tree still resolve the symbols
# it takes from the libraries this stream replaces?
#
#   part 1  tests/check_exports.py: every dynamic symbol of the five stock
#           libraries, against the 1267 ELF files of the phone's system tree.
#   part 2  tests/t_checkdata.c: NVM_CheckData_OneFile is exported by the stock
#           library and called by nothing in that tree, so the only way to see
#           it break is to resolve it by name - which is what the test does,
#           and then it calls it on both libraries and compares.
#
# One command, no arguments, empty output directory, non-zero exit on a
# difference.  Run:  bash tests/run_exports.sh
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

# ------------------------------------------------ 1. the export comparison
echo "== exports: the five replaced libraries against every user in the tree"
python3 "$here/check_exports.py" "$out/build" >"$results/exports.txt" 2>&1
check $? "every symbol a consumer needs is exported (results/exports.txt)"
grep -E '^(note|  lib|scanned|FAIL|PASS)' "$results/exports.txt" | sed 's/^/      /'

# ---------------------------------------- 2. NVM_CheckData_OneFile by dlsym
# Both scenarios write into their own tree; the stock library and the
# replacement see the same one.
echo "== NVM_CheckData_OneFile: resolved by name, called, compared"
for scen in nomap badsum; do
    for who in stock repl; do
        tree=$results/cd.$scen.$who
        rm -rf "$tree"
        "$here/setup_scenario.sh" "$tree" >/dev/null
        lib=/system/lib/libnvram.so
        [ "$who" = repl ] && lib="$out/build/libnvram.so"
        log=$results/checkdata.$scen.$who.log
        rm -f "$log"
        NVRAM_ROOT="$tree" NVRAM_LOG="$log" \
            "$run32" -E "LD_LIBRARY_PATH=$out/build:/system/lib" \
            "$out/build/t_checkdata" "$lib" "$scen" \
            >"$results/checkdata.$scen.$who.out" 2>&1
        rc=$?
        # The log line for a resolved pointer carries its address.
        sed -e 's/at 0x[0-9a-f]*/at ADDR/' "$results/checkdata.$scen.$who.out" \
            >"$results/checkdata.$scen.$who.norm"
        tr -d '\r' <"$log" | grep -v '^$' | grep '^log NVRAM' \
            >"$results/checkdata.$scen.$who.log.norm"
        echo "$rc" >"$results/checkdata.$scen.$who.status"
    done
    check_rc=0
    [ "$(cat "$results/checkdata.$scen.stock.status")" = 0 ] || check_rc=1
    [ "$(cat "$results/checkdata.$scen.repl.status")" = 0 ] || check_rc=1
    check $check_rc "$scen: the symbol resolves and the call returns on both"
    diff -u "$results/checkdata.$scen.stock.norm" \
            "$results/checkdata.$scen.repl.norm" \
            >"$results/checkdata.$scen.diff"
    check $? "$scen: same output as the stock library"
    diff -u "$results/checkdata.$scen.stock.log.norm" \
            "$results/checkdata.$scen.repl.log.norm" \
            >"$results/checkdata.$scen.log.diff"
    check $? "$scen: same log lines as the stock library ($(wc -l <"$results/checkdata.$scen.stock.log.norm") lines)"

    # A missing export must fail the run, not be skipped: the stock side has to
    # have resolved it too, or the comparison proves nothing.
    if grep -q 'MISSING NVM_CheckData_OneFile' "$results/checkdata.$scen.stock.norm"; then
        check 1 "$scen: the stock library exports the symbol (harness broken)"
    fi
done

echo
echo "passed $pass, failed $fail"
[ "$fail" = 0 ] || exit 1
