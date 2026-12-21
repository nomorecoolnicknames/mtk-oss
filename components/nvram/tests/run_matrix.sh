#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# run_matrix.sh - the populated-tree matrix: stock library against the
# replacement, on a tree that already holds calibration data.
#
# The tree is populated first (t_populate: every record file present, right
# size, non-default content, valid checksum), then one library is pointed at it
# and the files it changed are listed.
#
# Eight shapes of APCFG/APRDCL/FILE_VER are tried, including both forms the
# stock library itself writes and four damaged ones.  For each, the table below
# says what each side changed.  The hard rule for the replacement is:
#
#   no file that already holds a record may be replaced with its defaults,
#   whatever the version file says.
#
# so the script fails if any record file changes on our side, and it prints the
# stock side for the record.
set -u
here=$(cd "$(dirname "$0")" && pwd)
repo=$(dirname "$here")
: "${RUN32:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
out=${BUILD_DIR:?set BUILD_DIR or run tests/run.sh <outdir>}
run32=$RUN32
stock_lib=/system/lib/libnvram.so
stock_custom=/system/lib/libcustom_nvram.so
repl_lib=$out/build/libnvram.so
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
run() { # <tree> <lib> <args...>
    local tree=$1 lib=$2
    shift 2
    NVRAM_ROOT="$tree" NVRAM_LOG=/dev/null \
        "$run32" -E "LD_LIBRARY_PATH=$out/build:/system/lib:/system/vendor/lib" \
        "$out/build/t_files" "$lib" "$@" 2>/dev/null
}
sums() { ( cd "$1" && find . -type f | sort | xargs md5sum ); }
changed() { diff <(echo "$1") <(echo "$2") | sed -n 's/^> [0-9a-f]*  \.\///p' | sort; }

lids=$(nvram_lid_list)
# BT_Addr (1), AUXADC (2), HWMON_ACC (12), WIFI (53), WIFI_CUSTOM (54),
# PRODUCT_INFO (59): identity and calibration.  LID 49 + n is custom entry n,
# so WIFI is 53, not 54 - the two version-file shapes differ by one record and
# that off-by-one is exactly what the two version shapes differ by one record.
key_lids=1,2,12,53,54,59

echo "form           stock changed                     replacement changed"
echo "-------------- ---------------------------------- ----------------------------------"
report=$results/matrix.txt
: >"$report"

for form in new update missing truncate garbage legacy oldver wrongcs badsize; do
    base=$results/mx.$form
    rm -rf "$base"
    bash "$here/setup_scenario.sh" "$base" >/dev/null
    NVRAM_ROOT="$base" "$run32" "$out/build/t_populate" "$stock_custom" "$form" \
        >/dev/null 2>&1
    rm -rf "$results/mx.$form.pristine"
    cp -a "$base" "$results/mx.$form.pristine"
    for who in stock repl; do
        tree=$results/mx.$form.$who
        rm -rf "$tree"
        cp -a "$base" "$tree"
        lib=$stock_lib
        [ "$who" = repl ] && lib=$repl_lib
        before=$(sums "$tree")
        run "$tree" "$lib" get "$lids" >"$results/mx.$form.$who.get.txt"
        run "$tree" "$lib" put "$key_lids" >"$results/mx.$form.$who.put.txt"
        after=$(sums "$tree")
        changed "$before" "$after" >"$results/mx.$form.$who.changed"
    done
    s=$(tr '\n' ' ' <"$results/mx.$form.stock.changed" | sed 's/ $//')
    r=$(tr '\n' ' ' <"$results/mx.$form.repl.changed" | sed 's/ $//')
    printf '%-14s %-34s %s\n' "$form" "${s:--}" "${r:--}" | tee -a "$report"
    # The rule: on our side only the version file may change.
    bad=$(grep -v 'APRDCL/FILE_VER$' "$results/mx.$form.repl.changed" | tr '\n' ' ')
    [ -z "$bad" ]
    check $? "$form: replacement changed no record file${bad:+ (changed: $bad)}"
done

# Request order matters to the stock library: with the version file in the
# shape its own update path leaves behind, the first call decides.  LID 0
# regenerates the file (bookkeeping only), any other LID is treated as a
# version mismatch and reset to the defaults.  The matrix above asks for LID 0
# first, exactly as nvram_daemon does; here the same tree is asked for WIFI
# first.
echo
echo "== header-2 version file, WIFI asked for before LID 0"
for who in stock repl; do
    tree=$results/order.$who
    rm -rf "$tree"
    cp -a "$results/mx.update.pristine" "$tree"
    lib=$stock_lib
    [ "$who" = repl ] && lib=$repl_lib
    before=$(sums "$tree")
    run "$tree" "$lib" get 53,54,1 >"$results/order.$who.txt"
    after=$(sums "$tree")
    changed "$before" "$after" >"$results/order.$who.changed"
