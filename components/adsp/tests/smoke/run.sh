#!/bin/sh
# Informational probe, NOT part of the pass/fail proof in ../run.sh.
# Executes the stock SCO codec libraries under qemu (the run32 wrapper)
# to confirm by execution what SPEC.md section 3.8 reads from the
# disassembly: the GetBufferSize values and the CVSD encoder ABI.
#
# Needs three things that live on the reverse-engineering host, not in
# this repository:
#   MTKOSS_ARMCC  32-bit Android compiler (armcc)
#   MTKOSS_RUN32  qemu-arm wrapper that runs a 32-bit program against the
#                 stock system tree (sets LD_LIBRARY_PATH itself)
# Without them the probe prints a skip line and exits 0.
set -u
here=$(cd "$(dirname "$0")" && pwd)
ARMCC=${MTKOSS_ARMCC:-}
RUN32=${MTKOSS_RUN32:-}
if [ -z "$ARMCC" ] || [ -z "$RUN32" ]; then
    echo "smoke: skipped (set MTKOSS_ARMCC and MTKOSS_RUN32 to run the stock codecs under qemu)"
    exit 0
fi

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

"$ARMCC" --so "$here/drvb_stub.c" -o "$tmp/drvb_stub.so" || exit 1
"$ARMCC" "$here/sizes.c" -o "$tmp/sizes" || exit 1
"$ARMCC" "$here/cvsd_enc.c" -o "$tmp/cvsd_enc" || exit 1

echo "smoke: GetBufferSize (no interposer needed for these entry points)"
"$RUN32" "$tmp/sizes" || exit 1
echo "smoke: CVSD encode (drvb_f0 interposed to return 0, see AUDIT.md)"
"$RUN32" -E LD_PRELOAD="$tmp/drvb_stub.so" "$tmp/cvsd_enc" || exit 1
