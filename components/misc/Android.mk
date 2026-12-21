# SPDX-License-Identifier: Apache-2.0
LOCAL_PATH := $(call my-dir)

# The component installs no binary: it removes the stock blobs listed in
# component.mk (MTKOSS_misc_REPLACES).  The phony package lets a device list
# misc in MTKOSS_COMPONENTS without putting anything in the image.
include $(CLEAR_VARS)
LOCAL_MODULE := mtkoss_misc
LOCAL_MODULE_TAGS := optional
include $(BUILD_PHONY_PACKAGE)

# The no-binary replacement for /system/bin/sn: the init write of the phone's
# own serial to the USB gadget's iSerial attribute (SPEC.md "bin/sn").  A
# device that drops the stock `service sn` block keeps the serial hosts see
# through this fragment instead of the closed binary.
include $(CLEAR_VARS)
LOCAL_MODULE := init.mtkoss.sn.rc
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := ETC
LOCAL_MODULE_PATH := $(TARGET_OUT)/etc/init
LOCAL_SRC_FILES := rc/$(LOCAL_MODULE)
include $(BUILD_PREBUILT)
