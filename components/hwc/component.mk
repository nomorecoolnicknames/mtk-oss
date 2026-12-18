# SPDX-License-Identifier: Apache-2.0
# Read by mtk-oss.mk: what the device installs when it lists this component.
MTKOSS_hwc_PACKAGES := hwcomposer.$(MTKOSS_PLATFORM)
MTKOSS_hwc_REPLACES := lib/hw/hwcomposer.$(MTKOSS_PLATFORM).so
MTKOSS_hwc_REQUIRES :=
