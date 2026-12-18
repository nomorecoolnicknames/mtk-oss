#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# run_defaults.sh - run the differential test with no nvram.conf at all.
#
# Every key must then come from the platform defaults in
# platform/mt6735-k3.18/nvram_platform.h.  The stock library and the
# replacement must still agree on start-up state, handles and the records they
# create.  The one place the default world differs from the reference phone is
# the sensor node list, documented in components/nvram/CONFIG.md and set in
# devices/ctyon-ct07/nvram/nvram.conf.
set -u
here=$(cd "$(dirname "$0")" && pwd)
comp=$(dirname "$here")
repo=$(cd "$comp/../.." && pwd)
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

# The reference phone's nvram.conf overrides one key; keep it aside while the
# component runs with no configuration file.
saved=$results/config.saved
rm -rf "$saved"
[ -d "$out/config" ] && mv "$out/config" "$saved"
mkdir -p "$out/config"
restore_config() {
    rm -rf "$out/config"
    [ -d "$saved" ] && mv "$saved" "$out/config"
}
trap restore_config EXIT

[ ! -e "$out/config/nvram.conf" ]
check $? "no nvram.conf is installed for this run"

grep -q '^[[:space:]]*sensor_nodes[[:space:]]*=[[:space:]]*/dev/gsensor[[:space:]]*$' \
    "$saved/nvram.conf" 2>/dev/null
check $? "the reference phone overrides sensor_nodes in nvram.conf"

for who in stock repl; do
    tree=$results/default.tree.$who
    "$here/setup_scenario.sh" "$tree" >/dev/null
    [ -e "$tree/dev/gsensor" ] && [ -e "$tree/dev/gyroscope" ] &&
        [ -e "$tree/dev/als_ps" ]
    check $? "$who: platform default sensor_nodes creates all three nodes"
    [ "$(cat "$tree/sys/class/BOOT/BOOT/boot/boot_mode")" = 0 ]
    check $? "$who: platform default boot_mode is normal boot (0)"

    lib=/system/lib/libnvram.so
    [ "$who" = repl ] && lib="$out/build/libnvram.so"
    NVRAM_ROOT="$tree" NVRAM_LOG=/dev/null \
        "$run32" -E "LD_LIBRARY_PATH=$out/build:/system/lib:/system/vendor/lib" \
        "$out/build/t_nvram" "$lib" >"$results/default.$who.txt" 2>/dev/null
    sed -e 's#^\(file /nvdata/APCFG/APRDCL/FILE_VER\).*#\1 <version file>#' \
        -e 's#^get(lid=-1,.*#get(lid=-1) <out of range>#' \
        "$results/default.$who.txt" >"$results/default.$who.norm"
    ( cd "$tree" && find . -type f | sort | while read -r f; do
        case "$f" in */FILE_VER) continue ;; esac
        printf '%s %s %s\n' "$f" "$(stat -c %s "$f")" "$(md5sum <"$f" | cut -d' ' -f1)"
      done ) >"$results/default.files.$who.txt"
done

diff -u "$results/default.stock.norm" "$results/default.repl.norm" \
    >"$results/default.diff"
check $? "no nvram.conf: start-up state and handles match the stock library"
diff -u "$results/default.files.stock.txt" "$results/default.files.repl.txt" \
    >"$results/default.files.diff"
check $? "no nvram.conf: created records match the stock library"

# The difference from the reference phone is documented.
grep -q 'sensor_nodes' "$comp/CONFIG.md" &&
    grep -q '/dev/gsensor' "$comp/CONFIG.md"
check $? "the sensor_nodes default difference is documented in CONFIG.md"

echo
echo "passed $pass, failed $fail"
[ "$fail" = 0 ]
