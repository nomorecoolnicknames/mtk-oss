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
PLAT=${MTKOSS_PLATFORM_DIR:-$REPO/platform/mt6735-k3.18}

# Stock modules live in /system/lib on the CT07 and in /system/vendor/lib on
# the Pro 7s; hw/ modules sit in the hw/ subdirectory of either. Resolve each
# to its guest path, which qemu-arm -L maps onto the sysroot.
stock_path() { # $1 = path relative to a lib directory, e.g. hw/gralloc.mt6757.so
    local rel=$1 base
    for base in system/lib system/vendor/lib; do
        if [ -f "$SYSROOT/$base/$rel" ]; then
            echo "/$base/$rel"
            return 0
        fi
    done
    return 1
}

GRALLOC_STOCK=$(stock_path "hw/gralloc.$MTKOSS_PLATFORM.so") || \
    { echo "missing stock module: hw/gralloc.$MTKOSS_PLATFORM.so"; exit 2; }
GE_STOCK=$(stock_path libgralloc_extra.so) || \
    { echo "missing stock module: libgralloc_extra.so"; exit 2; }
ION_STOCK=$(stock_path libion_mtk.so) || \
    { echo "missing stock module: libion_mtk.so"; exit 2; }
GED_STOCK=$(stock_path libged.so) || \
    { echo "missing stock module: libged.so"; exit 2; }
GPUAUX_STOCK=$(stock_path libgpu_aux.so) || \
    { echo "missing stock module: libgpu_aux.so"; exit 2; }
UIEXT_STOCK=$(stock_path libui_ext.so) || \
    { echo "missing stock module: libui_ext.so"; exit 2; }

# memtrack: the CT07 ships the MTK memtrack HAL module (memtrack.mt6737t.so).
# The Pro 7s stock image has no memtrack HAL module at all, only the AOSP
# client library libmemtrack.so, which looks the module up by name and finds
# nothing. A platform without the module declares so in the marker file
# graphics-no-memtrack-hal; the test then proves the absence instead of
# comparing against a stock module.
MEMTRACK_STOCK=$(stock_path "hw/memtrack.$MTKOSS_PLATFORM.so" || true)
if [ -z "$MEMTRACK_STOCK" ] && [ ! -f "$PLAT/graphics-no-memtrack-hal" ]; then
    echo "missing stock module: hw/memtrack.$MTKOSS_PLATFORM.so"
    exit 2
fi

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
done

# ION_SYS_DMA_OP flush-all (the bare "cmd=5 type=N -> 0" log lines): the two
# sides may legitimately send different dma_type values, because the stock
# blob was built against an older userspace enum than the kernel it runs on.
# The platform header declares both values (ION_DMA_CACHE_FLUSH_ALL for the
# kernel, ION_DMA_CACHE_FLUSH_ALL_STOCK for the stock blob). When the traces
# differ, check each side against its own header value and normalize just
# those lines, so the rest of the log is still compared byte for byte. Silent
# when the two sides agree; the difference is deliberate (SPEC.md
# "Deliberate differences").
flush_pat='cmd=5 type=[0-9]+ -> 0'
s_types=$(grep -oE "$flush_pat" "$ION_DIR/api-stock.emu.f" | sort -u)
o_types=$(grep -oE "$flush_pat" "$ION_DIR/api-ours.emu.f" | sort -u)
if [ -n "$s_types" ] && [ -n "$o_types" ] && [ "$s_types" != "$o_types" ]; then
    s_type=$(printf '%s\n' "$s_types" | sed -n 's/.*type=\([0-9][0-9]*\) -> 0/\1/p')
    o_type=$(printf '%s\n' "$o_types" | sed -n 's/.*type=\([0-9][0-9]*\) -> 0/\1/p')
    hdr=$(awk '/^#define ION_DMA_CACHE_FLUSH_ALL / {print $3}' \
          "$MTKOSS_PLATFORM_DIR/graphics_ion.h")
    hdr_stock=$(awk '/^#define ION_DMA_CACHE_FLUSH_ALL_STOCK / {print $3}' \
          "$MTKOSS_PLATFORM_DIR/graphics_ion.h")
    if [ "$(printf '%s\n' "$s_types" | wc -l)" -eq 1 ] &&
       [ "$(printf '%s\n' "$o_types" | wc -l)" -eq 1 ] &&
       [ "$o_type" = "$hdr" ] && [ "$s_type" = "$hdr_stock" ]; then
        sed -i "s/cmd=5 type=$s_type -> 0/cmd=5 type=FLUSH_ALL -> 0/" "$ION_DIR/api-stock.emu.f"
        sed -i "s/cmd=5 type=$o_type -> 0/cmd=5 type=FLUSH_ALL -> 0/" "$ION_DIR/api-ours.emu.f"
        pass "ION api/emu flush-all dma_type: stock sends $s_type, replacement sends $o_type (both match their platform header values; deliberate difference, SPEC.md)"
    else
        fail "ION api/emu flush-all dma_type differs unexpectedly (stock [$s_types], replacement [$o_types], header values $hdr / $hdr_stock)"
    fi
