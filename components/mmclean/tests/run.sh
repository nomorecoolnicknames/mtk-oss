#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Verdict proof for the mmclean component: rebuilds the loader graph of the
# stock system tree, applies the removals REMOVED.md describes and checks
# every verdict in expected.tsv plus the static claims behind them
# (SPEC.md carries the evidence, AUDIT.md the source lines).
#
#   tests/run.sh <outdir>
#
# Environment (defaults are the CT07 machine paths, override for another
# phone): MMCLEAN_SYSROOT, MMCLEAN_A11, MMCLEAN_KERNEL, MMCLEAN_DEVICE,
# MMCLEAN_MTKOSS.  Exits non-zero on any failed check.  Writes only into
# <outdir>; nothing from the stock tree is committed.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${1:?usage: run.sh <outdir>}
mkdir -p "$OUT"
exec python3 "$HERE/mmclean_test.py" "$OUT"
