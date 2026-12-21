# SPDX-License-Identifier: Apache-2.0
#
# TARGET_BOARD_PLATFORM -> platform family. A family shares one vendor kernel driver tree, so
# its members share the kernel ABI in platform/<family>-k<kernel version>/.
# To add a SoC: list it under its family, or add a family and its platform directory.

MTKOSS_FAMILIES := mt6735 mt6757
MTKOSS_FAMILY_mt6735 := mt6735 mt6735m mt6737 mt6737m mt6737t
# MT6757 (Helio P25): Meizu Pro 7s (mt6757, MT6757CD). Kernel line 4.4.
MTKOSS_FAMILY_mt6757 := mt6757 mt6757cd

MTKOSS_FAMILY := $(firstword $(foreach f,$(MTKOSS_FAMILIES), \
    $(if $(filter $(TARGET_BOARD_PLATFORM),$(MTKOSS_FAMILY_$(f))),$(f))))

# Kernel lines this tree has a platform directory for, per family:
# platform/<family>-k<line>/. Android.mk picks the directory from MTKOSS_KERNEL_VERSION.
MTKOSS_KERNEL_LINES_mt6735 := 3.18 4.9
MTKOSS_KERNEL_LINES_mt6757 := 4.4

# Default kernel line per board platform, for boards whose kernel line is fixed (the Meizu
# M5c is the only mt6737m board here and runs the vendor 4.9 kernel). BoardConfig.mk
# overrides with MTKOSS_KERNEL_VERSION; a platform with no entry defaults to 3.18.
MTKOSS_KERNEL_DEFAULT_mt6737m := 4.9
MTKOSS_KERNEL_DEFAULT_mt6757 := 4.4
MTKOSS_KERNEL_DEFAULT_mt6757cd := 4.4
