#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# run_agent.sh - differential checks for the NVRAM binder pair:
# bin/nvram_agent_binder and lib/libnvramagentclient.so.
#
# Both stock blobs are loaded and executed on this host under run32:
#   - the stock server blob is dlopen'd (it is ET_DYN) and its NvRAMAgent
#     constructor (0x3684) and onTransact (0x2850) are called directly;
#   - the stock client library is dlopen'd and driven through its exported
#     C++ API and its BpNvRAMAgent vtable.
# The replacement server handler comes from libagent_server_repl.so (built from
# src/nvram_agent_binder/NvRAMAgent.cpp) and the replacement client from
# libnvramagentclient.so.  Every run uses the same phone-shaped sandbox tree
# and the same replacement libnvram.so.
#
# Not exercised (host has no binder driver and no servicemanager): the real
# /dev/binder ioctl transport, ServiceManager::addService/getService,
# linkToDeath notification, and the server's thread pool are not exercised.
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

server_run() { # <side> <mode> <tree> <log> <out>
    local side=$1 mode=$2 tree=$3 log=$4 outf=$5
    rm -rf "$tree"
    "$here/setup_scenario.sh" "$tree" >/dev/null
    : > "$tree/dev/binder"
    rm -f "$log"
    NVRAM_ROOT="$tree" NVRAM_LOG="$log" timeout 60 \
        "$run32" -E "LD_PRELOAD=$out/build/libsandbox.so" \
        -E "MTKOSS_SYSROOT=$MTKOSS_SYSROOT" \
        -E "LD_LIBRARY_PATH=$out/build:/system/lib:/system/vendor/lib" \
        "$out/build/t_agent_server" "$side" \
        "$out/build/libagent_server_repl.so" "$mode" >"$outf" 2>&1
    echo $? >"$outf.status"
}

client_run() { # <side> <mode> <tag> <tree> <log> <out>
    local side=$1 mode=$2 tag=$3 tree=$4 log=$5 outf=$6
    rm -rf "$tree"
    "$here/setup_scenario.sh" "$tree" >/dev/null
    : > "$tree/dev/binder"
    rm -f "$log"
    NVRAM_ROOT="$tree" NVRAM_LOG="$log" timeout 60 \
        "$run32" -E "LD_PRELOAD=$out/build/libsandbox.so" \
        -E "MTKOSS_SYSROOT=$MTKOSS_SYSROOT" \
        -E "LD_LIBRARY_PATH=$out/build:/system/lib:/system/vendor/lib" \
        "$out/build/t_agent_client" "$side" \
        "$out/build/libnvramagentclient.so" "$mode" >"$outf" 2>&1
    echo $? >"$outf.status"
}

snap() { # <tree> <out>
    ( cd "$1" && find . \( -type f -o -type l \) -print | LC_ALL=C sort \
        | while read -r f; do
              if [ -L "$f" ]; then echo "link $f -> $(readlink "$f")"
              else printf 'file %s %s %s %s\n' "$f" "$(stat -c %s "$f")" \
                       "$(stat -c %a "$f")" "$(md5sum <"$f" | cut -d' ' -f1)"
              fi
          done ) >"$2"
}

# Normalise only the stock blob's dlopen loader lines and its printed base.
norm_server() { # <in> <out>
    grep -v -E '^(linker: |stock base=)' "$1" >"$2"
}

# ------------------------------------------------------------ server diff
echo "== nvram_agent_binder: transaction handler, stock against replacement"
server_run stock diff "$results/agent_sd_stock" \
    "$results/agent_sd_stock.log" "$results/agent_sd_stock.out"
server_run repl diff "$results/agent_sd_repl" \
    "$results/agent_sd_repl.log" "$results/agent_sd_repl.out"
check "$([ "$(cat "$results/agent_sd_stock.out.status")" = 0 ] && echo 0 || echo 1)" \
      "stock server handler ran"
check "$([ "$(cat "$results/agent_sd_repl.out.status")" = 0 ] && echo 0 || echo 1)" \
      "replacement server handler ran"
norm_server "$results/agent_sd_stock.out" "$results/agent_sd_stock.norm"
norm_server "$results/agent_sd_repl.out" "$results/agent_sd_repl.norm"
diff -u "$results/agent_sd_stock.norm" "$results/agent_sd_repl.norm" \
    >"$results/agent_sd.out.diff"
check $? "server: identical replies, return values and buffer hashes ($(grep -c . "$results/agent_sd_stock.norm") transactions)"
snap "$results/agent_sd_stock" "$results/agent_sd_stock.files"
snap "$results/agent_sd_repl" "$results/agent_sd_repl.files"
diff -u "$results/agent_sd_stock.files" "$results/agent_sd_repl.files" \
    >"$results/agent_sd.files.diff"
