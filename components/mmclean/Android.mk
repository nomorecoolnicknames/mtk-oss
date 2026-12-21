# SPDX-License-Identifier: Apache-2.0
LOCAL_PATH := $(call my-dir)

# Open stub of the stock lib/libmatv_cust.so. 32-bit like every stock blob
# on this platform; installs to the same path so the DT_NEEDED entry of the
# closed libcamdrv.so keeps resolving. Exports nothing on purpose (SPEC.md
# section 6: no file in the tree imports any of the stock exports).
include $(CLEAR_VARS)
LOCAL_MULTILIB := 32
LOCAL_MODULE := libmatv_cust
LOCAL_MODULE_TAGS := optional
LOCAL_VENDOR_MODULE := true
LOCAL_SRC_FILES := src/matv_cust.c
LOCAL_CFLAGS := -std=c11 -Wall -Werror
include $(BUILD_SHARED_LIBRARY)
