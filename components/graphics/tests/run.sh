#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Differential tests for the graphics component.
#   tests/run.sh <outdir>
# Builds everything, runs the stock modules and the replacements against the
# same emulated kernel, compares every answer, ioctl and return code, and
# checks the emulator's own answers against the kernel ABI.
set -u
: "${RUN32:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"
: "${MTKOSS_PLATFORM:?source tools/emu/env.sh first}"
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../.." && pwd)
OUT=${1:?usage: run.sh <outdir>}
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)

SYSROOT=$MTKOSS_SYSROOT
DEVICE=${MTKOSS_DEVICE:-ctyon-ct07}
CONF_DIR=$OUT/config
LIBROOT=$SYSROOT/system/lib
GRALLOC_STOCK=/system/lib/hw/gralloc.$MTKOSS_PLATFORM.so
MEMTRACK_STOCK=/system/lib/hw/memtrack.$MTKOSS_PLATFORM.so
GE_STOCK=/system/lib/libgralloc_extra.so
ION_STOCK=/system/lib/libion_mtk.so
GED_STOCK=/system/lib/libged.so
GPUAUX_STOCK=/system/lib/libgpu_aux.so
UIEXT_STOCK=/system/lib/libui_ext.so

for f in "$SYSROOT$GRALLOC_STOCK" "$SYSROOT$MEMTRACK_STOCK" "$SYSROOT$GE_STOCK" \
         "$SYSROOT$ION_STOCK" "$SYSROOT$GED_STOCK" "$SYSROOT$GPUAUX_STOCK" \
         "$SYSROOT$UIEXT_STOCK"; do
    if [ ! -f "$f" ]; then
        echo "missing stock module: $f"
        exit 2
    fi
done

FAIL=0
fail() { echo "FAIL: $*"; FAIL=1; }
pass() { echo "PASS: $*"; }

"$HERE/build.sh" "$OUT" || exit 1
for f in "$REPO/devices/$DEVICE/graphics/"*.conf; do
    [ -e "$f" ] || continue
    cp "$f" "$CONF_DIR/"
done
mkdir -p "$OUT/ion" "$OUT/gralloc" "$OUT/gedlib" "$OUT/memtrack" "$OUT/ui_ext"

qrun() { # qrun [qemu -E options ...] program args...
    ( cd "$OUT" && "$RUN32" -E LD_LIBRARY_PATH=".:/system/lib:/system/vendor/lib" "$@" )
}

