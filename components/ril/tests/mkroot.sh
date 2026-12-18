#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build the private sysroot the harness runs against: symlinks to the phone
# system tree with the test shim and the replacement overlaid in /system/lib.
#   tests/mkroot.sh <outdir>
set -e
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:?usage: mkroot.sh <outdir>}
SRC=$MTKOSS_SYSROOT
DST=$OUT/sysroot

rm -rf "$DST"
mkdir -p "$DST/system/lib" "$DST/system/vendor" "$DST/system/bin" "$DST/system/etc"
for d in bin etc; do
    for f in "$SRC/system/$d"/*; do
        [ -e "$f" ] && ln -s "$f" "$DST/system/$d/"
    done
done
for f in "$SRC/system/vendor"/*; do
    [ -e "$f" ] && ln -s "$f" "$DST/system/vendor/"
done
for f in "$SRC/system/lib"/*; do
    [ -e "$f" ] && ln -s "$f" "$DST/system/lib/"
done
cp "$OUT/librilshim.so" "$DST/system/lib/librilshim.so"
cp "$OUT/libril_new.so" "$DST/system/lib/libril_new.so"
cp "$OUT/libril_new.noconfig.so" "$DST/system/lib/libril_new.noconfig.so"
