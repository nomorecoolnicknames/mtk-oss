# SPDX-License-Identifier: Apache-2.0
LOCAL_PATH := $(call my-dir)

CONN_ROOT := $(LOCAL_PATH)/../..
CONN_GEN_DIR := $(TARGET_OUT_INTERMEDIATES)/connectivity
CONN_C_INCLUDES := \
    $(MTKOSS_PLATFORM_DIR) \
    $(CONN_GEN_DIR)

# The loader chip-id table and Bluetooth placeholder addresses exist only in the phone's stock
# binaries: the files named in BoardConfig.mk (CONFIG.md), or the ones under MTKOSS_SYSROOT.
CONN_WMT_LOADER := $(strip $(MTKOSS_connectivity_WMT_LOADER))
CONN_BT_LIB := $(strip $(MTKOSS_connectivity_BT_LIB))
ifneq ($(strip $(MTKOSS_SYSROOT)),)
ifeq ($(CONN_WMT_LOADER),)
CONN_WMT_LOADER := $(MTKOSS_SYSROOT)/system/bin/wmt_loader
endif
ifeq ($(CONN_BT_LIB),)
CONN_BT_LIB := $(MTKOSS_SYSROOT)/system/lib/libbluetooth_mtk.so
endif
endif
CONN_HAVE_TABLES :=
ifneq ($(wildcard $(CONN_WMT_LOADER)),)
ifneq ($(wildcard $(CONN_BT_LIB)),)
CONN_HAVE_TABLES := true
CONN_GEN_ERR := $(shell mkdir -p $(CONN_GEN_DIR) && python3 $(CONN_ROOT)/tools/connectivity-extract.py \
    --loader "$(CONN_WMT_LOADER)" \
    --loader-table-offset "$(if $(MTKOSS_connectivity_WMT_LOADER_TABLE_OFFSET),$(MTKOSS_connectivity_WMT_LOADER_TABLE_OFFSET),0x3600)" \
    $(if $(MTKOSS_connectivity_BT_RECORD_OFFSETS),--bt-record-offsets "$(MTKOSS_connectivity_BT_RECORD_OFFSETS)") \
    --bt-lib "$(CONN_BT_LIB)" --out-dir $(CONN_GEN_DIR) 2>&1 >/dev/null)
ifneq ($(strip $(CONN_GEN_ERR)),)
$(error connectivity-extract.py failed: $(CONN_GEN_ERR))
endif
endif
endif

ifeq ($(CONN_HAVE_TABLES),true)
include $(CLEAR_VARS)
LOCAL_SRC_FILES := src/wmt_loader.c
LOCAL_MODULE := wmt_loader
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := EXECUTABLES
LOCAL_MODULE_PATH := $(TARGET_OUT)/bin
LOCAL_SHARED_LIBRARIES := libcutils liblog
LOCAL_C_INCLUDES := $(CONN_C_INCLUDES)
LOCAL_CFLAGS := -Wall -Wno-unused-parameter
include $(BUILD_EXECUTABLE)
endif


include $(CLEAR_VARS)
LOCAL_SRC_FILES := src/launcher.c
LOCAL_MODULE := 6620_launcher
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := EXECUTABLES
LOCAL_MODULE_PATH := $(TARGET_OUT)/bin
LOCAL_SHARED_LIBRARIES := libcutils liblog
LOCAL_STATIC_LIBRARIES := libmtkoss_config
LOCAL_C_INCLUDES := $(CONN_C_INCLUDES)
LOCAL_CFLAGS := -Wall -Wno-unused-parameter
include $(BUILD_EXECUTABLE)

ifeq ($(CONN_HAVE_TABLES),true)
include $(CLEAR_VARS)
LOCAL_CPP_EXTENSION := .cc
LOCAL_SRC_FILES := bt/bt_vendor_lib.cc bt/bt_radio.cc
LOCAL_MODULE := libbt-vendor
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := SHARED_LIBRARIES
LOCAL_MODULE_PATH := $(TARGET_OUT)/lib
LOCAL_SHARED_LIBRARIES := libcutils liblog libnvram
# 32-bit only: the stock HAL and the libnvram module it links are 32-bit.
LOCAL_MULTILIB := 32
LOCAL_C_INCLUDES := $(CONN_C_INCLUDES)
LOCAL_CFLAGS := -Wall -Wno-unused-parameter
include $(BUILD_SHARED_LIBRARY)
endif

