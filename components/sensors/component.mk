# SPDX-License-Identifier: Apache-2.0
# Read by mtk-oss.mk: what the device installs when it lists this component.
MTKOSS_sensors_PACKAGES := sensors.$(MTKOSS_PLATFORM)
MTKOSS_sensors_REPLACES := lib/hw/sensors.$(MTKOSS_PLATFORM).so
MTKOSS_sensors_REQUIRES :=
