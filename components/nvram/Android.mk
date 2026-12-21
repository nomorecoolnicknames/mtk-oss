# SPDX-License-Identifier: Apache-2.0
# NVRAM stack modules.  mtk-oss.mk installs the modules listed in
# components/nvram/component.mk when the device lists nvram in MTKOSS_COMPONENTS.
LOCAL_PATH := $(call my-dir)
NVRAM_PATH := $(LOCAL_PATH)
NVRAM_INCLUDES := \
    $(NVRAM_PATH)/include \
    $(MTKOSS_PLATFORM_DIR) \
    $(MTKOSS_ROOT)/common/config

# The record table and default bytes live only in the stock library; generate
# the C sources at build time from the file the device names in BoardConfig.mk
# as MTKOSS_nvram_STOCK_LIB (components/nvram/CONFIG.md).
NVRAM_STOCK_CUSTOM := $(strip $(MTKOSS_nvram_STOCK_LIB))
ifeq ($(NVRAM_STOCK_CUSTOM),)
NVRAM_STOCK_CUSTOM := $(strip $(MTKOSS_SYSROOT))/system/lib/libcustom_nvram.so
endif

# ---------------------------------------------------------------- libcustom_nvram
include $(CLEAR_VARS)
LOCAL_MODULE := libcustom_nvram
LOCAL_MODULE_CLASS := SHARED_LIBRARIES
# The generated sources live in this module's own directory, so their objects do not
# land on the sources' own paths.
NVRAM_GEN := $(call local-generated-sources-dir)
ifneq ($(wildcard $(NVRAM_STOCK_CUSTOM)),)
NVRAM_GEN_ERR := $(shell mkdir -p $(NVRAM_GEN); python3 "$(NVRAM_PATH)/../../tools/nvram-extract-defaults.py" "$(NVRAM_STOCK_CUSTOM)" "$(NVRAM_GEN)" 2>&1 >/dev/null)
ifneq ($(strip $(NVRAM_GEN_ERR)),)
$(error nvram-extract-defaults.py failed: $(NVRAM_GEN_ERR))
endif
endif
LOCAL_MODULE_TAGS := optional
LOCAL_PROPRIETARY_MODULE := false
LOCAL_SRC_FILES := src/libcustom_nvram/custom_nvram.c
LOCAL_GENERATED_SOURCES := $(NVRAM_GEN)/records.c $(NVRAM_GEN)/extra_defaults.c
LOCAL_C_INCLUDES := $(NVRAM_INCLUDES)
LOCAL_EXPORT_C_INCLUDE_DIRS := $(NVRAM_PATH)/include
LOCAL_SHARED_LIBRARIES := liblog libcutils
LOCAL_CFLAGS := -Wall -Wno-unused-parameter
include $(BUILD_SHARED_LIBRARY)

# ---------------------------------------------------------------------- libnvram
include $(CLEAR_VARS)
LOCAL_MODULE := libnvram
LOCAL_MODULE_TAGS := optional
LOCAL_PROPRIETARY_MODULE := false
LOCAL_SRC_FILES := \
    src/libnvram/nvram_core.c \
    src/libnvram/nvram_file.c \
    src/libnvram/nvram_misc.c
LOCAL_C_INCLUDES := $(NVRAM_INCLUDES)
LOCAL_EXPORT_C_INCLUDE_DIRS := $(NVRAM_PATH)/include
LOCAL_STATIC_LIBRARIES := libmtkoss_config
LOCAL_SHARED_LIBRARIES := liblog libcutils libcustom_nvram libnvram_sec libnvram_platform
LOCAL_CFLAGS := -Wall -Wno-unused-parameter
include $(BUILD_SHARED_LIBRARY)

# ------------------------------------------------------------- libnvram_platform
include $(CLEAR_VARS)
LOCAL_MODULE := libnvram_platform
LOCAL_MODULE_TAGS := optional
LOCAL_PROPRIETARY_MODULE := false
LOCAL_SRC_FILES := src/libnvram_platform/nvram_platform.c
LOCAL_C_INCLUDES := $(NVRAM_INCLUDES)
LOCAL_STATIC_LIBRARIES := libmtkoss_config
LOCAL_SHARED_LIBRARIES := liblog libcutils
LOCAL_CFLAGS := -Wall -Wno-unused-parameter
include $(BUILD_SHARED_LIBRARY)

# ------------------------------------------------------------------ libnvram_sec
include $(CLEAR_VARS)
LOCAL_MODULE := libnvram_sec
LOCAL_MODULE_TAGS := optional
LOCAL_PROPRIETARY_MODULE := false
LOCAL_SRC_FILES := src/libnvram_sec/nvram_sec.c
LOCAL_C_INCLUDES := $(NVRAM_INCLUDES)
LOCAL_SHARED_LIBRARIES := liblog libcutils libcustom_nvram
LOCAL_CFLAGS := -Wall -Wno-unused-parameter
include $(BUILD_SHARED_LIBRARY)

