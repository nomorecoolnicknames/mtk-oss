#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Proof for tools/mtkoss_thumb.py:
#   1. run the four disassembling generators (fm, gps, graphics, media) twice
#      on the stock files, once from the last capstone revision in git history
#      and once from the current tree, and compare every generated file byte
#      for byte;
#   2. decode every instruction of the functions the generators read with
#      capstone and with mtkoss_thumb and compare mnemonic, operands and
#      length for every encoding the decoder supports; for fm, media and
#      graphics every instruction in the read stream must be supported.
# capstone is needed here for the comparison only.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)

if [ -z "${MTKOSS_SYSROOT:-}" ]; then
    echo "thumb_compat: set MTKOSS_SYSROOT to a copy of the phone root" >&2
    exit 2
fi
sysroot=$MTKOSS_SYSROOT
[ -d "$sysroot/system/lib" ] || {
    echo "thumb_compat: $sysroot/system/lib not found" >&2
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
    echo "thumb_compat: cannot determine MTKOSS_PLATFORM" >&2
    exit 2
}

# The commit just before tools/mtkoss_thumb.py was added has the last
# capstone-importing versions of the four generators.  MTKOSS_THUMB_BASELINE
# can override it.
baseline=${MTKOSS_THUMB_BASELINE:-}
if [ -z "$baseline" ]; then
    added=$(git -C "$repo" log --format=%H --diff-filter=A -- tools/mtkoss_thumb.py | tail -n 1 || true)
    if [ -n "$added" ]; then
        baseline=$(git -C "$repo" rev-parse "$added^" 2>/dev/null || true)
    fi
fi
if [ -z "$baseline" ]; then
    echo "thumb_compat: cannot find the pre-mtkoss_thumb commit; set MTKOSS_THUMB_BASELINE" >&2
    exit 2
fi

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/old" "$tmp/logs/old" "$tmp/logs/new" "$tmp/old-out" "$tmp/new-out"

generators="fm-extract.py gps-extract.py graphics-aux-table.py media-extract.py"
for name in $generators; do
    git -C "$repo" show "$baseline:tools/$name" > "$tmp/old/$name"
done
if git -C "$repo" show "$baseline:tools/mtkoss_elf.py" > "$tmp/old/mtkoss_elf.py" 2>/dev/null; then
    :
else
    cp "$repo/tools/mtkoss_elf.py" "$tmp/old/mtkoss_elf.py"
fi

run_generator() { # side name command...
    local side=$1 name=$2
    shift 2
    if ! "$@" >"$tmp/logs/$side/$name.out" 2>"$tmp/logs/$side/$name.err"; then
        echo "thumb_compat: $side $name failed" >&2
        cat "$tmp/logs/$side/$name.err" >&2
        return 1
    fi
}

run_all() { # side toolsdir outdir
    local side=$1 tools=$2 out=$3
    mkdir -p "$out"/{fm,gps,graphics,media}

    run_generator "$side" fm python3 "$tools/fm-extract.py" \
        --stock-lib "$sysroot/system/lib/libfmcust.so" --out-dir "$out/fm"
    run_generator "$side" gps python3 "$tools/gps-extract.py" \
        --stock-module "$sysroot/system/lib/hw/gps.$platform.so" --out-dir "$out/gps"
    if ! python3 "$tools/graphics-aux-table.py" \
        "$sysroot/system/lib/libgpu_aux.so" \
        0x32315659 0x14 0x23 0x5 0x22 0x100 0x10f null \
        > "$out/graphics/aux_table.txt" 2>"$tmp/logs/$side/graphics.err"; then
        echo "thumb_compat: $side graphics-aux-table.py failed" >&2
        cat "$tmp/logs/$side/graphics.err" >&2
        return 1
    fi
    run_generator "$side" media python3 "$tools/media-extract.py" \
        --stock-lib "$sysroot/system/lib/libbwc.so" --out-dir "$out/media"
}

