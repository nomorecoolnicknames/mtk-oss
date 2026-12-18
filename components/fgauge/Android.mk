# SPDX-License-Identifier: Apache-2.0
LOCAL_PATH := $(call my-dir)

FG_ROOT := $(patsubst %/,%,$(dir $(patsubst %/,%,$(dir $(LOCAL_PATH)))))

# The stock library's exported symbol table exists only inside the phone's own
# libfgauge.so. When the device names that file in BoardConfig.mk as
# MTKOSS_fgauge_STOCK_LIB, generate the header from it at build time; it is
# never committed.
ifneq ($(wildcard $(MTKOSS_fgauge_STOCK_LIB)),)
FG_GEN_DIR := $(TARGET_OUT_INTERMEDIATES)/MTKOSS/fgauge
FG_SYMBOLS_HEADER := $(FG_GEN_DIR)/fgauge_stock_symbols.h
FG_GEN_ERR := $(shell mkdir -p $(FG_GEN_DIR) && python3 $(FG_ROOT)/tools/fgauge-extract.py \
    --stock-lib "$(MTKOSS_fgauge_STOCK_LIB)" --header $(FG_SYMBOLS_HEADER) 2>&1 >/dev/null)
ifneq ($(strip $(FG_GEN_ERR)),)
$(error fgauge-extract.py failed: $(FG_GEN_ERR))
endif
FG_GEN_INCLUDE := $(FG_GEN_DIR)
endif

include $(CLEAR_VARS)
LOCAL_MODULE := fuelgauged
LOCAL_MODULE_TAGS := optional
LOCAL_SRC_FILES := fuelgauged.c
LOCAL_C_INCLUDES := $(MTKOSS_PLATFORM_DIR) $(FG_GEN_INCLUDE)
LOCAL_SHARED_LIBRARIES := liblog
LOCAL_STATIC_LIBRARIES := libmtkoss_config
LOCAL_CFLAGS := -std=c11 -Wall -Werror
include $(BUILD_EXECUTABLE)
