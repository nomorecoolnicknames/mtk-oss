# SPDX-License-Identifier: Apache-2.0
LOCAL_PATH := $(call my-dir)
STUBS_ROOT := $(LOCAL_PATH)/../..

include $(CLEAR_VARS)
LOCAL_MULTILIB := 32
LOCAL_MODULE := libaed
LOCAL_MODULE_TAGS := optional
LOCAL_VENDOR_MODULE := true
LOCAL_SRC_FILES := libaed/aed.c
LOCAL_C_INCLUDES := $(MTKOSS_PLATFORM_DIR) $(STUBS_ROOT)/common/config
LOCAL_STATIC_LIBRARIES := libmtkoss_config
LOCAL_CFLAGS := -std=c11 -Wall -Werror
include $(BUILD_SHARED_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MULTILIB := 32
LOCAL_MODULE := libmrdump
LOCAL_MODULE_TAGS := optional
LOCAL_VENDOR_MODULE := true
LOCAL_SRC_FILES := libmrdump/mrdump.c
LOCAL_C_INCLUDES := $(MTKOSS_PLATFORM_DIR)
LOCAL_CFLAGS := -std=c11 -Wall -Werror
include $(BUILD_SHARED_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MULTILIB := 32
LOCAL_MODULE := libperfservicenative
LOCAL_MODULE_TAGS := optional
LOCAL_VENDOR_MODULE := true
LOCAL_SRC_FILES := perfservicenative/perfservicenative.c
LOCAL_C_INCLUDES := $(MTKOSS_PLATFORM_DIR)
LOCAL_CFLAGS := -std=c11 -Wall -Werror
include $(BUILD_SHARED_LIBRARY)
