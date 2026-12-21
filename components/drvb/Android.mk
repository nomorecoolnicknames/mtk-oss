# SPDX-License-Identifier: Apache-2.0
# MediaTek MT6735/MT6737 DRVB driver-binding check: open replacement for
# the closed lib/libmtk_drvb.so.  See SPEC.md for the decoded algorithm.
LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)
LOCAL_MODULE := libmtk_drvb
LOCAL_MODULE_TAGS := optional
LOCAL_SRC_FILES := src/libmtk_drvb.c
LOCAL_CFLAGS := -std=c11 -Wall -Werror -Wno-unused-parameter
LOCAL_SHARED_LIBRARIES := liblog libcutils
include $(BUILD_SHARED_LIBRARY)
