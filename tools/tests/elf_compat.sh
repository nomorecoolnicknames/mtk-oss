#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Proof for tools/mtkoss_elf.py:
#   1. run every generator twice on the stock files, once from the last
#      pyelftools revision in git history and once from the current tree, and
#      compare every generated file byte for byte;
#   2. compare mtkoss_elf.py with pyelftools on every ELF under
#      $MTKOSS_SYSROOT/system/lib and system/lib/hw: headers, sections and
#      their data, symbol tables, program headers and relocations.
# pyelftools and capstone are needed here for the comparison only.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)

if [ -z "${MTKOSS_SYSROOT:-}" ]; then
    echo "elf_compat: set MTKOSS_SYSROOT to a copy of the phone root" >&2
    exit 2
fi
sysroot=$MTKOSS_SYSROOT
[ -d "$sysroot/system/lib" ] || {
    echo "elf_compat: $sysroot/system/lib not found" >&2
    exit 2
}

platform=${MTKOSS_PLATFORM:-}
if [ -z "$platform" ]; then
    for f in "$sysroot"/system/lib/hw/gps.*.so; do
        [ -e "$f" ] || continue
        base=${f##*/}
        platform=${base#gps.}
        platform=${platform%.so}
        break
    done
fi
[ -n "$platform" ] || {
    echo "elf_compat: cannot determine MTKOSS_PLATFORM" >&2
    exit 2
}

# The commit just before tools/mtkoss_elf.py was added has the last
# pyelftools-importing versions of the generators.  MTKOSS_ELF_BASELINE can
# override it.
baseline=${MTKOSS_ELF_BASELINE:-}
if [ -z "$baseline" ]; then
    added=$(git -C "$repo" log --format=%H --diff-filter=A -- tools/mtkoss_elf.py | tail -n 1 || true)
    if [ -n "$added" ]; then
        baseline=$(git -C "$repo" rev-parse "$added^" 2>/dev/null || true)
    fi
fi
if [ -z "$baseline" ]; then
    if git -C "$repo" show HEAD:tools/audio-extract.py 2>/dev/null | grep -q elftools; then
        baseline=HEAD
    fi
fi
[ -n "$baseline" ] || {
    echo "elf_compat: cannot find the pre-mtkoss_elf commit; set MTKOSS_ELF_BASELINE" >&2
    exit 2
}

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/old" "$tmp/logs/old" "$tmp/logs/new" "$tmp/old-out" "$tmp/new-out"

generators="audio-extract.py fgauge-extract.py fm-extract.py gps-extract.py
graphics-aux-table.py media-extract.py nvram-extract-defaults.py
sensors-extract.py stubs-extract.py thermal-extract.py ccci-port-table.py
connectivity-extract.py hwc-extract-ioctls.py ril-extract-stock.py"
for name in $generators; do
    git -C "$repo" show "$baseline:tools/$name" > "$tmp/old/$name"
done

run_generator() { # side name command...
    local side=$1 name=$2
    shift 2
    if ! "$@" >"$tmp/logs/$side/$name.out" 2>"$tmp/logs/$side/$name.err"; then
        echo "elf_compat: $side $name failed" >&2
        cat "$tmp/logs/$side/$name.err" >&2
        return 1
    fi
}

run_all() { # side toolsdir outdir
    local side=$1 tools=$2 out=$3
    mkdir -p "$out"/{audio,ccci,connectivity,fgauge,fm,gps,graphics,hwc,media,nvram,ril,sensors,stubs,thermal}

    run_generator "$side" audio python3 "$tools/audio-extract.py" \
        --nvram-lib "$sysroot/system/lib/libcustom_nvram.so" --out-dir "$out/audio"
    run_generator "$side" ccci python3 "$tools/ccci-port-table.py" \
        --header "$out/ccci/ccci_port_table_generated.h" "$sysroot/system/bin/muxreport"
    run_generator "$side" connectivity python3 "$tools/connectivity-extract.py" \
        --loader "$sysroot/system/bin/wmt_loader" \
        --bt-lib "$sysroot/system/lib/libbluetooth_mtk.so" --out-dir "$out/connectivity"
    run_generator "$side" fgauge python3 "$tools/fgauge-extract.py" \
        --stock-lib "$sysroot/system/lib/libfgauge.so" \
        --header "$out/fgauge/fgauge_stock_symbols.h"
    run_generator "$side" fm python3 "$tools/fm-extract.py" \
        --stock-lib "$sysroot/system/lib/libfmcust.so" --out-dir "$out/fm"
    run_generator "$side" gps python3 "$tools/gps-extract.py" \
        --stock-module "$sysroot/system/lib/hw/gps.$platform.so" --out-dir "$out/gps"
    if ! python3 "$tools/graphics-aux-table.py" \
        "$sysroot/system/lib/libgpu_aux.so" \
        0x32315659 0x14 0x23 0x5 0x22 0x100 0x10f null \
        > "$out/graphics/aux_table.txt" 2>"$tmp/logs/$side/graphics.err"; then
        echo "elf_compat: $side graphics-aux-table.py failed" >&2
        cat "$tmp/logs/$side/graphics.err" >&2
        return 1
    fi
    run_generator "$side" hwc python3 "$tools/hwc-extract-ioctls.py" \
        --stock "$sysroot/system/lib/hw/hwcomposer.$platform.so" \
        --out "$out/hwc/hwc-ioctls.txt"
    run_generator "$side" media python3 "$tools/media-extract.py" \
        --stock-lib "$sysroot/system/lib/libbwc.so" --out-dir "$out/media"
    run_generator "$side" nvram python3 "$tools/nvram-extract-defaults.py" \
        "$sysroot/system/lib/libcustom_nvram.so" "$out/nvram"
    run_generator "$side" ril python3 "$tools/ril-extract-stock.py" \
        --stock-lib "$sysroot/system/lib/mtk-ril.so" --out-dir "$out/ril"
    run_generator "$side" sensors python3 "$tools/sensors-extract.py" \
        --module "$sysroot/system/lib/hw/sensors.$platform.so" --out-dir "$out/sensors"
    run_generator "$side" stubs python3 "$tools/stubs-extract.py" \
        --sysroot "$sysroot" --out-dir "$out/stubs"
    run_generator "$side" thermal python3 "$tools/thermal-extract.py" \
        --module "$sysroot/system/bin/thermal" --out-dir "$out/thermal"
}

echo "== generators: pyelftools ($baseline) vs mtkoss_elf"
run_all old "$tmp/old" "$tmp/old-out"
run_all new "$repo/tools" "$tmp/new-out"
if diff -r "$tmp/old-out" "$tmp/new-out" >"$tmp/generators.diff"; then
    echo "PASS all generated files are identical"
else
    cat "$tmp/generators.diff" >&2
    exit 1
fi

echo "== ELF reader: mtkoss_elf vs pyelftools on stock libraries"
python3 - "$repo" "$sysroot" <<'PY'
import os
import sys

repo, sysroot = sys.argv[1], sys.argv[2]
sys.path.insert(0, os.path.join(repo, "tools"))
import mtkoss_elf
from elftools.elf.elffile import ELFFile as PyElfFile


def plain(value):
    if hasattr(value, "items"):
        return {key: plain(item) for key, item in value.items()}
    if isinstance(value, (list, tuple)):
        return [plain(item) for item in value]
    return value


def check_file(path):
    with open(path, "rb") as old_fp, open(path, "rb") as new_fp:
        old = PyElfFile(old_fp)
        new = mtkoss_elf.ELFFile(new_fp)
        assert old.elfclass == new.elfclass, (path, "elfclass")
        assert old.little_endian == new.little_endian, (path, "endianness")
        assert plain(old.header) == plain(new.header), (path, "header")

        old_sections = list(old.iter_sections())
        new_sections = list(new.iter_sections())
        assert len(old_sections) == len(new_sections), (path, "section count")
        for index, (a, b) in enumerate(zip(old_sections, new_sections)):
            assert a.name == b.name, (path, index, "name", a.name, b.name)
            for field in (
                "sh_name", "sh_type", "sh_flags", "sh_addr", "sh_offset",
                "sh_size", "sh_link", "sh_info", "sh_addralign", "sh_entsize",
            ):
                assert a[field] == b[field], (
                    path, index, field, a[field], b[field],
                )
            assert a.data() == b.data(), (path, index, "data")
            if a.name:
                assert old.get_section_index(a.name) == new.get_section_index(b.name), (
                    path, index, "section index by name",
                )
                assert plain(old.get_section_by_name(a.name).header) == plain(b.header), (
                    path, index, "section by name",
                )
            if a["sh_type"] in ("SHT_SYMTAB", "SHT_DYNSYM"):
                assert a.num_symbols() == b.num_symbols()
                for sym_index, (sa, sb) in enumerate(
                    zip(a.iter_symbols(), b.iter_symbols())
                ):
                    assert sa.name == sb.name, (
                        path, index, sym_index, "symbol name", sa.name, sb.name,
                    )
                    for field in ("st_name", "st_value", "st_size", "st_shndx"):
                        assert sa[field] == sb[field], (
                            path, index, sym_index, field, sa[field], sb[field],
                        )
                    assert plain(sa["st_info"]) == plain(sb["st_info"]), (
                        path, index, sym_index, "st_info",
                    )
                    assert plain(sa["st_other"]) == plain(sb["st_other"]), (
                        path, index, sym_index, "st_other",
                    )
            if a["sh_type"] in ("SHT_REL", "SHT_RELA"):
                assert a.is_RELA() == b.is_RELA()
                assert a.num_relocations() == b.num_relocations()
                for rel_index, (ra, rb) in enumerate(
                    zip(a.iter_relocations(), b.iter_relocations())
                ):
                    for field in ("r_offset", "r_info", "r_info_sym", "r_info_type"):
                        assert ra[field] == rb[field], (
                            path, index, rel_index, field, ra[field], rb[field],
                        )
                    if a.is_RELA():
                        assert ra["r_addend"] == rb["r_addend"], (
                            path, index, rel_index, "r_addend",
                        )

        old_segments = list(old.iter_segments())
        new_segments = list(new.iter_segments())
        assert len(old_segments) == len(new_segments), (path, "segment count")
        for index, (a, b) in enumerate(zip(old_segments, new_segments)):
            for field in (
                "p_type", "p_offset", "p_vaddr", "p_paddr",
                "p_filesz", "p_memsz", "p_flags", "p_align",
            ):
                assert a[field] == b[field], (
                    path, index, field, a[field], b[field],
                )
            assert a.data() == b.data(), (path, index, "segment data")


paths = []
seen = set()
for subdir in ("system/lib", "system/lib/hw"):
    root = os.path.join(sysroot, subdir)
    if not os.path.isdir(root):
        continue
    for directory, _, names in os.walk(root):
        for name in names:
            path = os.path.join(directory, name)
            real = os.path.realpath(path)
            if real in seen:
                continue
            seen.add(real)
            try:
                with open(path, "rb") as fp:
                    if fp.read(4) != b"\x7fELF":
                        continue
            except OSError:
                continue
            paths.append(path)
paths.sort()
assert paths, "no ELF files found under %s/system/lib" % sysroot
for path in paths:
    check_file(path)
print("PASS %d ELF files match pyelftools" % len(paths))
PY