echo "== generators: capstone ($baseline) vs mtkoss_thumb"
run_all old "$tmp/old" "$tmp/old-out"
run_all new "$repo/tools" "$tmp/new-out"
if diff -r "$tmp/old-out" "$tmp/new-out" >"$tmp/generators.diff"; then
    echo "PASS all generated files are identical"
else
    cat "$tmp/generators.diff" >&2
    exit 1
fi

echo "== decoder: mtkoss_thumb vs capstone on stock functions"
python3 - "$repo" "$sysroot" "$platform" <<'PY'
import os
import struct
import sys

repo, sysroot, platform = sys.argv[1], sys.argv[2], sys.argv[3]
sys.path.insert(0, os.path.join(repo, "tools"))
import mtkoss_elf
import mtkoss_thumb
from capstone import CS_ARCH_ARM, CS_MODE_THUMB, Cs
from capstone.arm import (
    ARM_OP_IMM as CAP_IMM,
    ARM_OP_MEM as CAP_MEM,
    ARM_OP_REG as CAP_REG,
)

stream_md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
stream_md.skipdata = True
fresh_md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
fresh_md.detail = True


def read_segment(fp, elf, addr, size):
    for seg in elf.iter_segments():
        if seg["p_type"] != "PT_LOAD" or seg["p_filesz"] == 0:
            continue
        start = seg["p_vaddr"]
        if start <= addr and addr + size <= start + seg["p_filesz"]:
            fp.seek(seg["p_offset"] + addr - start)
            data = fp.read(size)
            if len(data) == size:
                return data
    raise AssertionError("address 0x%x is not file-backed" % addr)


def compare_operands(path, ours, cap):
    if len(ours.operands) != len(cap.operands):
        raise AssertionError(
            "%s 0x%x %s: operand count %d != %d"
            % (path, ours.address, ours.mnemonic, len(ours.operands), len(cap.operands))
        )
    for ours_op, cap_op in zip(ours.operands, cap.operands):
        if ours_op.type == mtkoss_thumb.ARM_OP_REG and cap_op.type == CAP_REG:
            got = mtkoss_thumb._REG_NAMES[ours_op.reg]
            want = fresh_md.reg_name(cap_op.reg)
            if got != want:
                raise AssertionError(
                    "%s 0x%x %s: register %s != %s"
                    % (path, ours.address, ours.mnemonic, got, want)
                )
        elif ours_op.type == mtkoss_thumb.ARM_OP_IMM and cap_op.type == CAP_IMM:
            if ours_op.imm != cap_op.imm:
                raise AssertionError(
                    "%s 0x%x %s: immediate %s != %s"
                    % (path, ours.address, ours.mnemonic, ours_op.imm, cap_op.imm)
                )
        elif ours_op.type == mtkoss_thumb.ARM_OP_MEM and cap_op.type == CAP_MEM:
            got = (
                mtkoss_thumb._REG_NAMES[ours_op.mem.base],
                mtkoss_thumb._REG_NAMES[ours_op.mem.index]
                if ours_op.mem.index is not None else None,
                ours_op.mem.disp,
            )
            want = (
                fresh_md.reg_name(cap_op.mem.base) if cap_op.mem.base else None,
                fresh_md.reg_name(cap_op.mem.index) if cap_op.mem.index else None,
                cap_op.mem.disp,
            )
            if got != want:
                raise AssertionError(
                    "%s 0x%x %s: memory %r != %r"
                    % (path, ours.address, ours.mnemonic, got, want)
                )
        else:
            raise AssertionError(
                "%s 0x%x %s: operand type %d != %d"
                % (path, ours.address, ours.mnemonic, ours_op.type, cap_op.type)
            )


