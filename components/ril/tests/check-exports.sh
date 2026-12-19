#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Check the symbol contract the rest of the tree expects from mtk-ril.so:
#   RIL_InitSocket is exported (rild dlsyms it),
#   RIL_SAP_Init is not exported (SAP stays off),
#   getIaCache is exported (libril imports it),
#   onSmsReady and bootupGetIccid are exported (librilmtk dlsyms them during
#   start-up; the stock library keeps its SMS and card commands there).
#   tests/check-exports.sh <lib> <workdir>
set -e
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
LIB=${1:?usage: check-exports.sh <lib> <workdir>}
OUT=${2:?usage: check-exports.sh <lib> <workdir>}
RIL=$MTKOSS_SYSROOT/system/vendor/lib/libril.so
[ -f "$RIL" ] || RIL=$MTKOSS_SYSROOT/system/lib/libril.so

sym() { readelf -sW --dyn-syms "$1" | awk -v s="$2" '$8==s && $4=="FUNC"{print $7}' ; }

fail=0
if [ -n "$(sym "$LIB" RIL_InitSocket)" ]; then
    echo "ok    RIL_InitSocket exported"
else
    echo "FAIL  RIL_InitSocket missing"; fail=1
fi
if [ -z "$(sym "$LIB" RIL_SAP_Init)" ]; then
    echo "ok    RIL_SAP_Init not exported (SAP off)"
else
    echo "FAIL  RIL_SAP_Init exported: rild would call RIL_register_socket"; fail=1
fi
readelf -sW --dyn-syms "$LIB" | awk '$7!="UND"{print $8}' | sort -u > "$OUT/exp.txt"
readelf -sW --dyn-syms "$RIL" | awk '$7=="UND"{print $8}' | sort -u > "$OUT/und.txt"
for s in $(comm -12 "$OUT/exp.txt" "$OUT/und.txt"); do
    echo "ok    $s exported and imported by libril"
done
for s in getIaCache onSmsReady bootupGetIccid; do
    if [ -z "$(sym "$LIB" "$s")" ]; then
        echo "FAIL  $s missing: the daemon side looks it up and calls it"; fail=1
    fi
done
echo
echo "exports of $LIB:"
readelf -sW --dyn-syms "$LIB" | awk '$7!="UND" && $4=="FUNC"{print "  " $8}' | sort
exit $fail
