#!/bin/bash
# Build the AArch64 bionic crt objects from the tree's own bionic sources:
# crtbegin_so.o, crtend_so.o, crtbegin_dynamic.o, crtend_android.o.
#   crt64.sh <outdir>
# Use when the tree's out/ has no android_arm64 crt objects (a stock dump's
# tree, or a tree only ever built for a 32-bit target): point MTKOSS_CRT_DIR64
# at <outdir> and armcc64 links against these. The objects are toolchain crt,
# not libc code; they are compiled from bionic/libc/arch-common/bionic/ exactly
# as bionic's Android.bp does (crtbegin_so = crtbegin_so.c + crtbrand.S,
# crtbegin_dynamic = crtbegin.c + crtbrand.S).
set -e
T=${MTKOSS_TREE:?source tools/emu/env.sh first}
OUT=${1:?usage: crt64.sh <outdir>}
C=$(ls -d "$T"/prebuilts/clang/host/linux-x86/clang-r383902b 2>/dev/null || ls -d "$T"/prebuilts/clang/host/linux-x86/clang-r* | sort | tail -1)
B=$T/bionic/libc
SDK=$(sed -n 's/^[ \t]*PLATFORM_SDK_VERSION := \([0-9]*\).*/\1/p' \
    "$T/build/make/core/version_defaults.mk" | head -1)
SDK=${SDK:-30}
mkdir -p "$OUT"
cd "$OUT"
ff=(--target=aarch64-linux-android28 -D__ANDROID__ -DANDROID -DPLATFORM_SDK_VERSION=$SDK)
"$C/bin/clang" "${ff[@]}" -fPIC -c "$B/arch-common/bionic/crtbegin_so.c" \
    -I"$B/include" -I"$B/bionic" -o crtbegin_so1.o
"$C/bin/clang" "${ff[@]}" -c "$B/arch-common/bionic/crtbrand.S" -o crtbrand.o
"$C/bin/clang" "${ff[@]}" -c "$B/arch-common/bionic/crtend_so.S" -o crtend_so.o
"$C/bin/clang" "${ff[@]}" -fPIC -c "$B/arch-common/bionic/crtbegin.c" \
    -I"$B/include" -I"$B/bionic" -o crtbegin_dynamic1.o
"$C/bin/clang" "${ff[@]}" -c "$B/arch-common/bionic/crtend.S" -o crtend_android.o
"$C/bin/ld.lld" -r crtbegin_so1.o crtbrand.o -o crtbegin_so.o
"$C/bin/ld.lld" -r crtbegin_dynamic1.o crtbrand.o -o crtbegin_dynamic.o
rm -f crtbegin_so1.o crtbegin_dynamic1.o crtbrand.o
echo "crt64: AArch64 crt objects in $OUT (PLATFORM_SDK_VERSION=$SDK)"
