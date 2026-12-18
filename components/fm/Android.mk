# SPDX-License-Identifier: Apache-2.0
LOCAL_PATH := $(call my-dir)

FM_ROOT := $(patsubst %/,%,$(dir $(patsubst %/,%,$(dir $(LOCAL_PATH)))))
FM_GEN_DIR := $(TARGET_OUT_INTERMEDIATES)/MTKOSS/fm

# The combo-chip property table and the de-sense channel table exist only in
# the phone's stock libfmcust.so. Generate them at build time from the file
# named in BoardConfig.mk as MTKOSS_fm_STOCK_LIB (or MTKOSS_SYSROOT); the
# generated header is never committed.
FM_STOCK_LIB := $(strip $(MTKOSS_fm_STOCK_LIB))
ifeq ($(FM_STOCK_LIB),)
ifneq ($(strip $(MTKOSS_SYSROOT)),)
FM_STOCK_LIB := $(MTKOSS_SYSROOT)/system/lib/libfmcust.so
endif
endif

ifneq ($(strip $(FM_STOCK_LIB)),)
ifneq ($(wildcard $(FM_STOCK_LIB)),)
FM_GEN_ERR := $(shell mkdir -p $(FM_GEN_DIR) && python3 $(FM_ROOT)/tools/fm-extract.py \
    --stock-lib "$(FM_STOCK_LIB)" --out-dir $(FM_GEN_DIR) 2>&1 >/dev/null)
ifneq ($(strip $(FM_GEN_ERR)),)
$(error fm-extract.py failed: $(FM_GEN_ERR))
endif
endif

include $(CLEAR_VARS)
LOCAL_MODULE := libfmcust
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := SHARED_LIBRARIES
LOCAL_MODULE_PATH := $(TARGET_OUT)/lib
LOCAL_MULTILIB := 32
LOCAL_SRC_FILES := src/fm_cust.c
LOCAL_C_INCLUDES := \
    $(LOCAL_PATH)/src \
    $(MTKOSS_PLATFORM_DIR) \
    $(FM_GEN_DIR) \
    $(FM_ROOT)/common/config
LOCAL_SHARED_LIBRARIES := libcutils liblog
LOCAL_STATIC_LIBRARIES := libmtkoss_config
LOCAL_CFLAGS := -std=c11 -Wall -Werror -Wno-unused-parameter
include $(BUILD_SHARED_LIBRARY)

# packages/apps/FMRadio/jni/fmr also defines libfmjni. Two modules with one
# name stop the build, so build this one only in trees without that app JNI.
ifeq ($(wildcard packages/apps/FMRadio/jni/fmr/Android.mk),)
include $(CLEAR_VARS)
LOCAL_MODULE := libfmjni
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := SHARED_LIBRARIES
LOCAL_MODULE_PATH := $(TARGET_OUT)/lib
LOCAL_MULTILIB := 32
LOCAL_SRC_FILES := \
    src/fm_core.cpp \
    src/common.cpp \
    src/fm_jni.cpp
LOCAL_C_INCLUDES := \
    $(LOCAL_PATH)/src \
    $(MTKOSS_PLATFORM_DIR) \
    $(JNI_H_INCLUDE)
LOCAL_SHARED_LIBRARIES := liblog libdl
LOCAL_CFLAGS := \
    -Wall \
    -Werror \
    -Wno-unused-parameter \
    -Wno-unused-variable \
    -Wno-unused-function \
    -fno-exceptions \
    -fno-rtti
include $(BUILD_SHARED_LIBRARY)
endif
endif
