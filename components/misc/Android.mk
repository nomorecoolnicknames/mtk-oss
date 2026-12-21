# SPDX-License-Identifier: Apache-2.0
LOCAL_PATH := $(call my-dir)

# The component installs no file: it removes the stock blobs listed in
# component.mk (MTKOSS_misc_REPLACES).  The phony package lets a device list
# misc in MTKOSS_COMPONENTS without putting anything in the image.
include $(CLEAR_VARS)
LOCAL_MODULE := mtkoss_misc
LOCAL_MODULE_TAGS := optional
include $(BUILD_PHONY_PACKAGE)
