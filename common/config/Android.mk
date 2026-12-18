LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)
LOCAL_MODULE := libmtkoss_config
LOCAL_MODULE_TAGS := optional
LOCAL_SRC_FILES := mtkoss_config.c
LOCAL_EXPORT_C_INCLUDE_DIRS := $(LOCAL_PATH)
LOCAL_CFLAGS := -Wall -Werror
include $(BUILD_STATIC_LIBRARY)
