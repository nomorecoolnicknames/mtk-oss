# SPDX-License-Identifier: Apache-2.0
# MediaTek MT6735/MT6737 GPS HAL.
LOCAL_PATH := $(call my-dir)

GPS_ROOT := $(patsubst %/,%,$(dir $(patsubst %/,%,$(dir $(LOCAL_PATH)))))
GPS_GEN_DIR := $(TARGET_OUT_INTERMEDIATES)/MTKOSS/gps

# The known combo-chip id table exists only in the phone's stock GPS HAL.
# Generate it from the file named in BoardConfig.mk as
# MTKOSS_gps_STOCK_MODULE (or MTKOSS_SYSROOT); the generated header is never
# committed. Without a stock input the module is skipped quietly.
GPS_STOCK ?= $(strip $(MTKOSS_gps_STOCK_MODULE))
ifeq ($(strip $(GPS_STOCK)),)
ifneq ($(strip $(MTKOSS_SYSROOT)),)
GPS_STOCK := $(wildcard $(MTKOSS_SYSROOT)/system/lib/hw/gps.$(TARGET_BOARD_PLATFORM).so)
endif
endif

ifneq ($(strip $(GPS_STOCK)),)
GPS_STOCK := $(wildcard $(GPS_STOCK))
endif

ifneq ($(strip $(GPS_STOCK)),)
GPS_GEN_ERR := $(shell mkdir -p $(GPS_GEN_DIR) && python3 $(GPS_ROOT)/tools/gps-extract.py \
    --stock-module "$(GPS_STOCK)" --out-dir $(GPS_GEN_DIR) 2>&1 >/dev/null)
ifneq ($(strip $(GPS_GEN_ERR)),)
$(error gps-extract.py failed: $(GPS_GEN_ERR))
endif

include $(CLEAR_VARS)
LOCAL_MODULE := gps.$(TARGET_BOARD_PLATFORM)
LOCAL_MODULE_RELATIVE_PATH := hw
LOCAL_MODULE_TAGS := optional
LOCAL_SRC_FILES := \
    src/gps_hal.c \
    src/gps_config.c \
    src/proto.c \
    src/nmea.c
LOCAL_C_INCLUDES := \
    $(MTKOSS_PLATFORM_DIR) \
    $(GPS_GEN_DIR) \
    $(GPS_ROOT)/common/config
LOCAL_STATIC_LIBRARIES := libmtkoss_config
LOCAL_SHARED_LIBRARIES := libcutils liblog
LOCAL_CFLAGS := -std=c11 -Wall -Werror -Wno-unused-parameter
include $(BUILD_SHARED_LIBRARY)
endif
