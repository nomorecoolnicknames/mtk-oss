# SPDX-License-Identifier: Apache-2.0
# Platform mt6757-k4.4 — MediaTek MT6757 (Helio P25) on the vendor 4.4 kernel line.
#
# Second platform of mtk-oss, added for the Meizu Pro 7s (mt6757 / MT6757CD,
# kernel 4.4). The first platform, mt6735-k3.18, serves the CT07; this
# directory gives the same header names with the MT6757 kernel ABI so the
# components compile unchanged.
#
# Citation trees, in order of trust:
#   1. the decompiled stock boot DTB (stock-boot-dtb.dts in the partition
#      dump) — what the phone actually booted;
#   2. the pristine kernel source drop (pro7s-kernel-4.4-base) — file:line
#      citations for driver behaviour;
#   3. the stock kernel binary (stock-boot-Image) — string/symbol evidence
#      only, marked as such.
# The LineageOS 20 kernel/meizu/pro7s tree is a SHARED WORKING TREE other
# streams modify (swarm2/* branches); it is not evidence. Where it disagrees
# with the pristine drop, the drop wins. Example found during this port: the
# working tree registers a "sub-backlight" led classdev that the pristine
# drop does not have; the stock kernel binary contains the string, so the
# node is real on the phone but its driver is not in the released source.
#
# Status per component (see docs/PORTING.md for how a platform is added):
#
#   Component     Stock counterpart (bitness)   State
#   -----------  -----------------------------  ------------------------------------------
#   lights        lights.mt6757.so (32)         ported: config keys + device conf +
#                                               fixtures; differential test passes;
#                                               no kernel ABI headers needed (pure
#                                               /sys/class/leds writes, node names are
#                                               run-time config)
#   sensors       sensors.mt6757.so (64 only)   not ported; stock is 64-bit, the
#                                               harness runs 32-bit — listed, not tested
#   gps           gps.mt6757.so + mnld (32)     not ported yet
#   nvram         libnvram.so, nvram_daemon (32) not ported yet
#   ccci          gsm0710muxd (32)              not ported yet (kernel: eccci, not ccci)
#   connectivity  wmt_loader (64 only)          not ported; 64-bit stock
#   gnss          mnld (32)                     not ported yet
#   media         libm4u.so, libbwc.so (32)     not ported yet (kernel: m4u/2.0)
#   graphics      gralloc, libged, libion (32)  not ported yet
#   hwc           hwcomposer.mt6757.so (32)     not ported yet
#   audio         audio.primary.mt6757.so (32)  not ported yet
#
# Headers are added component by component as each component is ported; a
# component whose header is missing here is simply not listed in the device's
# MTKOSS_BUILD_COMPONENTS, so the rest of the tree still builds.
#
# Bitness note: the Pro 7s ships both 32-bit (vendor/lib) and 64-bit
# (vendor/lib64) blobs. The mtk-oss test harness (tools/emu) runs 32-bit code
# only; per-component bitness of the stock counterpart is recorded in
# devices/meizu-pro7s/README.md.
