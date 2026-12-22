#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Platform-default test: run the config-consuming modules with an empty
# configuration directory.  The defaults must reproduce the reference phone's
# behaviour; the one documented difference (nvram_sbp_path defaults to empty,
# so no SBP record lookup is issued) is checked explicitly below.
set -u
ulimit -c 0 2>/dev/null || true
export PYTHONDONTWRITEBYTECODE=1
: "${RUN32:?source tools/emu/env.sh first}"
: "${ARMCC:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:?usage: run.sh <outdir>}
mkdir -p "$OUT"
EMPTY=$OUT/empty-config
rm -rf "$EMPTY"
mkdir -p "$EMPTY"
fail=0

SUITES="ccci_fsd ccci_mdinit gsm0710muxd"
for suite in $SUITES; do
    mkdir -p "$OUT/$suite"
    ( CCCI_CONFIG_DIR_OVERRIDE="$EMPTY" MUXD_LONG_BYTES="${MUXD_LONG_BYTES:-65536}" \
        "$HERE/../$suite/run.sh" "$OUT/$suite" > "$OUT/$suite.log" 2>&1; echo $? > "$OUT/$suite.rc" ) &
done
wait
for suite in $SUITES; do
    echo "================ no-config $suite ================"
    cat "$OUT/$suite.log"
    if [ "$(cat "$OUT/$suite.rc")" = 0 ]; then
        echo "NOCONFIG PASS $suite"
    else
        echo "NOCONFIG FAIL $suite"
        fail=1
    fi
done

echo "================ documented default differences ================"
stock_j=$OUT/ccci_mdinit/01-cold-boot.stock.journal
mine_j=$OUT/ccci_mdinit/01-cold-boot.mine.journal
if grep -q "nvram lid /data/nvram/APCFG/APRDCL/MD_SBP" "$stock_j" &&
   ! grep -q "nvram lid /data/nvram/APCFG/APRDCL/MD_SBP" "$mine_j"; then
    echo "PASS default nvram_sbp_path is empty (no SBP record lookup; documented in CONFIG.md)"
else
    echo "FAIL default nvram_sbp_path difference is not the documented one"
    fail=1
fi

if [ "$fail" -eq 0 ]; then
    echo "CCCI NOCONFIG PASS"
else
    echo "CCCI NOCONFIG FAIL"
fi
exit "$fail"