fi

for f in out emu; do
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

# The layout query: refused by the stock, answered like a CPU lock by ours.
qrun -E LD_PRELOAD="$OUT/libemu.so" -E EMU_GRALLOC="$GRALLOC_STOCK" \
    ./td layout "$GRALLOC_STOCK" >"$G/layout-stock.out" 2>"$G/layout-stock.emu"
qrun -E LD_PRELOAD="$OUT/libemu.so" -E EMU_GRALLOC="./gralloc_new.so" \
    ./td layout ./gralloc_new.so >"$G/layout-ours.out" 2>"$G/layout-ours.emu"
n_stock=$(grep -c '^LAYOUT fmt=0x[0-9a-f]* query=-22$' "$G/layout-stock.out")
n_ours=$(grep -c '^LAYOUT fmt=0x[0-9a-f]* query=0 y=0 .* same=1 kept=1$' "$G/layout-ours.out")
if [ "$n_stock" = 3 ] && [ "$n_ours" = 3 ]; then
    pass "gralloc layout query: stock refuses, replacement returns the offsets (documented)"
else
    fail "gralloc layout query: stock refused $n_stock of 3, replacement answered $n_ours of 3"
    grep '^LAYOUT' "$G/layout-stock.out" "$G/layout-ours.out"
fi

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
if python3 "$HERE/gedlib/compare.py" "$D" "$D/aux_table.txt" "$PLAT" >"$D/compare.log" 2>&1; then
    pass "gedlib $(cat "$D/compare.log")"
else
    fail "gedlib differs, see $D/compare.log"
    cat "$D/compare.log" | head -40
fi

# ---- 4. memtrack ----------------------------------------------------------
echo "== memtrack"
M=$OUT/memtrack
if [ -z "$MEMTRACK_STOCK" ]; then
    # No stock memtrack HAL module on this platform (declared by the marker
    # file graphics-no-memtrack-hal in the platform directory). Prove the
    # absence the way NOTES.md records it: no memtrack.<variant>.so anywhere
    # in the image, and the AOSP client library resolves the module by name
    # through hw_get_module, so it finds nothing.
    found=$(find "$SYSROOT" -name 'memtrack.*.so' | head -5)
    if [ -z "$found" ]; then
        pass "memtrack: no memtrack HAL module anywhere in the stock image (nothing to replace)"
    else
        fail "memtrack: platform declares the module absent but found: $found"
    fi
    CLIENT=$(stock_path libmemtrack.so || true)
    if [ -n "$CLIENT" ] && readelf --dyn-syms -W "$SYSROOT$CLIENT" \
        | grep -q 'UND hw_get_module'; then
        pass "memtrack: stock client $CLIENT looks the module up by name (hw_get_module) and finds none"
    else
        fail "memtrack: expected the AOSP client libmemtrack.so with an undefined hw_get_module"
    fi
else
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
fi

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
