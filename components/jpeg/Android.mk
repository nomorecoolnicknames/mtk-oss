# SPDX-License-Identifier: Apache-2.0
# Open JPEG encoder/decoder for the MT6735/MT6737 family: the hardware encoder over
# /proc/mtk_jpeg, a stock-compatible wrapper exporting the same mangled symbols as
# libJpgEncPipe.so, and a software codec through the platform libjpeg. See SPEC.md and NOTES.md.
LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)
LOCAL_MODULE := libmtkoss_jpeg
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := SHARED_LIBRARIES
LOCAL_MODULE_PATH := $(TARGET_OUT)/lib
# The ABI it speaks is the 32-bit one: the wait block carries 4-byte pointers and the ioctl
# numbers are the 32-bit sizes.
LOCAL_MULTILIB := 32
LOCAL_SRC_FILES := src/jpeg.c src/swcodec.c src/stock_api.cpp
LOCAL_C_INCLUDES := $(LOCAL_PATH)/src $(MTKOSS_PLATFORM_DIR) \
    external/libjpeg-turbo
LOCAL_SHARED_LIBRARIES := libc libjpeg
LOCAL_CFLAGS := -std=c11 -Wall -Werror -Wno-unused-parameter
LOCAL_CPPFLAGS := -std=c++11 -Wall -Werror -Wno-unused-parameter
include $(BUILD_SHARED_LIBRARY)
