# SPDX-License-Identifier: Apache-2.0
# Source this before running component tests:
#   MTKOSS_TREE     an Android 11 source tree (LineageOS 18.1 works) with bionic's crt objects
#                   built once: m crtbegin_so crtend_so crtbegin_dynamic crtend_android
#   MTKOSS_SYSROOT  a copy of your phone's root, at least system/ (stock blobs live here)
#   MTKOSS_PLATFORM the platform name your blobs use, e.g. mt6737t
#   MTKOSS_OUT      optional: the tree's out/ directory if it is not $MTKOSS_TREE/out
#   MTKOSS_DEVICE   optional: directory under devices/ with your phone's values (default ctyon-ct07)
#   MTKOSS_CRT_DIR  optional: directory with prebuilt bionic crt objects (crtbegin_so.o etc.)
#                   when the tree's own out/ has none (see tools/emu/armcc)
#   MTKOSS_KERNEL_SRC the phone's kernel tree; the audio, fm and gps tests check the emulated
#                   kernel against it
: "${MTKOSS_TREE:?set MTKOSS_TREE to an Android 11 source tree}"
: "${MTKOSS_SYSROOT:?set MTKOSS_SYSROOT to a copy of your phone root (with system/)}"
: "${MTKOSS_PLATFORM:?set MTKOSS_PLATFORM, e.g. mt6737t}"
MTKOSS_EMU=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
MTKOSS_DEVICE=${MTKOSS_DEVICE:-ctyon-ct07}
export MTKOSS_KERNEL_SRC MTKOSS_TREE MTKOSS_SYSROOT MTKOSS_PLATFORM MTKOSS_EMU MTKOSS_DEVICE MTKOSS_CRT_DIR
export ARMCC=$MTKOSS_EMU/armcc RUN32=$MTKOSS_EMU/run32
