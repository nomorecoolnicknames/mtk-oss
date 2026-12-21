#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# run_daemon.sh - nvram_daemon, the stock binary against the replacement.
#
# Both sides execute real daemon code against the same phone-shaped tree: the
# stock binary runs with the sandbox shim preloaded and the replacement links
# the same shim and loads our libraries (src/nvram_daemon/nvram_daemon.c).
# The partition numbers and node names come from the device's
# fixtures/testworld.env (devices/<vendor>-<device>/nvram/), so the same
# script serves every phone; the CT07 layout is /nvdata mmcblk0p18,
# /nvram mmcblk0p2, /misc mmcblk0p6, /proinfo mmcblk0p1.
#
#   /nvdata          the ext4 partition the records live on
#   /data/nvram      a symlink to /nvdata          (init.<hardware>.rc)
#   /nvram           the raw partition             (fstab.<hardware>)
#   /misc /proinfo   the misc and proinfo partitions
#
# Scenarios:
#   fresh     /nvdata empty: a first boot after the nvdata partition was wiped
#   populated /nvdata holding calibration data from an older image
#   nofstab   no /data/nvram/fstab.<ro.hardware>, the state a boot is in before
#             the daemon's own "cp fstab*" has run: NVM_Init must fail the same
#             way
#
# Compared: the log lines that state an outcome, the paths under the sandbox
# that were opened, and every file the run left behind.  Exits non-zero on any
# difference.
#
# Two things are normalised away on purpose, and only these:
#   - the record writes: this tree writes a temporary file and renames it over
#     the record, the blob opens the record with O_TRUNC.  That is the
#     deliberate crash-safety departure (SPEC.md); the file
#     comparison is what says the bytes are the same.
#   - the tracing each implementation prints on the way to an outcome; it is
#     kept in *.lines.all for reading.
#
# Run:  bash tests/run_daemon.sh          (~1 minute: six ten-second daemons)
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

