# SPDX-License-Identifier: Apache-2.0
LOCAL_PATH := $(call my-dir)

GRAPHICS_ROOT := $(patsubst %/,%,$(dir $(patsubst %/,%,$(dir $(LOCAL_PATH)))))
GRAPHICS_INCLUDES := $(LOCAL_PATH) \
    $(MTKOSS_PLATFORM_DIR) \
    $(GRAPHICS_ROOT)/common/config
# ion_user_handle_t is declared both here and in the kernel's ion.h (the same int).
GRAPHICS_CFLAGS := -Wall -Werror -Wno-unused-parameter -Wno-typedef-redefinition

# The GpuAuxIsSupportFormat table exists only in the phone's stock libgpu_aux.so.
# BoardConfig.mk names that file as MTKOSS_graphics_GPU_AUX_LIB; decode it at build time.
GRAPHICS_GEN_DIR := $(TARGET_OUT_INTERMEDIATES)/graphics
GRAPHICS_GPU_AUX_LIB := $(strip $(MTKOSS_graphics_GPU_AUX_LIB))
ifneq ($(wildcard $(GRAPHICS_GPU_AUX_LIB)),)
GRAPHICS_AUX_TABLE := $(GRAPHICS_GEN_DIR)/aux_table.txt
GRAPHICS_GEN_ERR := $(shell mkdir -p $(GRAPHICS_GEN_DIR) && python3 $(GRAPHICS_ROOT)/tools/graphics-aux-table.py \
    "$(GRAPHICS_GPU_AUX_LIB)" 0x32315659 0x14 0x23 0x5 0x22 0x100 0x10f null 2>&1 > $(GRAPHICS_AUX_TABLE))
ifneq ($(strip $(GRAPHICS_GEN_ERR)),)
$(error graphics-aux-table.py failed: $(GRAPHICS_GEN_ERR))
endif
endif

include $(CLEAR_VARS)
LOCAL_MODULE := gralloc.$(TARGET_BOARD_PLATFORM)
LOCAL_MODULE_RELATIVE_PATH := hw
LOCAL_MODULE_TAGS := optional
LOCAL_SRC_FILES := gralloc/gralloc.c
LOCAL_C_INCLUDES := $(GRAPHICS_INCLUDES)
LOCAL_HEADER_LIBRARIES := libnativewindow_headers libnativebase_headers libarect_headers
LOCAL_SHARED_LIBRARIES := liblog libcutils libhardware libion_mtk libgralloc_extra
# 32-bit only: the private handle and hw_device_t layouts are 32-bit (SPEC.md §2).
LOCAL_MULTILIB := 32
LOCAL_CFLAGS := $(GRAPHICS_CFLAGS)
include $(BUILD_SHARED_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := libion_mtk
LOCAL_MODULE_TAGS := optional
LOCAL_SRC_FILES := ion_mtk/ion_mtk.c
LOCAL_C_INCLUDES := $(GRAPHICS_INCLUDES)
LOCAL_HEADER_LIBRARIES := libnativewindow_headers libnativebase_headers libarect_headers
LOCAL_SHARED_LIBRARIES := liblog libcutils
# 32-bit only: the compat ION ioctl numbers and layouts are 32-bit (SPEC.md §6).
LOCAL_MULTILIB := 32
LOCAL_CFLAGS := $(GRAPHICS_CFLAGS)
include $(BUILD_SHARED_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := libgralloc_extra
LOCAL_MODULE_TAGS := optional
LOCAL_SRC_FILES := gralloc_extra/gralloc_extra.c
LOCAL_C_INCLUDES := $(GRAPHICS_INCLUDES)
LOCAL_HEADER_LIBRARIES := libnativewindow_headers libnativebase_headers libarect_headers
LOCAL_SHARED_LIBRARIES := liblog libcutils libhardware libutils
# 32-bit only: the extra device and Singleton ABI match the 32-bit stock libraries.
LOCAL_MULTILIB := 32
LOCAL_CFLAGS := $(GRAPHICS_CFLAGS)
include $(BUILD_SHARED_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := memtrack.$(TARGET_BOARD_PLATFORM)
LOCAL_MODULE_RELATIVE_PATH := hw
LOCAL_MODULE_TAGS := optional
LOCAL_SRC_FILES := memtrack/memtrack.c
LOCAL_C_INCLUDES := $(GRAPHICS_INCLUDES)
LOCAL_HEADER_LIBRARIES := libnativewindow_headers libnativebase_headers libarect_headers
LOCAL_SHARED_LIBRARIES := liblog libhardware
LOCAL_STATIC_LIBRARIES := libmtkoss_config
LOCAL_CFLAGS := $(GRAPHICS_CFLAGS)
include $(BUILD_SHARED_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := libui_ext
LOCAL_MODULE_TAGS := optional
LOCAL_SRC_FILES := ui_ext/ui_ext.c
LOCAL_C_INCLUDES := $(GRAPHICS_INCLUDES)
LOCAL_HEADER_LIBRARIES := libnativewindow_headers libnativebase_headers libarect_headers
LOCAL_SHARED_LIBRARIES := liblog libutils libcutils
LOCAL_CFLAGS := $(GRAPHICS_CFLAGS)
include $(BUILD_SHARED_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := libged
LOCAL_MODULE_TAGS := optional
LOCAL_SRC_FILES := ged/ged.c
LOCAL_C_INCLUDES := $(GRAPHICS_INCLUDES)
LOCAL_HEADER_LIBRARIES := libnativewindow_headers libnativebase_headers libarect_headers
LOCAL_SHARED_LIBRARIES := liblog libcutils libsync libutils
LOCAL_CFLAGS := $(GRAPHICS_CFLAGS)
include $(BUILD_SHARED_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := libgpu_aux
LOCAL_MODULE_TAGS := optional
LOCAL_SRC_FILES := gpu_aux/gpu_aux.c
LOCAL_C_INCLUDES := $(GRAPHICS_INCLUDES)
LOCAL_HEADER_LIBRARIES := libnativewindow_headers libnativebase_headers libarect_headers
LOCAL_SHARED_LIBRARIES := liblog libcutils libhardware libgralloc_extra
# 32-bit only: the 0x18-byte context layout matches the 32-bit stock library.
LOCAL_MULTILIB := 32
LOCAL_CFLAGS := $(GRAPHICS_CFLAGS)
include $(BUILD_SHARED_LIBRARY)
