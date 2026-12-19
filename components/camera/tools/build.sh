#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Build the phone-side tools of the camera component.
#
#   tools/build.sh <outdir> <platform-dir>
#
# Two files come out:
#
#   isp-dump        the phone artifact: a static 32-bit ARM executable with no libc and no dynamic
#                   linker, so it runs on a phone whose /system this project is in the middle of
#                   replacing. Built with the tree's prebuilt clang, -static -nostdlib, its own
#                   entry point and svc for the five kernel calls it makes.
#   isp-dump-test   the same source built with -DMTKOSS_TEST_EMU through tools/emu/armcc, i.e.
#                   dynamically linked against the phone's libc, which is what the emulated kernel
#                   in tests/emu.c can interpose. This is the binary the differential tests run.
#
# The equivalent of the first one in an Android 11 tree is components/camera/Android.mk.
set -e
: "${MTKOSS_TREE:?source tools/emu/env.sh first}"
: "${ARMCC:?source tools/emu/env.sh first}"
OUT=${1:?usage: build.sh <outdir> <platform-dir>}
PLAT=${2:?usage: build.sh <outdir> <platform-dir>}
HERE=$(cd "$(dirname "$0")" && pwd)
T=$MTKOSS_TREE
C=$(ls -d "$T"/prebuilts/clang/host/linux-x86/clang-r383902b 2>/dev/null ||
    ls -d "$T"/prebuilts/clang/host/linux-x86/clang-r* | sort | tail -1)

mkdir -p "$OUT"

"$C/bin/clang" \
    --target=armv7a-linux-androideabi28 -march=armv7-a -mfloat-abi=softfp -mfpu=neon -mthumb \
    -static -nostdlib -ffreestanding -fno-builtin -fno-stack-protector \
    -fno-asynchronous-unwind-tables -fuse-ld=lld -Wl,-e,_start -Wl,--build-id=none \
    -isystem "$T/bionic/libc/include" \
    -isystem "$T/bionic/libc/kernel/uapi/asm-arm" \
    -isystem "$T/bionic/libc/kernel/uapi" \
    -isystem "$T/bionic/libc/kernel/android/uapi" \
    -I"$PLAT" -O2 -Wall -Wextra -Werror -Wno-unused-parameter \
    "$HERE/isp-dump.c" -o "$OUT/isp-dump"

"$ARMCC" -DMTKOSS_TEST_EMU -I"$PLAT" -O2 -std=c11 -Wall -Wextra -Werror \
    -Wno-unused-parameter "$HERE/isp-dump.c" -o "$OUT/isp-dump-test"
