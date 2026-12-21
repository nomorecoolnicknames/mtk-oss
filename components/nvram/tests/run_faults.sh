#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# run_faults.sh - what happens to a tree that already holds data when the
# storage misbehaves.
#
# The calibration and identity files must survive a
# full disk, a filesystem that refuses writes, a crash in the middle of a
# write, and a version file that has to be rewritten.  The shim
# (tests/sandbox.c) injects those faults; the same binary, the same tree and
# the same calls are used for the stock library and for the replacement.
#
# For the replacement the rule is checked after every run:
#   - no file that holds a record changed;
#   - the version file is either the one that was there or a complete new one
#     (record 0 is the magic, one header record plus one per LID) - never
#     half written, never empty.
#
# Run:  bash tests/run_faults.sh
set -u
here=$(cd "$(dirname "$0")" && pwd)
: "${RUN32:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
out=${BUILD_DIR:?set BUILD_DIR or run tests/run.sh <outdir>}
run32=$RUN32
results=$out/results
mkdir -p "$results"
if [ ! -f "$out/build/libnvram.so" ]; then bash "$here/build.sh" "$out" >/dev/null || { echo "build failed" >&2; exit 1; }; fi

# shellcheck source=/dev/null
. "$here/device_env.sh"
ver_new=$(nvram_verfile_size new)

pass=0
fail=0
check() {
    if [ "$1" = 0 ]; then
        echo "PASS  $2"
        pass=$((pass + 1))
    else
        echo "FAIL  $2"
        fail=$((fail + 1))
    fi
}
sums() { ( cd "$1" && find . -type f ! -name '*.tmp*' | sort | xargs md5sum ); }
run() { # <tree> <lib> <fault>
    local tree=$1 lib=$2 fault=${3:-}
    NVRAM_ROOT="$tree" NVRAM_LOG="$results/fault.${fault:-none}.$(basename "$tree").log" \
        NVRAM_FAULT="$fault" \
        NVRAM_FAULT_PATH=APCFG \
        "$run32" -E "LD_LIBRARY_PATH=$out/build:/system/lib:/system/vendor/lib" \
        "$out/build/t_files" "$lib" get "$(nvram_lid_list)" \
        >"$results/fault.${fault:-none}.$(basename "$tree").out" 2>/dev/null
}
# Is the version file either absent or a complete one?
complete_verfile() {
    local f=$1/nvdata/APCFG/APRDCL/FILE_VER
    [ -f "$f" ] || return 0
    [ "$(stat -c %s "$f")" = "$ver_new" ] || return 1
    head -c 14 "$f" | grep -q 'NVRAM_VER_INFO' || return 1
    return 0
}

echo "fault        form    stock                      replacement"
echo "------------ ------- -------------------------- --------------------------"
report=$results/faults.txt
: >"$report"

for fault in readonly shortwrite enospc crash renamefail; do
    for form in oldver missing; do
        base=$results/mx.$form.pristine
        [ -d "$base" ] || { echo "run tests/run_matrix.sh first" >&2; exit 1; }
        for who in stock repl; do
            tree=$results/fault.$fault.$form.$who
            rm -rf "$tree"
            cp -a "$base" "$tree"
            lib=/system/lib/libnvram.so
            [ "$who" = repl ] && lib=$out/build/libnvram.so
            before=$(sums "$tree")
            run "$tree" "$lib" "$fault"
            rc=$?
            after=$(sums "$tree")
            diff <(echo "$before") <(echo "$after") | sed -n 's/^> [0-9a-f]*  \.\///p' \
                | sort >"$results/fault.$fault.$form.$who.changed"
            complete_verfile "$tree"
            printf 'exit=%d verfile_whole=%d\n' "$rc" "$?" \
                >"$results/fault.$fault.$form.$who.status"
        done
        s=$(tr '\n' ' ' <"$results/fault.$fault.$form.stock.changed")
        r=$(tr '\n' ' ' <"$results/fault.$fault.$form.repl.changed")
        printf '%-12s %-7s %-26s %s\n' "$fault" "$form" "${s:--}" "${r:--}" | tee -a "$report"
        # replacement: no record file touched, version file whole or unchanged
        bad=$(grep -v 'APRDCL/FILE_VER$' "$results/fault.$fault.$form.repl.changed")
        [ -z "$bad" ]
        check $? "$fault/$form: replacement touched no record file${bad:+ (changed: $bad)}"
        grep -q 'verfile_whole=0' "$results/fault.$fault.$form.repl.status"
        check $? "$fault/$form: replacement left a whole version file"
    done
done

# The faults have to be able to destroy data, otherwise the checks above prove
# nothing.  Show one case where the stock library loses a record and the
# replacement does not.
echo
echo "== the same fault, both libraries, on WIFI and BT_Addr"
for fault in crash readonly; do
    for who in stock repl; do
        tree=$results/fault.$fault.oldver.$who
        for f in APCFG/APRDEB/BT_Addr APCFG/APRDEB/WIFI; do
            a=$(md5sum <"$results/mx.oldver.pristine/nvdata/$f")
            b=$(md5sum <"$tree/nvdata/$f")
            printf '%-10s %-6s %-22s %s\n' "$fault" "$who" "$f" \
                "$([ "$a" = "$b" ] && echo kept || echo LOST)"
        done
    done
done
# The stock library truncates the file it rewrites, so a crash or a refused
# write leaves it destroyed; ours writes a temporary file and renames.
[ "$(md5sum <"$results/fault.crash.oldver.repl/nvdata/APCFG/APRDEB/WIFI")" = \
  "$(md5sum <"$results/mx.oldver.pristine/nvdata/APCFG/APRDEB/WIFI")" ]
check $? "crash: replacement kept WIFI"
[ "$(md5sum <"$results/fault.readonly.oldver.repl/nvdata/APCFG/APRDEB/BT_Addr")" = \
  "$(md5sum <"$results/mx.oldver.pristine/nvdata/APCFG/APRDEB/BT_Addr")" ]
check $? "readonly: replacement kept BT_Addr"
# A half-written version file is worse than an old one: the size-0 rule in
# NVM_GetFileDesc must repair the case the stock library leaves behind.
tree=$results/fault.zero
rm -rf "$tree"
cp -a "$results/mx.oldver.pristine" "$tree"
: >"$tree/nvdata/APCFG/APRDCL/FILE_VER"
run "$tree" "$out/build/libnvram.so" "" >/dev/null
size=$(stat -c %s "$tree/nvdata/APCFG/APRDCL/FILE_VER")
[ "$size" = "$ver_new" ]
check $? "an empty version file is regenerated ($size bytes)"

echo
echo "passed $pass, failed $fail"
[ "$fail" = 0 ]