# ---- 1. ION emulator contract and libion_mtk differential -----------------
echo "== ION"
ION_DIR=$OUT/ion
for stage in contract contract-fb:0x1000 contract-fb:0x100000; do
    name=${stage%%:*}
    size=""
    [ "$stage" != "$name" ] && size=${stage#*:}
    pfx=$ION_DIR/a-$name-${size:-none}
    if [ -n "$size" ]; then
        qrun -E LD_PRELOAD="$OUT/libemu.so" -E EMU_FB_SIZE="$size" \
            ./ion_probe "$name" >"$pfx.out" 2>"$pfx.emu"
    else
        qrun -E LD_PRELOAD="$OUT/libemu.so" \
            ./ion_probe "$name" >"$pfx.out" 2>"$pfx.emu"
    fi
    if grep -q 'FAIL\|cannot open' "$pfx.out"; then
        echo "  $name ${size:+(EMU_FB_SIZE=$size)}: FAILED"
        grep 'FAIL\|cannot open' "$pfx.out" | head -20
        FAIL=1
    else
        n=$(grep -c CONTRACT "$pfx.out")
        if [ "$n" -eq 0 ]; then
            fail "ION $name produced no CONTRACT answers"
        else
            echo "  $name ${size:+(EMU_FB_SIZE=$size)}: every answer matches the kernel ($n cases)"
        fi
    fi
done

qrun -E LD_PRELOAD="$OUT/libemu.so" ./ion_probe api "$ION_STOCK" \
    >"$ION_DIR/api-stock.out" 2>"$ION_DIR/api-stock.emu"
qrun -E LD_PRELOAD="$OUT/libemu.so" ./ion_probe api ./libion_mtk_new.so \
    >"$ION_DIR/api-ours.out" 2>"$ION_DIR/api-ours.emu"
for f in out emu; do
    awk -f "$HERE/ion/filter.awk" "$ION_DIR/api-stock.$f" >"$ION_DIR/api-stock.$f.f"
    awk -f "$HERE/ion/filter.awk" "$ION_DIR/api-ours.$f" >"$ION_DIR/api-ours.$f.f"
    if diff -u "$ION_DIR/api-stock.$f.f" "$ION_DIR/api-ours.$f.f" >"$ION_DIR/api-$f.diff"; then
        pass "ION api/$f identical ($(wc -l < "$ION_DIR/api-stock.$f.f") lines)"
    else
        fail "ION api/$f differs, see $ION_DIR/api-$f.diff"
        head -20 "$ION_DIR/api-$f.diff"
    fi
done
qrun -E LD_PRELOAD="$OUT/libemu.so" ./ion_probe api-null "$ION_STOCK" \
    >"$ION_DIR/null-stock.out" 2>"$ION_DIR/null-stock.emu"
qrun -E LD_PRELOAD="$OUT/libemu.so" ./ion_probe api-null ./libion_mtk_new.so \
    >"$ION_DIR/null-ours.out" 2>"$ION_DIR/null-ours.emu"
if grep -q 'mt_ion_open(NULL) -> fd' "$ION_DIR/null-ours.out" &&
   ! grep -q 'mt_ion_open(NULL) -> fd' "$ION_DIR/null-stock.out"; then
    pass "ION NULL client name: stock dies, replacement returns a descriptor (documented)"
else
    fail "ION NULL client name behaved unexpectedly"
fi

# ---- 2. gralloc: full sweep, round4 selection and stateful scenarios ------
echo "== gralloc"
G=$OUT/gralloc
unset EMU_GRALLOC DT_SEL
run_gralloc() { # $1=prefix $2=module $3=extra $4=extra qemu env args...
    local pfx=$1 mod=$2 ge=$3
    shift 3
    qrun -E LD_PRELOAD="$OUT/libemu.so" -E DT_SEL="${DT_SEL:-}" "$@" \
        ./dt "$mod" "$ge" >"$pfx.out" 2>"$pfx.emu"
}
run_gralloc "$G/sweep-stock" "$GRALLOC_STOCK" "$GE_STOCK"
run_gralloc "$G/sweep-ours" ./gralloc_new.so ./libgralloc_extra_new.so
for f in out emu; do
    awk -v hwget=1 -f "$HERE/gralloc/filter.awk" "$G/sweep-stock.$f" >"$G/sweep-stock.$f.f"
    awk -v hwget=1 -f "$HERE/gralloc/filter.awk" "$G/sweep-ours.$f" >"$G/sweep-ours.$f.f"
    if diff -u "$G/sweep-stock.$f.f" "$G/sweep-ours.$f.f" >"$G/sweep-$f.diff"; then
        pass "gralloc sweep/$f identical apart from documented classes ($(wc -l < "$G/sweep-stock.$f.f") lines)"
    else
        fail "gralloc sweep/$f differs, see $G/sweep-$f.diff"
        head -20 "$G/sweep-$f.diff"
    fi
done

DT_SEL=round4 run_gralloc "$G/round4-stock" "$GRALLOC_STOCK" "$GE_STOCK" \
    -E EMU_GRALLOC="$GRALLOC_STOCK"
DT_SEL=round4 run_gralloc "$G/round4-ours" ./gralloc_new.so ./libgralloc_extra_new.so \
    -E EMU_GRALLOC="./gralloc_new.so"
for f in out emu; do
    awk -v hwget=0 -f "$HERE/gralloc/filter.awk" "$G/round4-stock.$f" >"$G/round4-stock.$f.f"
    awk -v hwget=0 -f "$HERE/gralloc/filter.awk" "$G/round4-ours.$f" >"$G/round4-ours.$f.f"
    if diff -u "$G/round4-stock.$f.f" "$G/round4-ours.$f.f" >"$G/round4-$f.diff"; then
        pass "gralloc round4/$f identical ($(wc -l < "$G/round4-stock.$f.f") lines)"
    else
        fail "gralloc round4/$f differs, see $G/round4-$f.diff"
        head -30 "$G/round4-$f.diff"
    fi
done

for scen in xproc cache errors free; do
    qrun -E LD_PRELOAD="$OUT/libemu.so" -E EMU_GRALLOC="$GRALLOC_STOCK" \
        ./td "$scen" "$GRALLOC_STOCK" >"$G/$scen-stock.out" 2>"$G/$scen-stock.emu"
    qrun -E LD_PRELOAD="$OUT/libemu.so" -E EMU_GRALLOC="./gralloc_new.so" \
        ./td "$scen" ./gralloc_new.so >"$G/$scen-ours.out" 2>"$G/$scen-ours.emu"
    for f in out emu; do
        awk -v hwget=0 -f "$HERE/gralloc/filter.awk" "$G/$scen-stock.$f" >"$G/$scen-stock.$f.f"
        awk -v hwget=0 -f "$HERE/gralloc/filter.awk" "$G/$scen-ours.$f" >"$G/$scen-ours.$f.f"
        if diff -u "$G/$scen-stock.$f.f" "$G/$scen-ours.$f.f" >"$G/$scen-$f.diff"; then
            pass "gralloc $scen/$f identical ($(wc -l < "$G/$scen-stock.$f.f") lines)"
        else
            fail "gralloc $scen/$f differs, see $G/$scen-$f.diff"
            head -20 "$G/$scen-$f.diff"
        fi
    done
done

# ---- 3. libged / libgpu_aux ----------------------------------------------
echo "== ged and gpu_aux"
D=$OUT/gedlib
GPUAUX_SRC=${MTKOSS_graphics_GPU_AUX_LIB:-$SYSROOT$GPUAUX_STOCK}
python3 "$REPO/tools/graphics-aux-table.py" "$GPUAUX_SRC" \
    0x32315659 0x14 0x23 0x5 0x22 0x100 0x10f null >"$D/aux_table.txt"
for who in stock repl; do
    if [ "$who" = stock ]; then
        GEDLIB=$GED_STOCK
        GPULIB=$GPUAUX_STOCK
    else
        GEDLIB=./libged_new.so
        GPULIB=./libgpu_aux_new.so
    fi
    for lib in ged gpuaux; do
        rm -f "$D/$who.$lib.log"
        if [ "$lib" = ged ]; then path=$GEDLIB; else path=$GPULIB; fi
        qrun -E LD_PRELOAD="$OUT/libemul_ged.so" -E T5_LOG="$D/$who.$lib.log" \
            ./ged_probe "$lib" "$path" >"$D/$who.$lib.txt" 2>"$D/$who.$lib.err" || true
    done
done
if python3 "$HERE/gedlib/compare.py" "$D" "$D/aux_table.txt" >"$D/compare.log" 2>&1; then
    pass "gedlib $(cat "$D/compare.log")"
else
    fail "gedlib differs, see $D/compare.log"
    cat "$D/compare.log" | head -40
fi

# ---- 4. memtrack ----------------------------------------------------------
echo "== memtrack"
M=$OUT/memtrack
syms() {
    readelf --dyn-syms -W "$1" |
        awk '$7!="UND" && ($4=="FUNC"||$4=="OBJECT") && $7!="ABS"{print $8}' |
        sed 's/@.*//' | grep -vE '^$' | sort -u
}
syms "$SYSROOT$MEMTRACK_STOCK" >"$M/syms.stock"
syms "$OUT/memtrack_new.so" >"$M/syms.ours"
missing=$(comm -23 "$M/syms.stock" "$M/syms.ours")
if [ -n "$missing" ]; then
    fail "memtrack replacement misses exports: $(echo "$missing" | tr '\n' ' ')"
else
    pass "memtrack exports every stock symbol ($(wc -l < "$M/syms.stock") names)"
fi
for scn in kernel named missing; do
    for who in stock repl; do
        if [ "$who" = stock ]; then lib=$MEMTRACK_STOCK; else lib=./memtrack_new.so; fi
        rm -f "$M/$who.$scn.emu"
        qrun -E GRAPHICS_MT_SCENARIO="$scn" -E GRAPHICS_MT_LOG="$M/$who.$scn.emu" \
            -E LD_PRELOAD="$OUT/libemu_dbgfs.so" \
            ./t6mt "$lib" >"$M/$who.$scn.out" 2>"$M/$who.$scn.err" || true
    done
    for kind in out emu err; do
        if diff -u "$M/stock.$scn.$kind" "$M/repl.$scn.$kind" >"$M/diff.$scn.$kind"; then
            pass "memtrack $scn/$kind identical ($(wc -l < "$M/stock.$scn.$kind") lines)"
        else
            fail "memtrack $scn/$kind differs, see $M/diff.$scn.$kind"
            head -20 "$M/diff.$scn.$kind"
        fi
    done
done

# ---- 4b. memtrack with no configuration file at all -----------------------
# The platform defaults are the reference phone's answers; the ION clients
# directory default is /sys/kernel/debug/ion/clients/ while the reference
# phone's graphics.conf names the /d debugfs alias (CONFIG.md).
echo "== memtrack without graphics.conf"
NOCFG_SAVED=$OUT/config.saved
rm -rf "$NOCFG_SAVED"
mv "$CONF_DIR" "$NOCFG_SAVED"
mkdir -p "$CONF_DIR"
for scn in kernel named; do
    rm -f "$M/noconf.$scn.emu"
    qrun -E GRAPHICS_MT_SCENARIO="$scn" -E GRAPHICS_MT_LOG="$M/noconf.$scn.emu" \
        -E LD_PRELOAD="$OUT/libemu_dbgfs.so" \
        ./t6mt ./memtrack_new.so >"$M/noconf.$scn.out" 2>"$M/noconf.$scn.err" || true
    for kind in out err; do
        if diff -u "$M/stock.$scn.$kind" "$M/noconf.$scn.$kind" \
            >"$M/noconf.$scn.$kind.diff"; then
            pass "memtrack no-config $scn/$kind matches stock answers (platform defaults)"
        else
            fail "memtrack no-config $scn/$kind differs, see $M/noconf.$scn.$kind.diff"
            head -20 "$M/noconf.$scn.$kind.diff"
        fi
    done
    if grep -q 'ME fopen /sys/kernel/debug/ion/clients/' "$M/noconf.$scn.emu" &&
       grep -q 'ME fopen /sys/kernel/debug/mali0/gpu_memory' "$M/noconf.$scn.emu"; then
        pass "memtrack no-config $scn uses the documented platform default paths"
    else
        fail "memtrack no-config $scn did not use the platform default paths"
        head -20 "$M/noconf.$scn.emu"
    fi
done
rm -rf "$CONF_DIR"
mv "$NOCFG_SAVED" "$CONF_DIR"

# ---- 5. libui_ext getBitsPerPixel ----------------------------------------
echo "== ui_ext"
U=$OUT/ui_ext
qrun ./ui_ext_probe "$UIEXT_STOCK" >"$U/stock.out" 2>"$U/stock.err"
qrun ./ui_ext_probe ./libui_ext_new.so >"$U/ours.out" 2>"$U/ours.err"
if diff -u "$U/stock.out" "$U/ours.out" >"$U/out.diff"; then
    pass "ui_ext getBitsPerPixel identical ($(wc -l < "$U/stock.out") lines)"
else
    fail "ui_ext differs, see $U/out.diff"
    cat "$U/out.diff" | head -20
fi

if [ "$FAIL" -eq 0 ]; then
    echo "OK: all graphics differential tests passed"
else
    echo "FAILED: see $OUT"
fi
exit "$FAIL"
