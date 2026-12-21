# SPDX-License-Identifier: Apache-2.0
# The open H.264 encode path of the phone's video stack:
#
#   libmtkoss_venc               the open encoder driver: the eVEncDrv*
#                                 interface, the register program, the ION
#                                 buffers and the run-time RCPU image load
#                                 (src/).  A static library, linked into the
#                                 Codec2 service below.
#   c2.mtkoss.avc.encoder         the Codec2 component (src/c2).
#
# The service binary (android.hardware.media.c2@1.1-service.mtkoss) carries
# BOTH directions of the phone's H.264 hardware: this file defines it when
# the venc component is built, linking the decoder component of
# components/vdec as well, and components/vdec/Android.mk then leaves its own
# service modules out (one store instance, one init entry, one manifest
# fragment — a device never installs two services with the same instance
# name).  When only vdec is built, its Android.mk defines the same binary
# with the decoder alone, exactly as before.
#
# The device has a 32-bit userspace, so everything here is 32-bit.
#
# Every module this file depends on was checked against the Android 11 tree
# the same way components/vdec's NOTES.md section 2 documents for its own
# list; the service's library set is vdec's, plus what the encoder driver
# uses (libion_mtk, libion — src/venc_ion.c declares their entry points as
# externs).
LOCAL_PATH := $(call my-dir)
VENC_ROOT := $(patsubst %/,%,$(dir $(LOCAL_PATH)))
VENC_INCLUDES := $(LOCAL_PATH)/include
VDEC_ROOT := $(VENC_ROOT)/vdec

