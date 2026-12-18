# SPDX-License-Identifier: Apache-2.0
#
# TARGET_BOARD_PLATFORM -> platform family. A family shares one vendor kernel driver tree, so
# its members share the kernel ABI in platform/<family>-k<kernel version>/.
# To add a SoC: list it under its family, or add a family and its platform directory.

MTKOSS_FAMILIES := mt6735
MTKOSS_FAMILY_mt6735 := mt6735 mt6735m mt6737 mt6737m mt6737t

MTKOSS_FAMILY := $(firstword $(foreach f,$(MTKOSS_FAMILIES), \
    $(if $(filter $(TARGET_BOARD_PLATFORM),$(MTKOSS_FAMILY_$(f))),$(f))))
