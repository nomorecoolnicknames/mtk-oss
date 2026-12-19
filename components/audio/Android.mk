# SPDX-License-Identifier: Apache-2.0
# MediaTek MT6735/MT6737 audio primary HAL.
LOCAL_PATH := $(call my-dir)

AUDIO_ROOT := $(LOCAL_PATH)/../..
AUDIO_GEN_DIR := $(TARGET_OUT_INTERMEDIATES)/audio
AUDIO_INCLUDES := \
    $(LOCAL_PATH)/src \
    $(MTKOSS_PLATFORM_DIR) \
    $(AUDIO_GEN_DIR)

# The volume ranges and speech NVRAM record ids/sizes live only in the
# stock libcustom_nvram.so.  The device names that file in BoardConfig.mk as
# MTKOSS_audio_NVRAM_LIB; MTKOSS_SYSROOT is the fallback for builds that still
# export the phone root.  CONFIG.md documents the variable.
ifeq ($(strip $(MTKOSS_audio_NVRAM_LIB)),)
AUDIO_STOCK_NVRAM := $(if $(strip $(MTKOSS_SYSROOT)),$(MTKOSS_SYSROOT)/system/lib/libcustom_nvram.so,)
else
AUDIO_STOCK_NVRAM := $(MTKOSS_audio_NVRAM_LIB)
endif
ifneq ($(wildcard $(AUDIO_STOCK_NVRAM)),)
AUDIO_GEN_ERR := $(shell mkdir -p $(AUDIO_GEN_DIR) && python3 $(AUDIO_ROOT)/tools/audio-extract.py \
    --nvram-lib "$(AUDIO_STOCK_NVRAM)" --out-dir $(AUDIO_GEN_DIR) 2>&1 >/dev/null)
ifneq ($(strip $(AUDIO_GEN_ERR)),)
$(error audio-extract.py failed: $(AUDIO_GEN_ERR))
endif
endif

include $(CLEAR_VARS)
LOCAL_MODULE := audio.primary.$(TARGET_BOARD_PLATFORM)
LOCAL_MODULE_RELATIVE_PATH := hw
LOCAL_MODULE_TAGS := optional
# Nothing here is 32-bit-only: the module follows the target's architecture
# and installs next to the stock HAL for that userspace.
LOCAL_SRC_FILES := \
    src/audio_hal.c \
    src/audio_config.c \
    src/resample.c \
    src/routes.c \
    src/streams.c \
    src/volume.c \
    src/speech.c
LOCAL_C_INCLUDES := \
    $(AUDIO_INCLUDES) \
    $(call include-path-for, audio-utils)
LOCAL_STATIC_LIBRARIES := libmtkoss_config
LOCAL_SHARED_LIBRARIES := liblog libcutils libtinyalsa libdl
LOCAL_CFLAGS := -Wall -Werror -Wno-unused-parameter
include $(BUILD_SHARED_LIBRARY)