# The venc component needs the vdec component: the service binary carries
# both components (see the header comment), so a build that lists venc
# without vdec has no decoder driver to link.
ifeq ($(origin MTKOSS_BUILD_COMPONENTS),undefined)
VENC_VDEC_BUILT := 1
else
VENC_VDEC_BUILT := $(filter vdec,$(MTKOSS_BUILD_COMPONENTS))
endif
ifeq ($(VENC_VDEC_BUILT),)
$(error mtk-oss venc: the c2 service carries the vdec decoder too; add vdec to MTKOSS_BUILD_COMPONENTS (and to MTKOSS_COMPONENTS)")
endif

# The open encoder driver, linked into the service below.
include $(CLEAR_VARS)
LOCAL_MODULE := libmtkoss_venc
LOCAL_MODULE_TAGS := optional
LOCAL_MULTILIB := 32
LOCAL_SRC_FILES := \
    src/venc_drv.c \
    src/venc_reg.c \
    src/venc_ion.c \
    src/venc_rcpu.c \
    src/venc_header.c
LOCAL_C_INCLUDES := $(VENC_INCLUDES) $(LOCAL_PATH)/src $(MTKOSS_PLATFORM_DIR)
LOCAL_STATIC_LIBRARIES := libmtkoss_config libmtkoss_blob
LOCAL_CFLAGS := -std=c17 -Wall -Wextra -Werror -fvisibility=hidden
include $(BUILD_STATIC_LIBRARY)

# The Codec2 service with both components.  The library set is the one
# components/vdec/Android.mk documents for its own service (the tree's
# "libcodec2-hidl-defaults" spelled out), plus libion_mtk and libion for the
# encoder driver's buffers.
include $(CLEAR_VARS)
LOCAL_MODULE := android.hardware.media.c2@1.1-service.mtkoss
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := EXECUTABLES
LOCAL_MODULE_PATH := $(TARGET_OUT)/bin
LOCAL_MULTILIB := 32
LOCAL_SRC_FILES := \
    src/c2/service.cpp \
    src/c2/MtkossStore.cpp \
    src/c2/C2MtkossAvcEnc.cpp \
    src/c2/MtkossVenCore.cpp \
    ../vdec/src/c2/C2MtkossAvcDec.cpp \
    ../vdec/src/c2/MtkossAvcCore.cpp \
    ../vdec/src/c2/MtkossIonPool.cpp \
    ../vdec/src/c2/mtkoss_detile.c
LOCAL_C_INCLUDES := \
    $(VENC_INCLUDES) \
    $(LOCAL_PATH)/src \
    $(LOCAL_PATH)/src/c2 \
    $(VDEC_ROOT)/include \
    $(VDEC_ROOT)/src/c2 \
    $(VDEC_ROOT)/src/drv
LOCAL_SHARED_LIBRARIES := \
    android.hardware.media.c2@1.0 \
    android.hardware.media.c2@1.1 \
    libavservices_minijail \
    libbase \
    libbinder \
    libcodec2 \
    libcodec2_hidl@1.0 \
    libcodec2_hidl@1.1 \
    libcodec2_soft_common \
    libcodec2_vndk \
    libcutils \
    libhidlbase \
    libion \
    libion_mtk \
    liblog \
    libsfplugin_ccodec_utils \
    libstagefright_foundation \
    libutils
LOCAL_STATIC_LIBRARIES := libmtkoss_venc libvcodecdrv_h264 libmtkoss_config libmtkoss_blob
LOCAL_CFLAGS := -Wall -Wextra -Werror
LOCAL_CPPFLAGS := -std=c++17
LOCAL_CONLYFLAGS := -std=c17
include $(BUILD_EXECUTABLE)

# The component list the framework reads, the init script, the manifest
# fragment that declares the store and the seccomp policy the service enters.
# Same module names as components/vdec's — this file's versions replace them
# when both components are built (its media_codecs fragment adds the encoder
# entry; the rest are identical in content).
include $(CLEAR_VARS)
LOCAL_MODULE := media_codecs_mtkoss.xml
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := ETC
LOCAL_MODULE_PATH := $(TARGET_OUT)/etc
LOCAL_SRC_FILES := configs/$(LOCAL_MODULE)
include $(BUILD_PREBUILT)

include $(CLEAR_VARS)
LOCAL_MODULE := init.mtkoss.c2.rc
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := ETC
LOCAL_MODULE_PATH := $(TARGET_OUT)/etc/init
LOCAL_SRC_FILES := configs/$(LOCAL_MODULE)
include $(BUILD_PREBUILT)

include $(CLEAR_VARS)
LOCAL_MODULE := manifest_media_c2_mtkoss.xml
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := ETC
LOCAL_MODULE_PATH := $(TARGET_OUT_VENDOR)/etc/vintf/manifest
LOCAL_SRC_FILES := configs/$(LOCAL_MODULE)
include $(BUILD_PREBUILT)

include $(CLEAR_VARS)
LOCAL_MODULE := android.hardware.media.c2@1.1-mtkoss-seccomp-policy
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := ETC
LOCAL_MODULE_PATH := $(TARGET_OUT)/etc/seccomp_policy
LOCAL_SRC_FILES := configs/$(LOCAL_MODULE)
include $(BUILD_PREBUILT)

# The phone test tool (tools/ct07_venctest.cpp): encodes synthetic frames
# to an .h264 file on the device, where the RCPU actually runs — the
# emulated kernel cannot (tests/run.sh header).  Not in component.mk's
# package list: the owner builds and installs it when needed
# (mmm components/venc, or add ct07_venctest to PRODUCT_PACKAGES); NOTES.md
# describes the run and what to compare.
include $(CLEAR_VARS)
LOCAL_MODULE := ct07_venctest
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := EXECUTABLES
LOCAL_MODULE_PATH := $(TARGET_OUT)/bin
LOCAL_MULTILIB := 32
LOCAL_SRC_FILES := \
    tools/ct07_venctest.cpp \
    src/c2/MtkossVenCore.cpp
LOCAL_C_INCLUDES := $(VENC_INCLUDES) $(LOCAL_PATH)/src $(LOCAL_PATH)/src/c2
LOCAL_SHARED_LIBRARIES := liblog libion libion_mtk
LOCAL_STATIC_LIBRARIES := libmtkoss_venc libmtkoss_config libmtkoss_blob
LOCAL_CFLAGS := -Wall -Wextra -Werror
LOCAL_CPPFLAGS := -std=c++17
include $(BUILD_EXECUTABLE)
