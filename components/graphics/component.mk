# SPDX-License-Identifier: Apache-2.0
# Read by mtk-oss.mk: what the device installs when it lists this component.
MTKOSS_graphics_PACKAGES := gralloc.$(MTKOSS_PLATFORM) memtrack.$(MTKOSS_PLATFORM) \
    libion_mtk libgralloc_extra libui_ext libged libgpu_aux
MTKOSS_graphics_REPLACES := lib/hw/gralloc.$(MTKOSS_PLATFORM).so \
    lib/hw/memtrack.$(MTKOSS_PLATFORM).so \
    lib/libion_mtk.so lib/libgralloc_extra.so lib/libui_ext.so \
    lib/libged.so lib/libgpu_aux.so
MTKOSS_graphics_REQUIRES :=
