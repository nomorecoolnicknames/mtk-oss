#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build and run all CCCI differential tests.
#   tests/run.sh <outdir>
# Exit status 0 only if every suite matches the stock binaries and every
# emulated-kernel answer check passes.
set -u
ulimit -c 0 2>/dev/null || true
export PYTHONDONTWRITEBYTECODE=1
: "${RUN32:?source tools/emu/env.sh first}"
: "${ARMCC:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
CCCI=$(cd "$HERE/.." && pwd)
REPO=$(cd "$CCCI/../.." && pwd)
OUT=${1:?usage: run.sh <outdir>}
mkdir -p "$OUT"

# The port-name table exists only in the stock binary; regenerate it from the
# phone's own files instead of committing it.
MUXREPORT=${MTKOSS_ccci_MUXREPORT:-$MTKOSS_SYSROOT/system/bin/muxreport}
python3 "$REPO/tools/ccci-port-table.py" \
    --header "$OUT/ccci_port_table_generated.h" \
    "$MUXREPORT" || exit 2

# The suites are independent; "config" runs three of them again without a configuration, in its
# own directory.  Each writes its log, and the logs are printed in order.
SUITES="muxreport md_ctrl libccci_util ccci_mdinit ccci_fsd gsm0710muxd config"
for suite in $SUITES; do
    mkdir -p "$OUT/$suite"
    ( "$HERE/$suite/run.sh" "$OUT/$suite" > "$OUT/$suite.log" 2>&1; echo $? > "$OUT/$suite.rc" ) &
done
wait
fail=0
for suite in $SUITES; do
    echo "================ $suite ================"
    cat "$OUT/$suite.log"
    if [ "$(cat "$OUT/$suite.rc")" = 0 ]; then
        echo "SUITE PASS $suite"
    else
        echo "SUITE FAIL $suite"
        fail=1
    fi
done

if [ "$fail" -eq 0 ]; then
    echo "CCCI RESULT PASS"
else
    echo "CCCI RESULT FAIL"
fi
exit "$fail"