check $? "server: identical files left behind ($(grep -c . "$results/agent_sd_stock.files") entries)"

# ------------------------------------------------------- identity safety
echo "== identity write refusal (deliberate departure)"
server_run repl reads "$results/agent_sr_repl" \
    "$results/agent_sr_repl.log" "$results/agent_sr_repl.out"
server_run stock identity "$results/agent_si_stock" \
    "$results/agent_si_stock.log" "$results/agent_si_stock.out"
server_run repl identity "$results/agent_si_repl" \
    "$results/agent_si_repl.log" "$results/agent_si_repl.out"
check "$([ "$(cat "$results/agent_sr_repl.out.status")" = 0 ] && echo 0 || echo 1)" \
      "reads-only baseline ran"
check "$([ "$(cat "$results/agent_si_stock.out.status")" = 0 ] && echo 0 || echo 1)" \
      "stock identity run ran"
check "$([ "$(cat "$results/agent_si_repl.out.status")" = 0 ] && echo 0 || echo 1)" \
      "replacement identity run ran"

# Stock writes the identity records (this is the behaviour being replaced).
grep -q 'writeFile lid=1 size=64 .* status=0 ret=64' \
    "$results/agent_si_stock.out" &&
grep -q 'writeFile lid=53 size=512 .* status=0 ret=512' \
    "$results/agent_si_stock.out" &&
grep -q 'writeFileEx lid=1 rec=0 size=64 .* status=0 ret=64' \
    "$results/agent_si_stock.out" &&
grep -q 'writeFileEx lid=53 rec=0 size=512 .* status=0 ret=512' \
    "$results/agent_si_stock.out" &&
grep -q 'writeFileByName name=BT_Addr .* status=0 ret=1' \
    "$results/agent_si_stock.out"
check $? "stock server accepts identity writes (1, 53, BT_Addr)"

# Replacement refuses them and logs each refusal.
grep -q 'writeFile lid=1 size=64 .* status=-1' \
    "$results/agent_si_repl.out" &&
grep -q 'writeFile lid=53 size=512 .* status=-1' \
    "$results/agent_si_repl.out" &&
grep -q 'writeFileEx lid=1 rec=0 size=64 .* status=-1' \
    "$results/agent_si_repl.out" &&
grep -q 'writeFileEx lid=53 rec=0 size=512 .* status=-1' \
    "$results/agent_si_repl.out" &&
grep -q 'writeFileByName name=BT_Addr .* status=-1' \
    "$results/agent_si_repl.out" &&
grep -q 'writeFileByName name=PRODUCT_INFO .* status=-1' \
    "$results/agent_si_repl.out" &&
grep -q 'writeFile raw lid=59 size=1024 .* status=-1' \
    "$results/agent_si_repl.out"
check $? "replacement server refuses identity writes with status -1"

[ "$(grep -c 'refusing write to identity record' "$results/agent_si_repl.log")" = 7 ]
check $? "replacement logs 7 identity refusals (LID 1, 53, 59 and names)"
[ "$(grep -c 'refusing write to identity record' "$results/agent_si_stock.log")" = 0 ]
check $? "stock server logs no identity refusal"

# The non-identity control write works on both.
grep -q 'writeFileByName name=APRDCL/AUXADC .* status=0 ret=1' \
    "$results/agent_si_repl.out" &&
grep -q 'writeFileByName name=APRDCL/AUXADC .* status=0 ret=1' \
    "$results/agent_si_stock.out"
check $? "non-identity control write still succeeds on both"

# File changes: the replacement leaves BT_Addr and WIFI untouched; stock
# changes both; the control write is the only change in the replacement tree.
snap "$results/agent_sr_repl" "$results/agent_sr_repl.files"
snap "$results/agent_si_repl" "$results/agent_si_repl.files"
snap "$results/agent_si_stock" "$results/agent_si_stock.files"
cmp -s "$results/agent_sr_repl/nvdata/APCFG/APRDEB/BT_Addr" \
       "$results/agent_si_repl/nvdata/APCFG/APRDEB/BT_Addr" &&
cmp -s "$results/agent_sr_repl/nvdata/APCFG/APRDEB/WIFI" \
       "$results/agent_si_repl/nvdata/APCFG/APRDEB/WIFI"
check $? "replacement left BT_Addr and WIFI byte-identical"
! cmp -s "$results/agent_sr_repl/nvdata/APCFG/APRDEB/BT_Addr" \
       "$results/agent_si_stock/nvdata/APCFG/APRDEB/BT_Addr" &&
! cmp -s "$results/agent_sr_repl/nvdata/APCFG/APRDEB/WIFI" \
       "$results/agent_si_stock/nvdata/APCFG/APRDEB/WIFI"
