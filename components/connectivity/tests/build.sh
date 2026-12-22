#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build the connectivity replacement, the emulation shim and the test drivers.
#   tests/build.sh <outdir>
#
# Each replacement is built with the same bitness as the stock file it
# replaces: the reference phone ships ELF32 daemons, the Meizu M5c ELF64
# wmt_loader/6620_launcher, and the binary that ships on a phone must match
# its userspace. The shim is built for every bitness a stock daemon has,
# because it is preloaded into whichever process runs. The Bluetooth side
# (harnesses and libbt-vendor.so) stays 32-bit: the stock libbluetooth_mtk.so
# and libbt-vendor.so are ELF32 on every phone here, and the harness dlopens
# them.
set -e
: "${ARMCC:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
OUT=${1:?usage: build.sh <outdir>}
CONF_DIR="$OUT/config"
mkdir -p "$OUT/gen" "$CONF_DIR"
cp "$REPO/devices/${MTKOSS_DEVICE:-ctyon-ct07}/connectivity/"*.conf "$CONF_DIR"/ 2>/dev/null || true

LOADER=${MTKOSS_connectivity_WMT_LOADER:-$MTKOSS_SYSROOT/system/bin/wmt_loader}
LAUNCHER=${MTKOSS_connectivity_LAUNCHER:-$MTKOSS_SYSROOT/system/bin/6620_launcher}
BT_LIB=${MTKOSS_connectivity_BT_LIB:-$MTKOSS_SYSROOT/system/lib/libbluetooth_mtk.so}

# The tables are found by their content (tools/connectivity-extract.py); the
# offset variables remain only as overrides for a file where the search finds
# nothing or more than one table.
python3 "$REPO/tools/connectivity-extract.py" \
    --loader "$LOADER" \
    ${MTKOSS_connectivity_WMT_LOADER_TABLE_OFFSET:+--loader-table-offset "$MTKOSS_connectivity_WMT_LOADER_TABLE_OFFSET"} \
    --bt-lib "$BT_LIB" \
    ${MTKOSS_connectivity_BT_RECORD_OFFSETS:+--bt-record-offsets "$MTKOSS_connectivity_BT_RECORD_OFFSETS"} \
    --out-dir "$OUT/gen"

# ELF class of a stock file: byte 4 of the header, 2 = ELFCLASS64.
is64() { [ "$(head -c 5 "$1" | tail -c 1 | od -An -tu1 | tr -d ' ')" = 2 ]; }

# Compiler for one bitness; the 64-bit one needs the sysroot's lib64 and the
# AArch64 crt objects (MTKOSS_CRT_DIR64 or the tree's android_arm64 crt).
cc_for() {
    if [ "$1" = 64 ]; then
        : "${ARMCC64:?source tools/emu/env.sh first}"
        [ -e "$MTKOSS_SYSROOT/system/lib64/libc.so" ] || {
            echo "build.sh: a stock daemon is ELF64 but $MTKOSS_SYSROOT has no system/lib64" >&2
            exit 1
        }
        echo "$ARMCC64"
    else
        echo "$ARMCC"
    fi
}

INC=(-I"$OUT/gen" -I"${MTKOSS_PLATFORM_DIR:-$REPO/platform/mt6735-k3.18}" -I"$REPO/common/config")

# The shim, in every bitness a stock daemon has.
"$ARMCC" --so "$HERE/fakewcn.c" "${INC[@]}" -o "$OUT/fakewcn.so"
need64=0
for b in "$LOADER" "$LAUNCHER"; do
    if [ -f "$b" ] && is64 "$b"; then need64=1; fi
done
if [ "$need64" = 1 ]; then
    "$(cc_for 64)" --so "$HERE/fakewcn.c" "${INC[@]}" -o "$OUT/fakewcn64.so"
fi

# The replacement daemons, each in its stock file's bitness.
loader64=0
if [ -f "$LOADER" ] && is64 "$LOADER"; then loader64=1; fi
if [ "$loader64" = 1 ]; then LCC=$(cc_for 64); else LCC=$ARMCC; fi
"$LCC" "$HERE/../src/wmt_loader.c" "${INC[@]}" -o "$OUT/wmt_loader" -lcutils -llog
launcher64=0
if [ -f "$LAUNCHER" ] && is64 "$LAUNCHER"; then launcher64=1; fi
if [ "$launcher64" = 1 ]; then LCC=$(cc_for 64); else LCC=$ARMCC; fi
"$LCC" "$HERE/../src/launcher.c" "$REPO/common/config/mtkoss_config.c" "${INC[@]}" \
    -DMTKOSS_CONFIG_DIR="\"$CONF_DIR\"" -o "$OUT/launcher" -lcutils -llog

# The Bluetooth side is 32-bit only (see the header comment); say so loudly
# rather than link a harness that cannot load the stock library.
for b in "$BT_LIB" "$MTKOSS_SYSROOT/system/lib/libbt-vendor.so"; do
    if [ -f "$b" ] && is64 "$b"; then
        echo "build.sh: $b is ELF64; the Bluetooth test harness is 32-bit only" >&2
        exit 1
    fi
done
"$ARMCC" "$HERE/../bt/tests/hci_diff.cc" "$HERE/../bt/bt_radio.cc" \
    "$HERE/../bt/bt_session.cc" "${INC[@]}" -o "$OUT/hci_diff" -lcutils -llog -ldl -lnvram
"$ARMCC" --so "$HERE/../bt/bt_vendor_lib.cc" "$HERE/../bt/bt_radio.cc" "${INC[@]}" \
    -o "$OUT/libbt-vendor.so" -lcutils -llog -lnvram -Wl,-soname,libbt-vendor.so \
    -Wall -Wno-unused-parameter
"$ARMCC" "$HERE/../bt/tests/vendor_diff.cc" -o "$OUT/vendor_diff" -lcutils -llog -ldl \
    -Wall -Wno-unused-parameter
"$ARMCC" "$HERE/../bt/tests/builders_test.cc" "$HERE/../bt/bt_radio.cc" "${INC[@]}" \
    -o "$OUT/bt_builders" -lcutils -llog -lnvram
