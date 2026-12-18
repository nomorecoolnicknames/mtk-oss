# SPDX-License-Identifier: Apache-2.0
# Read by mtk-oss.mk: what the device removes when it lists this component.
# There is no daemon to install; mtkoss_thermal is an empty phony package.
MTKOSS_thermal_PACKAGES := mtkoss_thermal
MTKOSS_thermal_REPLACES := bin/thermal bin/thermald bin/thermal_manager
MTKOSS_thermal_REQUIRES :=
