# SPDX-License-Identifier: Apache-2.0
# Meizu M5c (MT6737M, kernel 4.9) values for the NVRAM component.
#
# What is here and where it comes from:
#
#   nvram.conf           no overrides: every key takes the mt6735-k4.9
#                        platform default (platform/mt6735-k4.9/
#                        nvram_platform.h). ro.hardware is "mt6735"
#                        (CONFIG_MTK_PLATFORM, m5c_defconfig:1284), the
#                        sensor nodes are /dev/gsensor (mc3410-new) and
#                        /dev/als_ps (stk3x1x); the platform default lists
#                        exactly those, so nothing is overridden.
#
#   fixtures/testworld.env   partition numbers from the measured M5c map
#                        (nvram p2, misc/para p6, proinfo p1, nvdata p19).
#                        Partition SIZES of proinfo/nvram/nvdata are
#                        UNKNOWN (no /proc/partitions capture in the
#                        material); the sizes there are placeholders, see
#                        the file's comments for what would settle them.
#
#   fixtures/fstab.mt6735    the phone's own fstab mount layout with the
#                        by-name paths written as mmcblk0pN nodes (the test
#                        world has no ueventd).
#
# The stock counterparts this device ships (Nougat): libnvram.so,
# libcustom_nvram.so, libnvramagentclient.so, nvram_daemon (a oneshot that
# restores from /nvdata). There is no nvram_agent_binder and no rc service
# publishing NvRAMAgentService, so the binder-agent test has no stock
# counterpart here and is skipped.
