# SPDX-License-Identifier: Apache-2.0
# MediaTek MT6735/MT6737 media libraries: libm4u.so and libbwc.so.
LOCAL_PATH := $(call my-dir)

MEDIA_ROOT := $(patsubst %/,%,$(dir $(patsubst %/,%,$(dir $(LOCAL_PATH)))))
MEDIA_GEN_DIR := $(TARGET_OUT_INTERMEDIATES)/MTKOSS/media

# The BWC profile tables exist only in the phone's stock libbwc.so. Generate
# them from the file named in BoardConfig.mk as MTKOSS_media_STOCK_BWC_LIB
# (or MTKOSS_SYSROOT); without a stock file the modules are skipped.
MEDIA_STOCK_BWC := $(strip $(MTKOSS_media_STOCK_BWC_LIB))
ifeq ($(MEDIA_STOCK_BWC),)
ifneq ($(strip $(MTKOSS_SYSROOT)),)
MEDIA_STOCK_BWC := $(MTKOSS_SYSROOT)/system/lib/libbwc.so
ifeq ($(wildcard $(MEDIA_STOCK_BWC)),)
MEDIA_STOCK_BWC := $(MTKOSS_SYSROOT)/system/vendor/lib/libbwc.so
endif
endif
endif

ifneq ($(wildcard $(MEDIA_STOCK_BWC)),)
MEDIA_GEN_ERR := $(shell mkdir -p $(MEDIA_GEN_DIR) && python3 $(MEDIA_ROOT)/tools/media-extract.py \
    --stock-lib "$(MEDIA_STOCK_BWC)" --out-dir $(MEDIA_GEN_DIR) 2>&1 >/dev/null)
ifneq ($(strip $(MEDIA_GEN_ERR)),)
$(error media-extract.py failed: $(MEDIA_GEN_ERR))
endif

ifneq ($(wildcard $(MEDIA_GEN_DIR)/media_stock_generated.h),)
MEDIA_INCLUDES := \
    $(LOCAL_PATH)/src \
    $(MTKOSS_PLATFORM_DIR) \
    $(MEDIA_GEN_DIR) \
    $(MEDIA_ROOT)/common/config

# The users of these libraries are vendor libraries, 32-bit and 64-bit. With a
# separate vendor namespace (BOARD_VNDK_VERSION) they can only load them from
# /vendor; without one the libraries stay in /system, where the stock ones are.
ifneq ($(BOARD_VNDK_VERSION),)
MEDIA_VENDOR := true
MEDIA_CONFIG_LIB := libmtkoss_config_vendor
else
MEDIA_VENDOR := false
MEDIA_CONFIG_LIB := libmtkoss_config
endif

include $(CLEAR_VARS)
LOCAL_MODULE := libm4u
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := SHARED_LIBRARIES
LOCAL_VENDOR_MODULE := $(MEDIA_VENDOR)
LOCAL_MULTILIB := both
LOCAL_SRC_FILES := src/m4u.cpp
LOCAL_C_INCLUDES := $(MEDIA_INCLUDES)
LOCAL_SHARED_LIBRARIES := liblog libcutils
LOCAL_CFLAGS := -std=c++17 -Wall -Werror -Wno-unused-parameter
include $(BUILD_SHARED_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := libbwc
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := SHARED_LIBRARIES
LOCAL_VENDOR_MODULE := $(MEDIA_VENDOR)
LOCAL_MULTILIB := both
LOCAL_SRC_FILES := src/bwc.cpp
LOCAL_C_INCLUDES := $(MEDIA_INCLUDES)
LOCAL_STATIC_LIBRARIES := $(MEDIA_CONFIG_LIB)
LOCAL_SHARED_LIBRARIES := liblog
LOCAL_CFLAGS := -std=c++17 -Wall -Werror -Wno-unused-parameter
include $(BUILD_SHARED_LIBRARY)
endif
endif
