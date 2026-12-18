# SPDX-License-Identifier: Apache-2.0
LOCAL_PATH := $(call my-dir)
SENSORS_ROOT := $(LOCAL_PATH)/../..
SENSORS_GEN_DIR := $(TARGET_OUT_INTERMEDIATES)/sensors
SENSORS_C_INCLUDES := \
    $(MTKOSS_PLATFORM_DIR) \
    $(SENSORS_GEN_DIR) \
    $(SENSORS_ROOT)/common/config

# The sensor_t list lives only in the phone's stock module; generate it from
# the file the device names in BoardConfig.mk (or from MTKOSS_SYSROOT).
SENSORS_STOCK ?= $(MTKOSS_sensors_STOCK_MODULE)
ifeq ($(strip $(SENSORS_STOCK)),)
ifneq ($(strip $(MTKOSS_SYSROOT)),)
SENSORS_STOCK := $(MTKOSS_SYSROOT)/system/lib/hw/sensors.$(TARGET_BOARD_PLATFORM).so
endif
endif
# Without a stock module to read the list from, the HAL is not defined; a device that lists
# the component then fails with a clear missing-module error instead of every other build.
ifneq ($(wildcard $(SENSORS_STOCK)),)
SENSORS_GEN_ERR := $(shell mkdir -p $(SENSORS_GEN_DIR) && python3 $(SENSORS_ROOT)/tools/sensors-extract.py \
    --module "$(SENSORS_STOCK)" --out-dir $(SENSORS_GEN_DIR) 2>&1 >/dev/null)
ifneq ($(strip $(SENSORS_GEN_ERR)),)
$(error sensors-extract.py failed: $(SENSORS_GEN_ERR))
endif

include $(CLEAR_VARS)
LOCAL_MODULE := sensors.$(TARGET_BOARD_PLATFORM)
LOCAL_MODULE_RELATIVE_PATH := hw
LOCAL_MODULE_TAGS := optional
LOCAL_SRC_FILES := sensors.c
LOCAL_C_INCLUDES := $(SENSORS_C_INCLUDES)
LOCAL_STATIC_LIBRARIES := libmtkoss_config
LOCAL_SHARED_LIBRARIES := liblog
LOCAL_CFLAGS := -std=c11 -Wall -Werror
include $(BUILD_SHARED_LIBRARY)
endif
