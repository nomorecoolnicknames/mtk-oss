# SPDX-License-Identifier: Apache-2.0
#
# Builds the CCCI modem-control replacements.

LOCAL_PATH := $(call my-dir)

CCCI_ROOT := $(patsubst %/,%,$(dir $(patsubst %/,%,$(dir $(LOCAL_PATH)))))
CCCI_GEN_DIR := $(TARGET_OUT_INTERMEDIATES)/MTKOSS/ccci
CCCI_PORT_HEADER := $(CCCI_GEN_DIR)/ccci_port_table_generated.h
CCCI_CFLAGS := -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare
CCCI_INCLUDES := $(MTKOSS_PLATFORM_DIR) $(CCCI_GEN_DIR)

# The stock port-name table is vendor data; generate it from the phone's own
# muxreport binary instead of committing it.  A device names that file in
# BoardConfig.mk as MTKOSS_ccci_MUXREPORT (see CONFIG.md); MTKOSS_SYSROOT is
# the fallback used by test trees.
CCCI_MUXREPORT_SRC := $(if $(strip $(MTKOSS_ccci_MUXREPORT)),$(MTKOSS_ccci_MUXREPORT),$(if $(strip $(MTKOSS_SYSROOT)),$(MTKOSS_SYSROOT)/system/bin/muxreport))
ifneq ($(wildcard $(CCCI_MUXREPORT_SRC)),)
CCCI_GEN_ERR := $(shell mkdir -p $(CCCI_GEN_DIR) && python3 $(CCCI_ROOT)/tools/ccci-port-table.py \
	--header $(CCCI_PORT_HEADER) "$(CCCI_MUXREPORT_SRC)" 2>&1 >/dev/null)
ifneq ($(strip $(CCCI_GEN_ERR)),)
$(error ccci-port-table.py failed: $(CCCI_GEN_ERR))
endif
endif

# ---- ccci_fsd: modem NVRAM access over /dev/ccci_fs ------------------------
include $(CLEAR_VARS)
LOCAL_MODULE := ccci_fsd
LOCAL_MODULE_TAGS := optional
LOCAL_C_INCLUDES := $(CCCI_INCLUDES)
LOCAL_SRC_FILES := src/ccci_fsd/ccci_fsd.c
LOCAL_CFLAGS := $(CCCI_CFLAGS)
LOCAL_STATIC_LIBRARIES := libmtkoss_config
include $(BUILD_EXECUTABLE)

# ---- ccci_mdinit: modem monitor, status and start-time properties ----------
include $(CLEAR_VARS)
LOCAL_MODULE := ccci_mdinit
LOCAL_MODULE_TAGS := optional
# libnvram, libaed and libhardware_legacy only exist as 32-bit libraries on
# the target userspace.
LOCAL_MULTILIB := 32
LOCAL_C_INCLUDES := $(CCCI_INCLUDES)
LOCAL_SRC_FILES := src/ccci_mdinit/ccci_mdinit.c
LOCAL_CFLAGS := $(CCCI_CFLAGS)
LOCAL_SHARED_LIBRARIES := liblog libcutils libnvram libaed libhardware_legacy
LOCAL_STATIC_LIBRARIES := libmtkoss_config
include $(BUILD_EXECUTABLE)

# ---- muxreport: one-shot CCCI start/stop/reset ioctl client ----------------
include $(CLEAR_VARS)
LOCAL_MODULE := muxreport
LOCAL_MODULE_TAGS := optional
LOCAL_C_INCLUDES := $(CCCI_INCLUDES)
LOCAL_SRC_FILES := src/muxreport/muxreport.c
LOCAL_CFLAGS := $(CCCI_CFLAGS)
LOCAL_SHARED_LIBRARIES := liblog libcutils
include $(BUILD_EXECUTABLE)

# ---- md_ctrl: the vold encryption gate in front of muxreport ---------------
include $(CLEAR_VARS)
LOCAL_MODULE := md_ctrl
LOCAL_MODULE_TAGS := optional
LOCAL_C_INCLUDES := $(CCCI_INCLUDES)
LOCAL_SRC_FILES := src/md_ctrl/md_ctrl.c src/md_ctrl/logwrap_glue.cpp
LOCAL_CFLAGS := $(CCCI_CFLAGS)
LOCAL_SHARED_LIBRARIES := liblog libcutils liblogwrap
include $(BUILD_EXECUTABLE)

# ---- gsm0710muxd: 27.010 multiplexer, one pty per DLC ----------------------
include $(CLEAR_VARS)
LOCAL_MODULE := gsm0710muxd
LOCAL_MODULE_TAGS := optional
LOCAL_C_INCLUDES := $(CCCI_INCLUDES)
LOCAL_SRC_FILES := \
	src/gsm0710muxd/channel.c \
	src/gsm0710muxd/frame.c \
	src/gsm0710muxd/loop.c \
	src/gsm0710muxd/main.c \
	src/gsm0710muxd/modem.c
LOCAL_CFLAGS := $(CCCI_CFLAGS)
LOCAL_SHARED_LIBRARIES := liblog
LOCAL_STATIC_LIBRARIES := libmtkoss_config
include $(BUILD_EXECUTABLE)

# ---- libccci_util: the CCCI/CCD helper library ----------------------------
include $(CLEAR_VARS)
LOCAL_MODULE := libccci_util
LOCAL_MODULE_TAGS := optional
# The 32-bit modem daemons and rild dlopen the stock ABI replacement.
LOCAL_MULTILIB := 32
LOCAL_C_INCLUDES := $(CCCI_INCLUDES)
LOCAL_SRC_FILES := \
	src/libccci_util/ccci_util_cfg.c \
	src/libccci_util/ccci_util_log.c \
	src/libccci_util/ccci_util_prop.c
LOCAL_CFLAGS := $(CCCI_CFLAGS)
LOCAL_SHARED_LIBRARIES := liblog libcutils
include $(BUILD_SHARED_LIBRARY)
