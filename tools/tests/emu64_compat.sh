#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Proof for the 64-bit emulation chain (tools/emu/run64, armcc64, crt64.sh):
#   1. crt64.sh builds the four AArch64 crt objects from the tree's bionic;
#   2. armcc64 links an executable and a shared library against the sysroot's
#      own lib64, and run64 runs them (exit status and dlopen result checked);
#   3. if the sysroot ships an ELF64 binary, run64 loads it: its interpreter
#      and libc come from the sysroot and it reaches its first syscalls.
# Needs MTKOSS_TREE and MTKOSS_SYSROOT (source tools/emu/env.sh).
set -eu

here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
: "${MTKOSS_TREE:?source tools/emu/env.sh first}"
: "${MTKOSS_SYSROOT:?source tools/emu/env.sh first}"

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# 1. crt objects
if [ -n "${MTKOSS_CRT_DIR64:-}" ]; then
    crtdir=$MTKOSS_CRT_DIR64
else
    crtdir=$work/crt64
    "$repo/tools/emu/crt64.sh" "$crtdir" >/dev/null
fi
for o in crtbegin_so crtend_so crtbegin_dynamic crtend_android; do
    [ -f "$crtdir/$o.o" ] || { echo "FAIL: $crtdir/$o.o missing"; exit 1; }
done
echo "PASS crt64 objects"

export MTKOSS_CRT_DIR64=$crtdir
ARMCC64=$repo/tools/emu/armcc64
RUN64=$repo/tools/emu/run64

# armcc64 links against the sysroot's own lib64; a 32-bit-only sysroot (the
# CT07 tree, say) has none, and there is nothing 64-bit to prove against it.
if [ ! -e "$MTKOSS_SYSROOT/system/lib64/libc.so" ]; then
    echo "SKIP: $MTKOSS_SYSROOT has no system/lib64 (32-bit-only sysroot)"
    echo "emu64_compat: crt64 proof passed, link/run proofs skipped"
    exit 0
fi

# 2. compile and run, both link kinds
cat > "$work/hello64.c" <<'EOF'
#include <stdio.h>
#include <unistd.h>
int main() { printf("hello64 pid=%d\n", getpid()); return 42; }
EOF
"$ARMCC64" "$work/hello64.c" -o "$work/hello64"
out=$("$RUN64" "$work/hello64") && rc=0 || rc=$?
[ "$rc" = 42 ] || { echo "FAIL: hello64 exit $rc, want 42"; exit 1; }
case $out in hello64\ pid=*) ;; *) echo "FAIL: hello64 printed '$out'"; exit 1;; esac
echo "PASS armcc64/run64 executable"

cat > "$work/liba.c" <<'EOF'
int answer(void) { return 42; }
EOF
"$ARMCC64" --so "$work/liba.c" -o "$work/liba.so"
cat > "$work/dl.c" <<'EOF'
#include <stdio.h>
#include <dlfcn.h>
int main() {
    void *h = dlopen("liba.so", RTLD_NOW);
    if (!h) { printf("dlopen failed\n"); return 1; }
    int (*f)(void) = dlsym(h, "answer");
    printf("answer=%d\n", f());
    return 0;
}
EOF
"$ARMCC64" "$work/dl.c" -o "$work/dl" -ldl
out=$(cd "$work" && "$RUN64" -E LD_LIBRARY_PATH=.:/system/lib64 ./dl)
[ "$out" = "answer=42" ] || { echo "FAIL: dlopen run printed '$out'"; exit 1; }
echo "PASS armcc64/run64 shared library"

# 3. a stock ELF64 binary loads and runs under run64
# EI_CLASS is byte 4 of the ELF header; 2 means ELFCLASS64.
is64() { [ "$(head -c 5 "$1" | tail -c 1 | od -An -tu1 | tr -d ' ')" = 2 ]; }
stock=$(for f in "$MTKOSS_SYSROOT"/system/bin/*; do
            [ -f "$f" ] || continue
            if is64 "$f"; then echo "$f"; break; fi
        done)
if [ -n "$stock" ]; then
    if timeout 5 "$RUN64" -strace "$stock" >"$work/stock.out" 2>"$work/stock.trace"; then :; fi
    if grep -qE '^[0-9]+ [a-z0-9_]+\(' "$work/stock.trace"; then
        echo "PASS run64 loads stock ELF64 $(basename "$stock")"
    else
        echo "FAIL: run64 did not get $stock past its loader"
        exit 1
    fi
else
    echo "SKIP: no ELF64 binary under system/bin"
fi
echo "emu64_compat: all proofs passed"
