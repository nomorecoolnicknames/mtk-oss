# SPDX-License-Identifier: Apache-2.0
# Read by mtk-oss.mk: what the device installs when it lists this component.
MTKOSS_lights_PACKAGES := lights.$(MTKOSS_PLATFORM)
MTKOSS_lights_REPLACES := lib/hw/lights.$(MTKOSS_PLATFORM).so
MTKOSS_lights_REQUIRES :=
