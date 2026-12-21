# SPDX-License-Identifier: Apache-2.0
#
# Builds the open MTK vendor RIL replacement. Modules are installed only when
# the device lists ril in MTKOSS_COMPONENTS (components/ril/component.mk).

LOCAL_PATH := $(call my-dir)

RIL_ROOT := $(patsubst %/,%,$(dir $(patsubst %/,%,$(dir $(LOCAL_PATH)))))
RIL_GEN_DIR := $(TARGET_OUT_INTERMEDIATES)/MTKOSS/ril
RIL_GEN_HEADER := $(RIL_GEN_DIR)/ril_stock_generated.h

# The channel-node table exists only inside the phone's stock mtk-ril.so.
# Generate it from the file the device names in BoardConfig.mk as
# MTKOSS_ril_STOCK_LIB (components/ril/CONFIG.md); MTKOSS_SYSROOT is the
# fallback used by test trees.
RIL_STOCK_LIB := $(strip $(MTKOSS_ril_STOCK_LIB))
ifeq ($(RIL_STOCK_LIB),)
ifneq ($(strip $(MTKOSS_SYSROOT)),)
RIL_STOCK_LIB := $(MTKOSS_SYSROOT)/system/lib/mtk-ril.so
endif
endif
ifneq ($(wildcard $(RIL_STOCK_LIB)),)
RIL_GEN_ERR := $(shell mkdir -p $(RIL_GEN_DIR) && python3 $(RIL_ROOT)/tools/ril-extract-stock.py \
	--stock-lib "$(RIL_STOCK_LIB)" --out-dir $(RIL_GEN_DIR) 2>&1 >/dev/null)
ifneq ($(strip $(RIL_GEN_ERR)),)
$(error ril-extract-stock.py failed: $(RIL_GEN_ERR))
endif
endif

include $(CLEAR_VARS)

LOCAL_MODULE := mtk-ril
LOCAL_MODULE_TAGS := optional
LOCAL_PROPRIETARY_MODULE := true
# The stock rild, libril and librilmtk are 32-bit and load this library into
# the same process, so the RIL_EnvSocket/RIL_RadioFunctionsSocket callbacks
# must use the 32-bit ABI.
LOCAL_MULTILIB := 32

# ril_librilmtk_compat.c exports the five symbols the device libril links
# from the closed librilmtk.so, so librilmtk can be dropped from
# ril_shared_libs (SPEC.md section 13).
LOCAL_SRC_FILES := \
	mtk_ril.c \
	atchannel.c \
	at_tok.c \
	ccmni.c \
	ril_config.c \
	ril_librilmtk_compat.c

LOCAL_C_INCLUDES := \
	$(LOCAL_PATH) \
	$(MTKOSS_PLATFORM_DIR) \
	$(RIL_GEN_DIR)

LOCAL_CFLAGS := -std=c11 -Wall -Wno-unused-parameter -Wno-unused-function -D_GNU_SOURCE
LOCAL_CFLAGS += -DANDROID

LOCAL_STATIC_LIBRARIES := libmtkoss_config
LOCAL_SHARED_LIBRARIES := liblog libcutils

include $(BUILD_SHARED_LIBRARY)
