# SPDX-License-Identifier: Apache-2.0
#
# Build side of mtk-oss. Modules are defined for every MediaTek board this tree knows and are
# installed only when the device lists them, which mtk-oss.mk does from MTKOSS_COMPONENTS.
# The kernel line can be chosen in BoardConfig.mk: MTKOSS_KERNEL_VERSION := 4.9. The default
# is the board platform's entry in platform/platforms.mk (MTKOSS_KERNEL_DEFAULT_<platform>),
# else 3.18.

MTKOSS_ROOT := $(call my-dir)
include $(MTKOSS_ROOT)/platform/platforms.mk

ifneq ($(MTKOSS_FAMILY),)
MTKOSS_KERNEL_VERSION ?= $(if $(MTKOSS_KERNEL_DEFAULT_$(TARGET_BOARD_PLATFORM)),$(MTKOSS_KERNEL_DEFAULT_$(TARGET_BOARD_PLATFORM)),3.18)
MTKOSS_PLATFORM_DIR := $(MTKOSS_ROOT)/platform/$(MTKOSS_FAMILY)-k$(MTKOSS_KERNEL_VERSION)
ifneq ($(wildcard $(MTKOSS_PLATFORM_DIR)),)
include $(MTKOSS_ROOT)/common/config/Android.mk
include $(MTKOSS_ROOT)/common/blob/Android.mk
# BoardConfig.mk may set MTKOSS_BUILD_COMPONENTS (usually the same list as MTKOSS_COMPONENTS).
# Then only those components define modules, so a device tree that still ships a stock prebuilt
# under the same module name does not collide. Unset means every component is defined.
ifneq ($(origin MTKOSS_BUILD_COMPONENTS),undefined)
MTKOSS_BUILD_MAKEFILES := $(wildcard $(foreach c,$(MTKOSS_BUILD_COMPONENTS),$(MTKOSS_ROOT)/components/$(c)/Android.mk))
else
MTKOSS_BUILD_MAKEFILES := $(wildcard $(MTKOSS_ROOT)/components/*/Android.mk)
endif
ifneq ($(strip $(MTKOSS_BUILD_MAKEFILES)),)
include $(MTKOSS_BUILD_MAKEFILES)
endif
else
$(warning mtk-oss: no platform/$(MTKOSS_FAMILY)-k$(MTKOSS_KERNEL_VERSION) yet, nothing built)
endif
endif
