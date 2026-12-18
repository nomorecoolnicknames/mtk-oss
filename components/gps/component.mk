# SPDX-License-Identifier: Apache-2.0
# Read by mtk-oss.mk: what the device installs when it lists this component.
MTKOSS_gps_PACKAGES := gps.$(MTKOSS_PLATFORM)
MTKOSS_gps_REPLACES := lib/hw/gps.$(MTKOSS_PLATFORM).so
MTKOSS_gps_REQUIRES :=
