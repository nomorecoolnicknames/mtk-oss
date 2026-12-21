# SPDX-License-Identifier: Apache-2.0
# Read by mtk-oss.mk: what the device removes when it lists this component.
# There is no binary to install; mtkoss_misc is an empty phony package plus
# the init.mtkoss.sn.rc fragment (the no-binary replacement for bin/sn), and
# the REPLACES list is the set of stock files with no reference anywhere else
# in the image.  NOTES.md gives the per-file evidence, SPEC.md the checks,
# tests/run.sh re-runs them.  Files whose removal needs a precondition (an rc
# block dropped, another component enabled) are deliberately NOT listed here;
# they are documented in NOTES.md instead.  bin/sn is such a conditional
# delete: the device tree must drop its `service sn` block in the same change
# (NOTES.md "bin/sn").
MTKOSS_misc_PACKAGES := mtkoss_misc init.mtkoss.sn.rc
MTKOSS_misc_REPLACES := \
    lib/librpcril.so \
    lib/librpc.so \
    lib/libwapi.so \
    lib/libradio.so \
    lib/libradioservice.so \
    bin/downloader \
    bin/rtt \
    xbin/bwrite \
    bin/resize_ext4
MTKOSS_misc_REQUIRES :=
