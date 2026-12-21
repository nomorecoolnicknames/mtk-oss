# SPDX-License-Identifier: Apache-2.0
# The open H.264 decode path of the phone's video stack:
#
#   libvcodecdrv_h264  the open driver: the eVDecDrv* interface, its H.264
#                      parser, its register program and its ION buffers
#                      (src/drv).  It is a static library, linked into the
#                      Codec2 service, so the service needs no closed decoder
#                      library at run time.
#   libvcodecdrv       the same sources as a drop-in replacement for the stock
#                      libvcodecdrv.so, for a device that replaces the whole
#                      closed video stack.  Not installed by default: the other
#                      codecs and the camera's libdpframework link the stock
#                      one (component.mk).
#   libvcodec_utility  the command engine, bit reader and memory manager the
#                      stock driver calls; H.264 only.  Also opt-in.
#   c2.mtkoss.avc.decoder  the Codec2 component and its service.
#
# The device has a 32-bit userspace, so everything here is 32-bit.
#
# Every module this file depends on was checked against the Android 11 tree:
# its kind (shared/static/headers) and whether a module in the /system image may
# link it.  NOTES.md section 2 has the table and the file:line evidence.
LOCAL_PATH := $(call my-dir)
VDEC_ROOT := $(patsubst %/,%,$(dir $(patsubst %/,%,$(dir $(LOCAL_PATH)))))
VDEC_INCLUDES := $(LOCAL_PATH)/include

# Defined only when they replace the stock files (component.mk): the stock
# copies are installed at the same paths otherwise.
ifeq ($(MTKOSS_VDEC_REPLACE_VCODEC),1)
include $(CLEAR_VARS)
LOCAL_MODULE := libvcodec_utility
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := SHARED_LIBRARIES
LOCAL_MODULE_PATH := $(TARGET_OUT)/lib
LOCAL_MULTILIB := 32
LOCAL_SRC_FILES := \
    src/hal/vcodec_hal.c \
    src/hal/vcodec_val.c \
    src/hal/vcodec_bits.c \
    src/hal/vcodec_mem.c
LOCAL_C_INCLUDES := $(VDEC_INCLUDES)
LOCAL_SHARED_LIBRARIES := liblog libcutils libion_mtk libion
LOCAL_CFLAGS := -std=c17 -Wall -Wextra -Werror -fvisibility=hidden
include $(BUILD_SHARED_LIBRARY)
endif

# The open driver, linked into the service below.
include $(CLEAR_VARS)
LOCAL_MODULE := libvcodecdrv_h264
LOCAL_MODULE_TAGS := optional
LOCAL_MULTILIB := 32
LOCAL_SRC_FILES := \
    src/drv/h264_drv.c \
    src/drv/h264_pic.c \
    src/drv/h264_parse.c \
    src/drv/vdec_ion.c
LOCAL_C_INCLUDES := $(VDEC_INCLUDES) $(LOCAL_PATH)/src/drv
LOCAL_HEADER_LIBRARIES := liblog_headers
LOCAL_CFLAGS := -std=c17 -Wall -Wextra -Werror -fvisibility=hidden
include $(BUILD_STATIC_LIBRARY)

# The same code as a shared library, for a device that installs it in place of
# the stock libvcodecdrv.so.  Only meaningful together with libvcodec_utility
# and for H.264 only (component.mk).
ifeq ($(MTKOSS_VDEC_REPLACE_VCODEC),1)
include $(CLEAR_VARS)
LOCAL_MODULE := libvcodecdrv
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := SHARED_LIBRARIES
LOCAL_MODULE_PATH := $(TARGET_OUT)/lib
LOCAL_MULTILIB := 32
LOCAL_SRC_FILES := \
    src/drv/h264_drv.c \
    src/drv/h264_pic.c \
    src/drv/h264_parse.c \
    src/drv/vdec_ion.c
