# SPDX-License-Identifier: Apache-2.0
# No device code is built here: this component removes closed libraries, it
# does not replace them with modules (component.mk explains why).  The phony
# package is the marker that lets a device list "adsp" in MTKOSS_COMPONENTS.
LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)
LOCAL_MODULE := mtkoss-adsp
LOCAL_MODULE_TAGS := optional
include $(BUILD_PHONY_PACKAGE)