def check_instructions(path, insns, require_all):
    supported = 0
    for stream_insn in insns:
        if stream_insn.mnemonic == ".byte":
            continue
        try:
            fresh = list(fresh_md.disasm(stream_insn.bytes, stream_insn.address, 1))
        except Exception:
            fresh = []
        if not fresh:
            continue
        cap = fresh[0]
        try:
            ours = list(
                mtkoss_thumb.ThumbDecoder().disasm(
                    stream_insn.bytes, stream_insn.address, 1
                )
            )
        except mtkoss_thumb.UnsupportedInstruction:
            if require_all:
                raise AssertionError(
                    "%s 0x%x: unsupported instruction %s %r (bytes %s)"
                    % (path, stream_insn.address, cap.mnemonic, cap.op_str,
                       stream_insn.bytes.hex())
                )
            continue
        if not ours:
            if require_all:
                raise AssertionError("%s 0x%x: no instruction" % (path, stream_insn.address))
            continue
        insn = ours[0]
        supported += 1
        if (insn.size, insn.mnemonic, insn.op_str) != (
            cap.size, cap.mnemonic, cap.op_str
        ):
            raise AssertionError(
                "%s 0x%x: got %d %s %r, capstone %d %s %r"
                % (path, stream_insn.address, insn.size, insn.mnemonic,
                   insn.op_str, cap.size, cap.mnemonic, cap.op_str)
            )
        compare_operands(path, insn, cap)
    return supported


def open_elf(path):
    fp = open(path, "rb")
    return fp, mtkoss_elf.ELFFile(fp)


checks = []
fm_path = os.path.join(sysroot, "system/lib/libfmcust.so")
fp, elf = open_elf(fm_path)
sym = None
for candidate in elf.get_section_by_name(".dynsym").iter_symbols():
    if candidate.name == "CUST_get_cfg":
        sym = candidate
        break
assert sym is not None, "CUST_get_cfg not found"
addr = sym["st_value"] & ~1
code = read_segment(fp, elf, addr, sym["st_size"])
used = []
for insn in fresh_md.disasm(code, addr):
    used.append(insn)
    if insn.mnemonic == "pop" and "pc" in insn.op_str:
        break
fp.close()
checks.append(("fm CUST_get_cfg", fm_path, used, True))

media_path = os.path.join(sysroot, "system/lib/libbwc.so")
fp, elf = open_elf(media_path)
init_array = elf.get_section_by_name(".init_array")
data = init_array.data()
for offset in range(0, len(data), 4):
    addr = struct.unpack_from("<I", data, offset)[0] & ~1
    code = read_segment(fp, elf, addr, 0x1000)
    used = []
    for insn in fresh_md.disasm(code, addr):
        used.append(insn)
        if insn.mnemonic.startswith("pop") and "pc" in insn.op_str:
            break
        if insn.mnemonic in ("bx", "bx.w") and "lr" in insn.op_str:
            break
        if insn.mnemonic in ("b", "b.w"):
            break
    checks.append(("media init 0x%x" % addr, media_path, used, True))
fp.close()

graphics_path = os.path.join(sysroot, "system/lib/libgpu_aux.so")
fp, elf = open_elf(graphics_path)
sym = None
for candidate in elf.get_section_by_name(".dynsym").iter_symbols():
    if candidate.name == "GuiExtAuxIsSupportFormat":
        sym = candidate
        break
assert sym is not None, "GuiExtAuxIsSupportFormat not found"
addr = sym["st_value"] & ~1
code = read_segment(fp, elf, addr, sym["st_size"])
used = list(fresh_md.disasm(code, addr))
fp.close()
checks.append(("graphics GuiExtAuxIsSupportFormat", graphics_path, used, True))

gps_path = os.path.join(sysroot, "system/lib/hw/gps.%s.so" % platform)
fp, elf = open_elf(gps_path)
text = elf.get_section_by_name(".text")
used = list(stream_md.disasm(text.data(), text["sh_addr"]))
fp.close()
checks.append(("gps .text", gps_path, used, False))

total = 0
for name, path, insns, require_all in checks:
    count = check_instructions(path, insns, require_all)
    assert require_all or count > 1000, (name, count)
    total += count
    print("PASS %s: %d instructions match capstone" % (name, count))
print("PASS %d instructions across the stock functions" % total)
PY