check $? "stock changed BT_Addr and WIFI (the departure is real)"
changed=$(diff -u "$results/agent_sr_repl.files" "$results/agent_si_repl.files" \
          | grep -E '^[-+]file ' | sed 's/^[-+]//' | awk '{print $2}' \
          | sort -u | tr '\n' ' ')
[ "$changed" = "./nvdata/APCFG/APRDCL/AUXADC " ]
check $? "replacement identity tree differs only in the AUXADC control record ($changed)"

# ------------------------------------------------------- client Bp proxy
echo "== libnvramagentclient: C++ API and BpNvRAMAgent parcel layout"
client_run stock proxy "proxy" "$results/agent_cp_stock" \
    "$results/agent_cp_stock.log" "$results/agent_cp_stock.out"
client_run repl proxy "proxy" "$results/agent_cp_repl" \
    "$results/agent_cp_repl.log" "$results/agent_cp_repl.out"
check "$([ "$(cat "$results/agent_cp_stock.out.status")" = 0 ] && echo 0 || echo 1)" \
      "stock client library ran"
check "$([ "$(cat "$results/agent_cp_repl.out.status")" = 0 ] && echo 0 || echo 1)" \
      "replacement client library ran"
diff -u "$results/agent_cp_stock.out" "$results/agent_cp_repl.out" \
    >"$results/agent_cp.out.diff"
check $? "client Bp: identical transaction codes, parcel bytes and replies"

# ------------------------------------------------------- client wrappers
echo "== libnvramagentclient: NvRAMAgentClient exported methods"
client_run stock wrappers "wrappers" "$results/agent_cw_stock" \
    "$results/agent_cw_stock.log" "$results/agent_cw_stock.out"
client_run repl wrappers "wrappers" "$results/agent_cw_repl" \
    "$results/agent_cw_repl.log" "$results/agent_cw_repl.out"
check "$([ "$(cat "$results/agent_cw_stock.out.status")" = 0 ] && echo 0 || echo 1)" \
      "stock client wrappers ran"
check "$([ "$(cat "$results/agent_cw_repl.out.status")" = 0 ] && echo 0 || echo 1)" \
      "replacement client wrappers ran"
diff -u "$results/agent_cw_stock.out" "$results/agent_cw_repl.out" \
    >"$results/agent_cw.out.diff"
check $? "client wrappers: identical answers, including direct boot-mode-1 readFile"
snap "$results/agent_cw_stock" "$results/agent_cw_stock.files"
snap "$results/agent_cw_repl" "$results/agent_cw_repl.files"
diff -u "$results/agent_cw_stock.files" "$results/agent_cw_repl.files" \
    >"$results/agent_cw.files.diff"
check $? "client wrappers: identical files left behind"

# ------------------------------------------------- client identity refusal
echo "== libnvramagentclient: identity writes refused"
client_run stock identity "identity" "$results/agent_ci_stock" \
    "$results/agent_ci_stock.log" "$results/agent_ci_stock.out"
client_run repl identity "identity" "$results/agent_ci_repl" \
    "$results/agent_ci_repl.log" "$results/agent_ci_repl.out"
check "$([ "$(cat "$results/agent_ci_stock.out.status")" = 0 ] && echo 0 || echo 1)" \
      "stock client identity run ran"
check "$([ "$(cat "$results/agent_ci_repl.out.status")" = 0 ] && echo 0 || echo 1)" \
      "replacement client identity run ran"
grep -q 'wrapper writeFile identity lid=1 ret=16' \
    "$results/agent_ci_stock.out" &&
grep -q 'wrapper writeFileEx identity lid=53 ret=16' \
    "$results/agent_ci_stock.out" &&
grep -q 'wrapper writeFileByName identity ret=1' \
    "$results/agent_ci_stock.out"
check $? "stock client sends identity writes to the service"
grep -q 'wrapper writeFile identity lid=1 ret=0' \
    "$results/agent_ci_repl.out" &&
grep -q 'wrapper writeFileEx identity lid=53 ret=0' \
    "$results/agent_ci_repl.out" &&
grep -q 'wrapper writeFileByName identity ret=0' \
    "$results/agent_ci_repl.out" &&
! grep -q '^fake code=' "$results/agent_ci_repl.out"
check $? "replacement client refuses them locally (no transact sent)"
[ "$(grep -c 'refusing write to identity record' "$results/agent_ci_repl.log")" = 3 ]
check $? "replacement client logs 3 identity refusals"
[ "$(grep -c 'refusing write to identity record' "$results/agent_ci_stock.log")" = 0 ]
check $? "stock client logs no identity refusal"

echo
echo "passed $pass, failed $fail"
[ "$fail" = 0 ]