# ------------------------------------------------------- libnvram_daemon_callback
include $(CLEAR_VARS)
LOCAL_MODULE := libnvram_daemon_callback
LOCAL_MODULE_TAGS := optional
LOCAL_PROPRIETARY_MODULE := false
LOCAL_SRC_FILES := src/libnvram_daemon_callback/nvram_daemon_callback.c
LOCAL_C_INCLUDES := $(NVRAM_INCLUDES)
LOCAL_SHARED_LIBRARIES := liblog libcutils libnvram libcustom_nvram
LOCAL_CFLAGS := -Wall -Wno-unused-parameter
include $(BUILD_SHARED_LIBRARY)

# ------------------------------------------------------------------ nvram_daemon
include $(CLEAR_VARS)
LOCAL_MODULE := nvram_daemon
LOCAL_MODULE_TAGS := optional
LOCAL_PROPRIETARY_MODULE := false
LOCAL_SRC_FILES := src/nvram_daemon/nvram_daemon.c
LOCAL_C_INCLUDES := $(NVRAM_INCLUDES)
LOCAL_SHARED_LIBRARIES := libnvram libcustom_nvram libnvram_sec \
    libnvram_platform libnvram_daemon_callback libfile_op libhwm \
    liblog libcutils
LOCAL_CFLAGS := -Wall -Wno-unused-parameter
include $(BUILD_EXECUTABLE)

# ------------------------------------------------------------ libnvramagentclient
include $(CLEAR_VARS)
LOCAL_MODULE := libnvramagentclient
LOCAL_MODULE_TAGS := optional
LOCAL_PROPRIETARY_MODULE := false
LOCAL_SRC_FILES := \
    src/libnvramagentclient/INvRAMAgent.cpp \
    src/libnvramagentclient/NvRAMAgentClient.cpp
LOCAL_C_INCLUDES := $(NVRAM_INCLUDES)
LOCAL_SHARED_LIBRARIES := liblog libcutils libutils libbinder libnvram
LOCAL_CPPFLAGS := -std=gnu++17 -fno-rtti -Wall
include $(BUILD_SHARED_LIBRARY)

# ------------------------------------------------------------- nvram_agent_binder
include $(CLEAR_VARS)
LOCAL_MODULE := nvram_agent_binder
LOCAL_MODULE_TAGS := optional
LOCAL_PROPRIETARY_MODULE := false
LOCAL_SRC_FILES := \
    src/nvram_agent_binder/NvRAMAgent.cpp \
    src/nvram_agent_binder/main.cpp \
    src/libnvramagentclient/INvRAMAgent.cpp
LOCAL_C_INCLUDES := $(NVRAM_INCLUDES)
LOCAL_SHARED_LIBRARIES := liblog libcutils libutils libbinder libnvram
LOCAL_CPPFLAGS := -std=gnu++17 -fno-rtti -Wall
include $(BUILD_EXECUTABLE)

# ------------------------------------------------------------------- libhwm
# Open replacement for the stock libhwm.so (SPEC.md "libhwm"): the sensor
# calibration records between NVRAM and /dev/gsensor, /dev/gyroscope,
# /dev/als_ps.  libfile_op.so below is still the stock prebuilt.
include $(CLEAR_VARS)
LOCAL_MODULE := libhwm
LOCAL_MODULE_TAGS := optional
LOCAL_PROPRIETARY_MODULE := false
LOCAL_SRC_FILES := src/libhwm/hwm.c
LOCAL_C_INCLUDES := $(NVRAM_INCLUDES)
LOCAL_SHARED_LIBRARIES := libnvram libfile_op liblog
LOCAL_CFLAGS := -Wall -Wno-unused-parameter
include $(BUILD_SHARED_LIBRARY)

# ------------------------------------------------------- stock libraries it links
# libfile_op.so has no open replacement yet. nvram_daemon and libhwm link it, so
# it is defined here as a prebuilt module from the phone's own files: the
# directory named in BoardConfig.mk as MTKOSS_nvram_STOCK_DIR, or
# $(MTKOSS_SYSROOT)/system/lib.
NVRAM_STOCK_DIR := $(strip $(MTKOSS_nvram_STOCK_DIR))
ifeq ($(NVRAM_STOCK_DIR),)
NVRAM_STOCK_DIR := $(strip $(MTKOSS_SYSROOT))/system/lib
endif
$(if $(wildcard $(NVRAM_STOCK_DIR)/libfile_op.so),, \
    $(warning mtk-oss nvram: $(NVRAM_STOCK_DIR)/libfile_op.so not found, nvram_daemon will not link))

define nvram-stock-prebuilt
include $$(CLEAR_VARS)
LOCAL_MODULE := $(1)
LOCAL_MODULE_TAGS := optional
LOCAL_MULTILIB := 32
LOCAL_MODULE_CLASS := SHARED_LIBRARIES
LOCAL_MODULE_SUFFIX := .so
LOCAL_CHECK_ELF_FILES := false
LOCAL_STRIP_MODULE := false
LOCAL_PREBUILT_MODULE_FILE := $(NVRAM_STOCK_DIR)/$(1).so
include $$(BUILD_PREBUILT)
endef
$(if $(wildcard $(NVRAM_STOCK_DIR)/libfile_op.so),$(eval $(call nvram-stock-prebuilt,libfile_op)))
