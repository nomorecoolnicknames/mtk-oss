# SPDX-License-Identifier: Apache-2.0
# MediaTek MT6735/MT6737 GNSS: the chip stream codec and the mnld daemon.
LOCAL_PATH := $(call my-dir)

GNSS_ROOT := $(patsubst %/,%,$(dir $(patsubst %/,%,$(dir $(LOCAL_PATH)))))
GNSS_INCLUDES := \
    $(LOCAL_PATH)/src \
    $(LOCAL_PATH)/src/mnld \
    $(MTKOSS_PLATFORM_DIR) \
    $(GNSS_ROOT)/common/config \
    $(GNSS_ROOT)/common/blob
GNSS_CFLAGS := -std=c11 -Wall -Werror -Wno-unused-parameter

# ---------------------------------------------------------------- libgnss_oss
# The wire codec, the ephemeris decoder, the PVT core and the fix, shared by the daemon
# and anything else that needs to speak the chip stream.
include $(CLEAR_VARS)
LOCAL_MODULE := libgnss_oss
LOCAL_MODULE_TAGS := optional
LOCAL_SRC_FILES := \
    src/chip_stream.c \
    src/ephemeris.c \
    src/pvt.c \
    src/gnss_fix.c
LOCAL_C_INCLUDES := $(GNSS_INCLUDES)
LOCAL_EXPORT_C_INCLUDE_DIRS := $(LOCAL_PATH)/src
LOCAL_CFLAGS := $(GNSS_CFLAGS)
include $(BUILD_STATIC_LIBRARY)

# ---------------------------------------------------------------- mnld
# The daemon itself: a drop-in for the stock /system/xbin/mnld, installed by
# components/gnss/component.mk when the device lists gnss in MTKOSS_COMPONENTS.
include $(CLEAR_VARS)
LOCAL_MODULE := mnld
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_PATH := $(TARGET_OUT)/xbin
LOCAL_SRC_FILES := \
    src/mnld/mnld_main.c \
    src/mnld/mnld_chip.c \
    src/mnld/mnld_frames.c \
    src/mnld/mnld_hal.c \
    src/mnld/mnld_nmea.c
LOCAL_C_INCLUDES := $(GNSS_INCLUDES)
LOCAL_STATIC_LIBRARIES := libgnss_oss libmtkoss_config libmtkoss_blob
LOCAL_SHARED_LIBRARIES := liblog libcutils
LOCAL_CFLAGS := $(GNSS_CFLAGS) -D_GNU_SOURCE
include $(BUILD_EXECUTABLE)

# ---------------------------------------------------------------- mnldcheck
# Test helper: prints the structure of a captured frame stream so the host-side
# test can compare it with the recorded one.
include $(CLEAR_VARS)
LOCAL_MODULE := mnldcheck
LOCAL_MODULE_TAGS := tests
LOCAL_SRC_FILES := tests/mnldcheck.c
LOCAL_C_INCLUDES := $(GNSS_INCLUDES)
LOCAL_STATIC_LIBRARIES := libgnss_oss libmtkoss_blob
LOCAL_CFLAGS := $(GNSS_CFLAGS)
include $(BUILD_EXECUTABLE)
