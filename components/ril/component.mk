# SPDX-License-Identifier: Apache-2.0
# Read by mtk-oss.mk: what the device installs when it lists this component.
MTKOSS_ril_PACKAGES := mtk-ril

# ril_librilmtk_compat.c exports the five symbols the device tree's libril
# takes from the closed librilmtk.so (SPEC.md 13.2).  Dropping that library
# also needs the device-tree edits listed there (ril_shared_libs, the
# vendor/mediatek prebuilt list, the BoardConfig.mk shim line); set this only
# together with them, so blob lists that still copy librilmtk.so leave it out.
MTKOSS_ril_REPLACES := lib/mtk-ril.so
ifeq ($(MTKOSS_RIL_DROP_LIBRILMTK),1)
MTKOSS_ril_REPLACES += lib/librilmtk.so
endif

MTKOSS_ril_REQUIRES :=
