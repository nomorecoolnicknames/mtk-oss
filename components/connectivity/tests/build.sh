#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build the connectivity replacement, the emulation shim and the test drivers.
#   tests/build.sh <outdir>
set -e
: "${ARMCC:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
OUT=${1:?usage: build.sh <outdir>}
CONF_DIR="$OUT/config"
mkdir -p "$OUT/gen" "$CONF_DIR"
cp "$REPO/devices/${MTKOSS_DEVICE:-ctyon-ct07}/connectivity/"*.conf "$CONF_DIR"/ 2>/dev/null || true
python3 "$REPO/tools/connectivity-extract.py" \
    --loader "${MTKOSS_connectivity_WMT_LOADER:-$MTKOSS_SYSROOT/system/bin/wmt_loader}" \
    --loader-table-offset "${MTKOSS_connectivity_WMT_LOADER_TABLE_OFFSET:-0x3600}" \
    --bt-lib "${MTKOSS_connectivity_BT_LIB:-$MTKOSS_SYSROOT/system/lib/libbluetooth_mtk.so}" \
    ${MTKOSS_connectivity_BT_RECORD_OFFSETS:+--bt-record-offsets "$MTKOSS_connectivity_BT_RECORD_OFFSETS"} \
    --out-dir "$OUT/gen"
INC=(-I"$OUT/gen" -I"${MTKOSS_PLATFORM_DIR:-$REPO/platform/mt6735-k3.18}" -I"$REPO/common/config")
"$ARMCC" --so "$HERE/fakewcn.c" "${INC[@]}" -o "$OUT/fakewcn.so"
"$ARMCC" "$HERE/../src/wmt_loader.c" "${INC[@]}" -o "$OUT/wmt_loader" -lcutils -llog
"$ARMCC" "$HERE/../src/launcher.c" "$REPO/common/config/mtkoss_config.c" "${INC[@]}" \
    -DMTKOSS_CONFIG_DIR="\"$CONF_DIR\"" -o "$OUT/launcher" -lcutils -llog
"$ARMCC" "$HERE/../bt/tests/hci_diff.cc" "$HERE/../bt/bt_radio.cc" \
    "$HERE/../bt/bt_session.cc" "${INC[@]}" -o "$OUT/hci_diff" -lcutils -llog -ldl -lnvram
"$ARMCC" --so "$HERE/../bt/bt_vendor_lib.cc" "$HERE/../bt/bt_radio.cc" "${INC[@]}" \
    -o "$OUT/libbt-vendor.so" -lcutils -llog -lnvram -Wl,-soname,libbt-vendor.so \
    -Wall -Wno-unused-parameter
"$ARMCC" "$HERE/../bt/tests/vendor_diff.cc" -o "$OUT/vendor_diff" -lcutils -llog -ldl \
    -Wall -Wno-unused-parameter
"$ARMCC" "$HERE/../bt/tests/builders_test.cc" "$HERE/../bt/bt_radio.cc" "${INC[@]}" \
    -o "$OUT/bt_builders" -lcutils -llog -lnvram
