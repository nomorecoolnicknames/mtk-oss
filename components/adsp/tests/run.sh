#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Differential proof for the adsp removals (SPEC.md section 2).
#
#   tests/run.sh <outdir>
#
# Environment:
#   MTKOSS_SYSROOT       stock Android system tree of the phone (required)
#   MTKOSS_DEVICE_TREE   Android 11 device tree holding proprietary-files.txt
#                        (required for the image scan)
#   MTKOSS_PLATFORM      board platform, default mt6737t
#   MTKOSS_TREE          AOSP/Android 11 source tree; when set, its
#                        frameworks/av, system/media, system/bt, system/core,
#                        hardware, packages and vendor/lineage are also
#                        scanned for references (slow, opt-in)
#
# The suite has three parts:
#   1. stock control   - scan the whole stock tree; the closed HAL and its
#                        chain MUST appear as consumers (a scanner that finds
#                        nothing everywhere proves nothing);
#   2. open image      - scan exactly the files the Android 11 image ships,
#                        minus the files the mtk-oss components replace; no
#                        consumer of a removed library may remain;
#   3. references      - no code, makefile or rc reference to a removed
#                        library outside tests/allowlist.txt, in the device
#                        tree, in the open audio component, and (opt-in) in
#                        the AOSP tree.
# Exits non-zero on any failure.
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)
OUT=${1:?usage: run.sh <outdir>}
mkdir -p "$OUT"

SYSROOT=${MTKOSS_SYSROOT:?set MTKOSS_SYSROOT to the stock system tree}
DEVTREE=${MTKOSS_DEVICE_TREE:?set MTKOSS_DEVICE_TREE to the Android 11 device tree}
PLATFORM=${MTKOSS_PLATFORM:-mt6737t}
AUDIO_COMPONENT=${MTKOSS_AUDIO_COMPONENT:-$ROOT/components/audio}

# --- the removed sonames, from this component's component.mk ---------------
# Parse the make syntax (:= with backslash continuations) without make.
mk_var() { # mk_var <component.mk> <VAR>
    python3 - "$1" "$2" "$PLATFORM" <<'EOF'
import re, sys
mk, var, platform = sys.argv[1], sys.argv[2], sys.argv[3]
text = open(mk).read()
m = re.search(r'^' + re.escape(var) + r'\s*:?=\s*((?:[^\n]*\\\n)*[^\n]*)', text, re.M)
if not m:
    sys.exit(0)
line = m.group(1).replace('\\\n', ' ')
line = line.replace('$(MTKOSS_PLATFORM)', platform)
line = line.replace('$(TARGET_BOARD_PLATFORM)', platform)
print(' '.join(line.split()))
EOF
}

ADSP_REPLACES=$(mk_var "$HERE/../component.mk" MTKOSS_adsp_REPLACES)
AUDIO_REPLACES=$(mk_var "$AUDIO_COMPONENT/component.mk" MTKOSS_audio_REPLACES)

SONAMES=$(python3 -c "
import sys
print(','.join(sorted({t.rsplit('/',1)[-1] for t in '''$ADSP_REPLACES'''.split() if t.endswith('.so')})))
")
REMOVE=$(printf '%s\n%s\n' $ADSP_REPLACES $AUDIO_REPLACES | sort -u)

printf '%s\n' "$REMOVE" > "$OUT/removed-files.txt"
echo "removed sonames: $SONAMES"
echo "removed files: $(echo "$REMOVE" | wc -l)"

# Every removed file should exist in the stock tree (a stale list is a note,
# not a failure: the file may already be gone on a re-run).
for f in $REMOVE; do
    [ -e "$SYSROOT/$f" ] || echo "note: $f not present in the sysroot"
done

SCAN="python3 $HERE/scan_consumers.py"
FAILED=0

echo "=== 1. stock control scan (consumers must exist) ==="
$SCAN stock --root "$SYSROOT" --libs "$SONAMES" --expect any \
    | tee "$OUT/stock-consumers.txt" || FAILED=1

echo "=== 2. open image scan (no consumer may remain) ==="
printf '%s\n' "$REMOVE" > "$OUT/remove.txt"
$SCAN image --root "$SYSROOT" --libs "$SONAMES" \
    --list "$DEVTREE/proprietary-files.txt" --remove-file "$OUT/remove.txt" \
    | tee "$OUT/image-consumers.txt" || FAILED=1

echo "=== 3a. device tree references ==="
$SCAN refs --roots "$DEVTREE" --base "$DEVTREE" --libs "$SONAMES" \
    --allowlist "$HERE/allowlist.txt" \
    | tee "$OUT/devtree-refs.txt" || FAILED=1

echo "=== 3b. open audio component references ==="
$SCAN refs --roots "$AUDIO_COMPONENT/src" "$AUDIO_COMPONENT/Android.mk" "$AUDIO_COMPONENT/component.mk" \
    --base "$AUDIO_COMPONENT" --libs "$SONAMES" \
    | tee "$OUT/openhal-refs.txt" || FAILED=1

echo "=== 3c. open audio component link list ==="
# No removed library may appear in the HAL's LOCAL_*_LIBRARIES.
MODULES=$(python3 -c "
import sys
print(' '.join(sorted({t.rsplit('/',1)[-1][:-3] for t in '''$ADSP_REPLACES'''.split() if t.endswith('.so')})))
")
LINKS=$(python3 - "$AUDIO_COMPONENT/Android.mk" <<'EOF'
import re, sys
text = open(sys.argv[1]).read()
out = []
for m in re.finditer(r'LOCAL_(?:SHARED|STATIC)_LIBRARIES\s*:?=\s*((?:[^\n]*\\\n)*[^\n]*)', text):
    out.append(m.group(1).replace('\\\n', ' '))
print(' '.join(' '.join(out).split()))
EOF
)
BADLINKS=$(python3 -c "
links = '''$LINKS'''.split()
mods = set('''$MODULES'''.split())
print(' '.join(sorted(set(links) & mods)))
")
if [ -n "$BADLINKS" ]; then
    echo "FAIL: open HAL links removed libraries: $BADLINKS"
    FAILED=1
else
    echo "ok: open HAL link list is clean"
fi

if [ -n "${MTKOSS_TREE:-}" ]; then
    echo "=== 3d. AOSP tree references (slow) ==="
    ROOTS=""
    for d in frameworks/av frameworks/base system/media system/bt system/core hardware packages vendor/lineage; do
        [ -d "$MTKOSS_TREE/$d" ] && ROOTS="$ROOTS $MTKOSS_TREE/$d"
    done
    # shellcheck disable=SC2086
    $SCAN refs --roots $ROOTS --base "$MTKOSS_TREE" --libs "$SONAMES" \
        | tee "$OUT/aosp-refs.txt" || FAILED=1
else
    echo "=== 3d. AOSP tree references: SKIPPED (set MTKOSS_TREE to enable) ==="
fi

if [ "$FAILED" -ne 0 ]; then
    echo "adsp tests FAILED (see $OUT)"
    exit 1
fi
echo "adsp tests passed (logs in $OUT)"
