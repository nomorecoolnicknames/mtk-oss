# SPDX-License-Identifier: Apache-2.0
LOCAL_PATH := $(call my-dir)

# Reads the run-time configuration (thermal.conf) with libmtkoss_config. It is
# built as a static library for tests and any future consumer; no daemon or
# library is installed in the image.
include $(CLEAR_VARS)
LOCAL_MODULE := libmtkoss_thermal_config
LOCAL_MODULE_TAGS := optional
LOCAL_SRC_FILES := thermal_config.c
LOCAL_C_INCLUDES := $(MTKOSS_PLATFORM_DIR)
LOCAL_EXPORT_C_INCLUDE_DIRS := $(LOCAL_PATH)
LOCAL_STATIC_LIBRARIES := libmtkoss_config
LOCAL_CFLAGS := -std=c11 -Wall -Werror
include $(BUILD_STATIC_LIBRARY)

# The component has no daemon or library to install: it removes the stock
# thermal, thermald and thermal_manager. The phony package lets a device list
# thermal in MTKOSS_COMPONENTS without putting a file in the image.
include $(CLEAR_VARS)
LOCAL_MODULE := mtkoss_thermal
LOCAL_MODULE_TAGS := optional
include $(BUILD_PHONY_PACKAGE)
