#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Builds the jpeg component's test artifacts into $1:
#   libmtkoss_jpeg.so  the replacement library (dlopen'd by the differential driver)
#   libjpegemu.so      the emulated /proc/mtk_jpeg (LD_PRELOAD)
#   libct07shim.so     the __pthread_gettid shim the stock Android 6 blobs need on a newer bionic
#                      (same symbol as the device tree's shims/ct07_shim.c provides)
#   japi_t             the differential scenario driver
#   sw_t               the software codec unit tests (links the replacement directly)
#   abi                the ABI constant printer
set -u
: "${ARMCC:?set ARMCC to the harness compiler}"
: "${MTKOSS_TREE:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
OUT=${1:?usage: build.sh <outdir>}
mkdir -p "$OUT"
PLAT=${MTKOSS_PLATFORM_DIR:-$REPO/platform/mt6735-k3.18}
JPEG_INC=$MTKOSS_TREE/external/libjpeg-turbo

set -e
# The replacement library. The C core and the C++ stock wrapper are compiled separately (the
# wrapper must mangle its symbols exactly like the stock C++ library) and linked together with
# the platform libjpeg for the software codec; in the ROM build Android.mk names the same
# dependency (libjpeg from the Android 11 tree).
"$ARMCC" -c "$HERE/../src/jpeg.c" -I"$HERE/../src" -I"$PLAT" -I"$JPEG_INC" -o "$OUT/jpeg.o"
"$ARMCC" -c "$HERE/../src/swcodec.c" -I"$HERE/../src" -I"$PLAT" -I"$JPEG_INC" -o "$OUT/swcodec.o"
"$ARMCC" -c "$HERE/../src/stock_api.cpp" -I"$HERE/../src" -I"$PLAT" -o "$OUT/stock_api.o"
"$ARMCC" --so "$OUT/jpeg.o" "$OUT/swcodec.o" "$OUT/stock_api.o" -ljpeg \
    -o "$OUT/libmtkoss_jpeg.so"

# The emulated kernel and the bionic shim for the stock blobs.
"$ARMCC" --so "$HERE/emu.c" -I"$PLAT" -o "$OUT/libjpegemu.so"
cat > "$OUT/shim.c" <<'EOF'
#include <pthread.h>
#include <sys/types.h>
pid_t __pthread_gettid(pthread_t t) { return pthread_gettid_np(t); }
EOF
"$ARMCC" --so "$OUT/shim.c" -o "$OUT/libct07shim.so"

# The drivers.
"$ARMCC" "$HERE/japi_t.c" -I"$HERE/../src" -I"$PLAT" -o "$OUT/japi_t"
"$ARMCC" "$HERE/sw_t.c" "$HERE/../src/jpeg.c" "$HERE/../src/swcodec.c" \
    -I"$HERE/../src" -I"$PLAT" -I"$JPEG_INC" -ljpeg -o "$OUT/sw_t"
"$ARMCC" "$HERE/abi.c" -I"$HERE/../src" -I"$PLAT" -o "$OUT/abi"
echo "build ok: $OUT"