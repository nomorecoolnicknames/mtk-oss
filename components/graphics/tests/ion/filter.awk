# SPDX-License-Identifier: Apache-2.0
# filter.awk - what the two sides of t7 may differ in.
#
# Exactly one thing: the libraries' own log output. The stock libion_mtk.so and
# the libion.so it delegates to call __android_log_print on every failed ioctl
# ("ioctl %x failed with code %d: %s", tag "ion"; "ion_custom_ioctl %x failed
# with code %d: %s"; "ion_mmap failed ..."; and so on - see .rodata of both).
# The replacement does not reproduce those messages, so the emulator's stub of
# __android_log_print writes them for one side only.
#
# Everything else is kept, including every ioctl with its argument bytes, every
# open/close/mmap, and every return value. A message on logcat is not an answer
# to a caller; a wrong return value is, and no line is dropped for one.

/^log / { skip = 1; next }
skip && /^  / { next }
{ skip = 0 }

length($0) == 0 { next }

{ print }
