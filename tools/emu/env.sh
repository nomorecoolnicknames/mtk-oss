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
#   MTKOSS_CRT_DIR64 optional: the same for AArch64 (see tools/emu/armcc64); tools/emu/crt64.sh
#                   builds the objects from the tree's bionic sources
#   MTKOSS_KERNEL_SRC the phone's kernel tree; the audio, fm and gps tests check the emulated
#                   kernel against it
#   MTKOSS_KERNEL_VERSION optional: kernel line, e.g. 4.9 (default: the platform's entry in
#                   platform/platforms.mk, else 3.18)
#   MTKOSS_PLATFORM_DIR optional: overrides the platform header directory the tests compile
#                   against (default: platform/<family>-k<kernel version>, resolved from
#                   platform/platforms.mk)
: "${MTKOSS_TREE:?set MTKOSS_TREE to an Android 11 source tree}"
: "${MTKOSS_SYSROOT:?set MTKOSS_SYSROOT to a copy of your phone root (with system/)}"
: "${MTKOSS_PLATFORM:?set MTKOSS_PLATFORM, e.g. mt6737t}"
MTKOSS_EMU=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
MTKOSS_DEVICE=${MTKOSS_DEVICE:-ctyon-ct07}
MTKOSS_REPO=$(cd "$MTKOSS_EMU/../.." && pwd)

# Resolve the platform family and the default kernel line from platforms.mk, the same
# mapping the Android build uses (Android.mk). MTKOSS_KERNEL_VERSION and
# MTKOSS_PLATFORM_DIR override it.
read -r MTKOSS_FAMILY MTKOSS_KERNEL_DEFAULT <<<"$(awk -v p="$MTKOSS_PLATFORM" '
    /^MTKOSS_FAMILY_[A-Za-z0-9_]+[ \t]*:=/ {
        name = $1
        sub(/^MTKOSS_FAMILY_/, "", name)
        for (i = 3; i <= NF; i++) if ($i == p) fam = name
    }
    /^MTKOSS_KERNEL_DEFAULT_[A-Za-z0-9_]+[ \t]*:=/ {
        name = $1
        sub(/^MTKOSS_KERNEL_DEFAULT_/, "", name)
        if (name == p) kv = $3
    }
    END { if (fam != "") print fam, (kv == "" ? "3.18" : kv) }' "$MTKOSS_REPO/platform/platforms.mk")"
[ -n "$MTKOSS_FAMILY" ] || { echo "env.sh: no platform family for $MTKOSS_PLATFORM in platform/platforms.mk" >&2; return 2 2>/dev/null || exit 2; }
MTKOSS_KERNEL_VERSION=${MTKOSS_KERNEL_VERSION:-$MTKOSS_KERNEL_DEFAULT}
MTKOSS_PLATFORM_DIR=${MTKOSS_PLATFORM_DIR:-$MTKOSS_REPO/platform/$MTKOSS_FAMILY-k$MTKOSS_KERNEL_VERSION}
[ -d "$MTKOSS_PLATFORM_DIR" ] || { echo "env.sh: no platform directory at $MTKOSS_PLATFORM_DIR" >&2; return 2 2>/dev/null || exit 2; }
export MTKOSS_KERNEL_SRC MTKOSS_TREE MTKOSS_SYSROOT MTKOSS_PLATFORM MTKOSS_EMU MTKOSS_DEVICE MTKOSS_CRT_DIR
export MTKOSS_CRT_DIR64
export MTKOSS_KERNEL_VERSION MTKOSS_PLATFORM_DIR
export ARMCC=$MTKOSS_EMU/armcc RUN32=$MTKOSS_EMU/run32
export ARMCC64=$MTKOSS_EMU/armcc64 RUN64=$MTKOSS_EMU/run64
