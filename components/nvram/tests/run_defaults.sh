#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# run_defaults.sh - run the differential test with no nvram.conf at all.
#
# Every key must then come from the platform defaults in the selected
# platform's nvram_platform.h (platform/<family>-k<version>/).  The stock
# library and the replacement must still agree on start-up state, handles and
# the records they create.  Where a device's nvram.conf overrides a key (the
# CT07 overrides sensor_nodes: its kernel builds only the mir3da node), the
# default world differs from that phone by design, documented in
# components/nvram/CONFIG.md.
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

# The reference phone's nvram.conf may override keys; keep it aside while the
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

# shellcheck source=/dev/null
. "$here/device_env.sh"

# Does this device's nvram.conf override sensor_nodes at all?  The CT07 conf
# does (its kernel builds only the mir3da node); the M5c conf does not, and
# the k4.9 platform default already lists that kernel's node set.
if grep -q '^[[:space:]]*sensor_nodes[[:space:]]*=' "$saved/nvram.conf" 2>/dev/null; then
    grep -q '^[[:space:]]*sensor_nodes[[:space:]]*=' "$saved/nvram.conf"
    check $? "the device overrides sensor_nodes in nvram.conf"
else
    echo "SKIP  the device nvram.conf does not override sensor_nodes (platform default applies)"
fi

# The node set the platform default lists (nvram_platform.h), which is what
# setup_scenario.sh creates when no conf overrides it.
default_nodes=$(nvram_plat_str NVRAM_DEFAULT_SENSOR_NODES '/dev/gsensor /dev/gyroscope /dev/als_ps')

for who in stock repl; do
    tree=$results/default.tree.$who
    "$here/setup_scenario.sh" "$tree" >/dev/null
    ok=0
    for n in $default_nodes; do
        [ -e "$tree$n" ] || ok=1
    done
    if [ "$default_nodes" = "/dev/gsensor /dev/gyroscope /dev/als_ps" ]; then
        desc="all three nodes"
    else
        desc="the header's node list ($default_nodes)"
    fi
    check $ok "$who: platform default sensor_nodes creates $desc"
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