# One scenario: build the tree, run one side, keep the three views.
run_one() { # <scenario> <side>
    local scen=$1 who=$2
    local tree=$results/dtree.$scen.$who
    local log=$results/daemon.$scen.$who.log

    rm -rf "$tree"
    "$here/setup_scenario.sh" "$tree" >/dev/null
    case $scen in
    fresh)      : ;;                    # nothing else: an empty nvdata
    populated)  # every record present, non-default bytes, valid trailer, and a
                # FILE_VER in the shape the stock library writes on an update
                NVRAM_ROOT="$tree" "$run32" "$out/build/t_populate" \
                    /system/lib/libcustom_nvram.so update >/dev/null 2>&1 ;;
    nofstab)    rm -f "$tree/nvdata/fstab.$(nvram_ro_hardware)" ;;
    esac

    rm -f "$log"
    if [ "$who" = stock ]; then
        # The blob, with the shim preloaded: same tree, same shim, real blob.
        NVRAM_ROOT="$tree" NVRAM_LOG="$log" timeout 120 \
            "$run32" -E "LD_PRELOAD=$out/build/libsandbox.so" \
            -E "LD_LIBRARY_PATH=/system/lib" \
            "$MTKOSS_SYSROOT/system/bin/nvram_daemon" \
            >"$results/daemon.$scen.$who.out" 2>&1
    else
        # Our daemon, our libraries; libfile_op stays the blob, libhwm is the
        # open replacement (run_hwm.sh proves it equivalent to the blob).
        NVRAM_ROOT="$tree" NVRAM_LOG="$log" timeout 120 \
            "$run32" -E "LD_LIBRARY_PATH=$out/build:/system/lib" \
            "$out/build/nvram_daemon" \
            >"$results/daemon.$scen.$who.out" 2>&1
    fi
    echo $? >"$results/daemon.$scen.$who.status"

    # 1. the log lines that state what the daemon decided or did, order-free:
    #    seven threads log at once, so only the set of lines is stable, and the
    #    file-id number and pointers differ per run.  The pattern is a fixed,
    #    documented list of outcomes; the tracing each implementation prints on
    #    the way there is read in the .lines.all file and not asserted on.
    tr -d '\r' <"$log" | grep '^log NVRAM' \
        | sed -e 's/ FD [0-9][0-9]*/ FD N/' -e 's/0x[0-9a-f][0-9a-f]*/ADDR/g' \
              -e 's/:\.tmp[0-9]*//' \
        | sort -u >"$results/daemon.$scen.$who.lines.all"
    grep -E 'Total nvram Lid number is|NVM_Init Max Lid|Check if upgrade status|No data/nvram folder|Upgrade status|Fail to change|Check FILE_VER in first boot|No RestoreFlag|FILE_VER is invalid|enter clean boot|Leave clean boot|Bin Region Restore|Callback return|Set .*property|init all threads fail|init Productinfo thread fail|NVRAM daemon|wifi lid|wifi custom|Combo chip id|Read NVRAM: \[BDAddr|write calibration done|read nvram fail|set calibration fail|null .* file handle pointer|cmd:.*child process end status|Create/Open the file of|ResetFileToDefault Success|successfully restore|File is not exist, try to restore' \
        "$results/daemon.$scen.$who.lines.all" \
        >"$results/daemon.$scen.$who.lines"
    # 2. every path under the sandbox the run touched, as operation + path.
    #    /dev/kmsg is excluded: the stock side links libfs_mgr.so, which calls
    #    klog_write (libcutils) and so opens /dev/kmsg through klog_init; the
    #    replacement links no libfs_mgr.  It is a property of the stock
    #    support stack, not of the daemon logic (run_diff.sh documents the
    #    same filter).
    tr -d '\r' <"$log" \
        | grep -E '^(open|openat|opendir|stat|access|mkdir|unlink|rename) /(nv|data|misc|proinfo|dev)' \
        | sed -e 's/ -> .*//' -e 's/ flags=[^ ]*//' -e 's/ [0-7][0-7]*$//' \
        | grep -v ' /dev/kmsg$' \
        | grep -v '\.tmp' \
        | grep -v '^rename ' \
        | grep -v '^opendir ' \
        | sort -u >"$results/daemon.$scen.$who.paths"
    # 3. every file the run left behind, with its size and contents.  The
    #    version file is compared separately, as the mapping it records: this
    #    tree always writes the "new" shape (one header record plus one per
    #    LID) while the blob keeps whatever shape it found, and the shape is
    #    not what a caller sees.
    ( cd "$tree" && find . \( -type f -o -type l \) -print | LC_ALL=C sort \
        | grep -v 'APRDCL/FILE_VER$' \
        | while read -r f; do
              if [ -L "$f" ]; then echo "link  $(readlink "$f")  $f"
              else printf 'file  %8d  %s  %s\n' "$(wc -c <"$f")" \
                       "$(md5sum <"$f" | cut -d' ' -f1)" "$f"; fi
          done ) >"$results/daemon.$scen.$who.files"
    # 4. the version each record is recorded with, name and four bytes, one
    #    line each, whatever shape the file is in.
    python3 "$here/filever_dump.py" "$tree/nvdata/APCFG/APRDCL/FILE_VER" \
        >"$results/daemon.$scen.$who.filever" 2>&1
}

for scen in fresh populated nofstab; do
    echo "== $scen"
    run_one "$scen" stock
    run_one "$scen" repl
    # A scenario in which neither side ran the daemon proves nothing.
    check "$([ "$(cat "$results/daemon.$scen.stock.status")" = 0 ] && echo 0 || echo 1)" \
          "$scen: the stock daemon ran"
    diff -u "$results/daemon.$scen.stock.lines" "$results/daemon.$scen.repl.lines" \
        >"$results/daemon.$scen.lines.diff"
    check $? "$scen: same NVRAM log lines ($(wc -l <"$results/daemon.$scen.stock.lines") of them)"
    diff -u "$results/daemon.$scen.stock.paths" "$results/daemon.$scen.repl.paths" \
        >"$results/daemon.$scen.paths.diff"
    check $? "$scen: same paths under the sandbox ($(wc -l <"$results/daemon.$scen.stock.paths") of them)"
    diff -u "$results/daemon.$scen.stock.files" "$results/daemon.$scen.repl.files" \
        >"$results/daemon.$scen.files.diff"
    check $? "$scen: same files left behind ($(wc -l <"$results/daemon.$scen.stock.files") of them)"
    diff -u "$results/daemon.$scen.stock.filever" "$results/daemon.$scen.repl.filever" \
        >"$results/daemon.$scen.filever.diff"
    check $? "$scen: the same version recorded for every record"
done

echo
echo "passed $pass, failed $fail"
[ "$fail" = 0 ] || exit 1
