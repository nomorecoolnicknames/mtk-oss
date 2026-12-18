# SPDX-License-Identifier: Apache-2.0
LOCAL_PATH := $(call my-dir)

# The stock hwcomposer's DISP ioctl words exist only inside the phone's binary.
# Extract them at build time from the file the device names in BoardConfig.mk
# as MTKOSS_hwc_STOCK (see CONFIG.md); nothing generated is committed.
ifneq ($(wildcard $(MTKOSS_hwc_STOCK)),)
HWC_ROOT := $(patsubst %/,%,$(dir $(patsubst %/,%,$(dir $(LOCAL_PATH)))))
HWC_GEN_DIR := $(TARGET_OUT_INTERMEDIATES)/MTKOSS/hwc
HWC_GEN_ERR := $(shell mkdir -p "$(HWC_GEN_DIR)" && python3 "$(HWC_ROOT)/tools/hwc-extract-ioctls.py" \
    --stock "$(MTKOSS_hwc_STOCK)" --out "$(HWC_GEN_DIR)/hwc-ioctls.txt" 2>&1 >/dev/null)
ifneq ($(strip $(HWC_GEN_ERR)),)
$(error hwc-extract-ioctls.py failed: $(HWC_GEN_ERR))
endif
endif

include $(CLEAR_VARS)
LOCAL_MODULE := hwcomposer.$(TARGET_BOARD_PLATFORM)
LOCAL_MODULE_RELATIVE_PATH := hw
LOCAL_MODULE_TAGS := optional
LOCAL_SRC_FILES := hwc.c hwc_config.c
LOCAL_C_INCLUDES := $(LOCAL_PATH) $(MTKOSS_PLATFORM_DIR)
LOCAL_STATIC_LIBRARIES := libmtkoss_config
LOCAL_SHARED_LIBRARIES := liblog
# The display ioctl structures in platform/.../hwc_disp.h are 32-bit only:
# their sizes are encoded in the ioctl command words and checked by
# _Static_assert, so a 64-bit build would send different ioctls to the kernel.
LOCAL_MULTILIB := 32
LOCAL_CFLAGS := -Wall -Wextra -Wno-unused-parameter -Werror
include $(BUILD_SHARED_LIBRARY)
