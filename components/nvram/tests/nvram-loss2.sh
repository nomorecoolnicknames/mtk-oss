#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# nvram-loss2.sh - populated tree with both version shapes: records must keep their bytes.
#
# A tree populated the way a phone in use has it,
# with a FILE_VER in each of the two shapes the stock library writes, ran the
# stock libnvram.so and the replacement over a copy each, and listed which
# files each side changed.  The finding was that the replacement reset
# APRDEB/BT_Addr while the stock library kept it.
#
# This is that check, self-contained (builds, makes its own trees, needs
# nothing but a clean clone) and with the invariant asserted:
#
#   neither library may replace a record that already holds data, in either
#   shape of the version file.
#
# Run:  bash tests/nvram-loss2.sh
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
ver_update=$(nvram_verfile_size update)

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
sums() { ( cd "$1" && find . -type f | sort | xargs md5sum ); }
run() { # <tree> <lib>
    NVRAM_ROOT="$1" NVRAM_LOG=/dev/null \
        "$run32" -E "LD_LIBRARY_PATH=$out/build:/system/lib:/system/vendor/lib" \
        "$out/build/t_files" "$2" get "$(nvram_lid_list)" 2>/dev/null
}

for form in new update; do
    case $form in
    new)    shape="$ver_new bytes, record 0 is the magic: what the daemon writes on the first boot" ;;
    update) shape="$ver_update bytes, one unused record first: what the library's update path writes" ;;
    esac
    echo "== FILE_VER $shape"
    base=$results/loss2b.$form
    rm -rf "$base"
    bash "$here/setup_scenario.sh" "$base" >/dev/null
    NVRAM_ROOT="$base" "$run32" "$out/build/t_populate" \
        /system/lib/libcustom_nvram.so "$form" >/dev/null 2>&1
    size=$(stat -c %s "$base/nvdata/APCFG/APRDCL/FILE_VER")
    [ "$size" = "$([ "$form" = new ] && echo "$ver_new" || echo "$ver_update")" ]
    check $? "version file is $size bytes"

    for who in stock repl; do
        tree=$results/loss2b.$form.$who
        rm -rf "$tree"
        cp -a "$base" "$tree"
        lib=/system/lib/libnvram.so
        [ "$who" = repl ] && lib=$out/build/libnvram.so
        before=$(sums "$tree")
        run "$tree" "$lib" >"$results/loss2b.$form.$who.txt"
        after=$(sums "$tree")
        diff <(echo "$before") <(echo "$after") | sed -n 's/^> [0-9a-f]*  \.\///p' \
            | sort >"$results/loss2b.$form.$who.changed"
        echo "  $who changed: $(tr '\n' ' ' <"$results/loss2b.$form.$who.changed")"
    done
    # every record file has to come
    # out of the run unchanged on both sides.
    for who in stock repl; do
        bad=$(grep -v 'APRDCL/FILE_VER$' "$results/loss2b.$form.$who.changed" | tr '\n' ' ')
        [ -z "$bad" ]
        check $? "$who/$form: no record file replaced${bad:+ (changed: $bad)}"
    done
    a=$(md5sum <"$results/loss2b.$form.stock/nvdata/APCFG/APRDEB/BT_Addr")
    b=$(md5sum <"$results/loss2b.$form.repl/nvdata/APCFG/APRDEB/BT_Addr")
    c=$(md5sum <"$base/nvdata/APCFG/APRDEB/BT_Addr")
    [ "$a" = "$c" ] && [ "$b" = "$c" ]
    check $? "$form: BT_Addr holds the same bytes on both sides and as before"
done

echo
echo "passed $pass, failed $fail"
[ "$fail" = 0 ]