LOCAL_C_INCLUDES := $(VDEC_INCLUDES) $(LOCAL_PATH)/src/drv
LOCAL_SHARED_LIBRARIES := libion_mtk libion liblog
LOCAL_CFLAGS := -std=c17 -Wall -Wextra -Werror -fvisibility=hidden
include $(BUILD_SHARED_LIBRARY)
endif

# When the venc component is built too, components/venc/Android.mk defines
# this service binary and the config modules below itself — its store carries
# the encoder next to the decoder, and two definitions of the same module
# name would collide.  MTKOSS_BUILD_COMPONENTS unset means every component is
# built.  The static driver library above stays defined either way: the
# venc service links it.
ifeq ($(origin MTKOSS_BUILD_COMPONENTS),undefined)
VDEC_VENC_BUILT := 1
else
VDEC_VENC_BUILT := $(filter venc,$(MTKOSS_BUILD_COMPONENTS))
endif
ifeq ($(VDEC_VENC_BUILT),)

# The Codec2 component and the service that carries it.
#
# It is a /system module, next to the blobs it replaces: the phone has one
# system image holding every MediaTek video library, and the open driver reaches
# the hardware through libion_mtk, which this repository installs as a /system
# library for the stock camera and gralloc (NOTES.md section 2).
include $(CLEAR_VARS)
LOCAL_MODULE := android.hardware.media.c2@1.1-service.mtkoss
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := EXECUTABLES
LOCAL_MODULE_PATH := $(TARGET_OUT)/bin
LOCAL_MULTILIB := 32
LOCAL_SRC_FILES := \
    src/c2/service.cpp \
    src/c2/MtkossStore.cpp \
    src/c2/MtkossAvcCore.cpp \
    src/c2/C2MtkossAvcDec.cpp \
    src/c2/MtkossIonPool.cpp \
    src/c2/mtkoss_detile.c
LOCAL_C_INCLUDES := $(VDEC_INCLUDES) $(LOCAL_PATH)/src/c2 $(LOCAL_PATH)/src/drv
# The tree's own Codec2 service (frameworks/av/media/codec2/hidl/services) takes
# its libraries from the "libcodec2-hidl-defaults" soong default; this is that
# set spelled out, plus what the component itself uses:
#   SimpleC2Component/SimpleInterface   libcodec2_soft_common (shared) and the
#                                       libsfplugin_ccodec_utils headers it
#                                       re-exports
#   C2Component, C2Config               libcodec2, libcodec2_vndk
#   ComponentStore                      libcodec2_hidl@1.1, libcodec2_hidl@1.0
#                                       and the c2@1.0/1.1 HIDL definitions
#   ProcessState, HidlTransportSupport  libbinder, libhidlbase
#   MediaDefs, AHandler, Mutexed        libstagefright_foundation
#   android-base/logging.h              libbase
#   the open driver's ION buffers       libion_mtk, libion
#   SetUpMinijail                       libavservices_minijail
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
LOCAL_STATIC_LIBRARIES := libvcodecdrv_h264
LOCAL_CFLAGS := -Wall -Wextra -Werror
LOCAL_CPPFLAGS := -std=c++17
LOCAL_CONLYFLAGS := -std=c17
include $(BUILD_EXECUTABLE)

# The component list the framework reads, the init script, the manifest fragment
# that declares the store and the seccomp policy the service enters.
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

# The store is a /system service, but it is a HIDL HAL: the fragment goes into
# the device manifest, which is /vendor/etc/vintf/manifest/*.xml
# (system/libvintf/VintfObject.cpp:255, :609-617) — hwservicemanager lists the
# instances of both manifests, framework and device, when the framework
# enumerates component stores (system/hwservicemanager/Vintf.cpp:87-104).
# Kati makes this module a vendor module because of the path
# (build/make/core/base_rules.mk:75-77); it has no dependencies of its own.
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

endif # VDEC_VENC_BUILT
