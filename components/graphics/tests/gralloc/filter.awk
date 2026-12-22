# SPDX-License-Identifier: Apache-2.0
# filter.awk - drop documented differences before comparing two runs.
# hwget=1 drops the attributes and ioctls the stock cannot reach without
# hw_get_module (SPEC.md §11); hwget=0 compares all of them.
# Also drops module log lines, blank lines, the NULL-handle child lines
# (SPEC.md §10.1) and the stock's one len=0 allocation (SPEC.md §11).

/^log / { skip = 1; next }
skip && /^  / { next }
{ skip = 0 }

length($0) == 0 { next }

# hwget=1 is for a run that leaves hw_get_module("gralloc") unanswered.
hwget && /  Q attr=100 / { next }
hwget && /  Q attr=101 / { next }
# perform(104) is the same class: without hw_get_module the stock answers -7
# before the ioctl; with it both sides compare all lines.
hwget && /  P attr=104 / { next }
# The same class at the syscall layer: MULTIMEDIA custom ioctls and their
# indented failure explanations.
hwget && /CUSTOM MM cmd=/ { dropmm = 1; next }
hwget && dropmm && /^  / { next }
{ dropmm = 0 }
# How often hw_get_module is called is internal; its effects are compared.
/^hw_get_module/ { next }

# NULL handle: stock dies, replacement returns -EINVAL (SPEC.md §10.1).
/NULL ret=/ { next }
/NULL child status=/ { next }
# Crash reports of that same class. The text depends on the guest bionic and
# qemu versions, not on the module under test: Android 6 bionic prints
# "libc: Fatal signal 11" and fails to spawn the debuggerd dispatch thread;
# Android 7.1 bionic prints its own fatal line and fails to connect to
# debuggerd; qemu 10 prints an internal SIGSEGV line when the guest dies.
# The class itself (stock child killed by signal 11, replacement -EINVAL) is
# visible in the unfiltered out logs.
/^libc: Fatal signal 11/ { next }
/^libc: failed to spawn debuggerd/ { next }
/^libc: Unable to open connection to debuggerd/ { next }
/^qemu-arm: QEMU internal SIGSEGV/ { next }
/^qemu-aarch64: QEMU internal SIGSEGV/ { next }
# The stock's one len=0 allocation for repeated 480x480 YV12 (SPEC.md §11).
/^ioctl ion ALLOC len=0 / { drop2 = 1; next }
drop2 && /^  / { drop2 = 0; next }
{ drop2 = 0 }

{ print }