done
echo "stock changed: $(tr '\n' ' ' <"$results/order.stock.changed")"
echo "replacement changed: $(tr '\n' ' ' <"$results/order.repl.changed")"
for f in APCFG/APRDEB/WIFI APCFG/APRDEB/BT_Addr; do
    a=$(md5sum <"$results/mx.update.pristine/nvdata/$f")
    b=$(md5sum <"$results/order.repl/nvdata/$f")
    [ "$a" = "$b" ]
    check $? "$f: replacement kept it when asked for before LID 0"
done

# The first-boot version file the stock daemon writes on
# the first boot of a fresh phone (one header record plus one record per LID,
# record 0 is the magic), with a populated tree underneath.
echo
echo "== first-boot version file, identity and calibration records"
tree=$results/loss2.base
rm -rf "$tree"
bash "$here/setup_scenario.sh" "$tree" >/dev/null
# What the stock library leaves when it creates the version file.
NVRAM_ROOT="$tree" "$run32" -E "LD_LIBRARY_PATH=/system/lib:/system/vendor/lib" \
    "$out/build/t_files" "$stock_lib" get 0 >/dev/null 2>&1
size=$(stat -c %s "$tree/nvdata/APCFG/APRDCL/FILE_VER")
[ "$size" = "$ver_new" ]
check $? "the stock library writes a $ver_new-byte version file on a fresh tree"
# And what the stock daemon leaves on a tree of its own (ten second sleep).
dtree=$results/loss2.daemon
rm -rf "$dtree"
bash "$here/setup_scenario.sh" "$dtree" >/dev/null
NVRAM_ROOT="$dtree" NVRAM_LOG=/dev/null \
    "$run32" -E "LD_LIBRARY_PATH=/system/lib:/system/vendor/lib" \
    "$out/build/nvram_daemon" >/dev/null 2>&1
size=$(stat -c %s "$dtree/nvdata/APCFG/APRDCL/FILE_VER")
[ "$size" = "$ver_new" ]
check $? "the stock daemon writes a $ver_new-byte version file on the first boot"
# Populate the records underneath that file, keeping the daemon's version file.
keep=$tree/nvdata/APCFG/APRDCL/FILE_VER
cp "$keep" "$results/loss2.FILE_VER"
NVRAM_ROOT="$tree" "$run32" "$out/build/t_populate" "$stock_custom" new >/dev/null 2>&1
cp "$results/loss2.FILE_VER" "$keep"
for who in stock repl; do
    t=$results/loss2.$who
    rm -rf "$t"
    cp -a "$tree" "$t"
    lib=$stock_lib
    [ "$who" = repl ] && lib=$repl_lib
    before=$(sums "$t")
    run "$t" "$lib" get "$lids" >"$results/loss2.$who.txt"
    after=$(sums "$t")
    changed "$before" "$after" >"$results/loss2.$who.changed"
done
echo "stock changed: $(tr '\n' ' ' <"$results/loss2.stock.changed")"
echo "replacement changed: $(tr '\n' ' ' <"$results/loss2.repl.changed")"
for f in APCFG/APRDEB/BT_Addr APCFG/APRDEB/WIFI APCFG/APRDEB/PRODUCT_INFO \
         media/Audio_Sph APCFG/APRDCL/HWMON_ACC; do
    a=$(md5sum <"$results/loss2.stock/nvdata/$f")
    b=$(md5sum <"$results/loss2.repl/nvdata/$f")
    [ "$a" = "$b" ]
    check $? "$f: replacement ends up with the same bytes as the stock library"
done

# A record file that holds data must survive a run even when the version file
# claims a version the table does not have.
echo
echo "== a version file that claims every record is old"
tree=$results/oldver.base
rm -rf "$tree"
bash "$here/setup_scenario.sh" "$tree" >/dev/null
NVRAM_ROOT="$tree" "$run32" "$out/build/t_populate" "$stock_custom" oldver >/dev/null 2>&1
cp -a "$tree" "$results/oldver.repl"
before=$(sums "$results/oldver.repl")
run "$results/oldver.repl" "$repl_lib" get "$lids" >"$results/oldver.repl.txt"
after=$(sums "$results/oldver.repl")
changed "$before" "$after" >"$results/oldver.repl.changed"
bad=$(grep -v 'APRDCL/FILE_VER$' "$results/oldver.repl.changed" | tr '\n' ' ')
[ -z "$bad" ]
check $? "oldver: replacement kept every record file${bad:+ (changed: $bad)}"
# and the version file now records the table's versions, so a later stock
# library does not reset them (this is the point of recording it).
grep -q 'BT_Addr' "$results/oldver.repl/nvdata/APCFG/APRDCL/FILE_VER"
check $? "oldver: replacement's version file still lists the records"

echo
echo "passed $pass, failed $fail"
[ "$fail" = 0 ]
