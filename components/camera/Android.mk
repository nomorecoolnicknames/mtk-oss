# SPDX-License-Identifier: Apache-2.0
# Camera control for the MT6735/MT6737 family: sensor power, identity and mode through the kernel's
# imgsensor driver, the /dev/camera-isp device itself, and the pass-1 preview pipe on top of both. The
# module register values and tuning tables the closed libraries hold arrive as a data file at run time
# (see SPEC.md §8 and NOTES.md).
#
# The library needs nothing from the phone's binaries at build time; the sensor table and the ioctl
# constants of the stock libraries are read at *test* time by tools/camera-extract.py, so a phone
# whose blobs differ is caught by its own tests rather than by a silent build.
LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)
LOCAL_MODULE := libmtkoss_camera
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_CLASS := SHARED_LIBRARIES
LOCAL_MODULE_PATH := $(TARGET_OUT)/lib
# The ABI it speaks is the 32-bit one: the structures carry 4-byte pointers and the sizes inside the
# ioctl numbers are the 32-bit sizes.
LOCAL_MULTILIB := 32
LOCAL_SRC_FILES := src/sensor.c src/isp.c src/pipe.c src/program.c src/threea.c \
    src/hal_convert.c
LOCAL_C_INCLUDES := $(LOCAL_PATH)/src $(MTKOSS_PLATFORM_DIR)
LOCAL_SHARED_LIBRARIES := libc
LOCAL_CFLAGS := -std=c11 -Wall -Werror -Wno-unused-parameter
include $(BUILD_SHARED_LIBRARY)

# The open camera HAL: a legacy HAL1 module that drops into the camera.$(TARGET_BOARD_PLATFORM).so
# slot (SPEC.md §13). Its DMA buffers come from the device buffer source (src/hal_bufsrc_ion.c):
# ION multimedia-heap allocations with M4U MVAs and the camera port configs, the sequence the
# differential test compares against the stock libcamdrv.so (run.sh §2d, SPEC.md §14).
# It is deliberately NOT in MTKOSS_camera_PACKAGES yet: the HAL is feature-incomplete against the
# stock module (no recording, no auto focus, no preview callbacks) and has never run on a phone, so
# installing it today would regress the camera app. NOTES.md lists exactly what is missing before
# camera.$(TARGET_BOARD_PLATFORM) can join PACKAGES and lib/hw/camera.$(TARGET_BOARD_PLATFORM).so
# can join REPLACES in component.mk.
# Built only when the board asks for it (MTKOSS_CAMERA_HAL := true in BoardConfig.mk), because
# the module name is the stock HAL slot and would clash with the stock file copied into the image.
# It also needs the graphics component for libion_mtk, so a board that sets MTKOSS_BUILD_COMPONENTS
# must list graphics next to camera.
ifeq ($(MTKOSS_CAMERA_HAL),true)
include $(CLEAR_VARS)
LOCAL_MODULE := camera.$(TARGET_BOARD_PLATFORM)
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_RELATIVE_PATH := hw
LOCAL_MULTILIB := 32
LOCAL_SRC_FILES := src/hal.c src/hal_bufsrc_ion.c src/hal_exif.c
# Two tree include dirs are needed, and the harness toolchain adds the first implicitly, which is
# how a missing one would otherwise go unnoticed until the ROM build: <system/camera.h> and
# <system/graphics.h> live in system/core/libsystem/include, and hardware/camera_common.h pulls in
# <system/camera_vendor_tags.h>, which lives in system/media/camera/include.
LOCAL_C_INCLUDES := $(LOCAL_PATH)/src $(MTKOSS_PLATFORM_DIR) \
    $(MTKOSS_ROOT)/common/config $(MTKOSS_ROOT)/components/jpeg/src \
    system/core/libsystem/include system/media/camera/include
LOCAL_SHARED_LIBRARIES := libmtkoss_camera libmtkoss_jpeg libion_mtk libhardware libc
LOCAL_STATIC_LIBRARIES := libmtkoss_config
LOCAL_CFLAGS := -std=c11 -Wall -Werror -Wno-unused-parameter
include $(BUILD_SHARED_LIBRARY)
endif

# isp-dump: the tool the maintainer runs on the phone to capture the ISP registers (tools/isp-dump.c).
# A static binary with no libc and its own entry point, so it runs whatever state the ROM's linker and
# /system/lib are in. It reads registers and writes files: nothing here programs the hardware.
# The harness build of the same source is components/camera/tools/build.sh.
include $(CLEAR_VARS)
LOCAL_MODULE := isp-dump
LOCAL_MODULE_TAGS := optional
LOCAL_MODULE_PATH := $(TARGET_OUT_OPTIONAL_EXECUTABLES)
LOCAL_MULTILIB := 32
LOCAL_SRC_FILES := tools/isp-dump.c
LOCAL_C_INCLUDES := $(MTKOSS_PLATFORM_DIR)
LOCAL_CFLAGS := -std=c11 -Wall -Wextra -Werror -Wno-unused-parameter -ffreestanding \
    -fno-builtin -fno-stack-protector -fno-asynchronous-unwind-tables
# No crt objects and no libc: the tool defines _start itself (tools/isp-dump.c), which is also why it
# links no static libraries. LOCAL_NO_CRT drops crtbegin_static/crtend, and the empty
# LOCAL_STATIC_LIBRARIES keeps libc out of the link.
LOCAL_NO_CRT := true
LOCAL_LDFLAGS := -static -Wl,-e,_start -Wl,--build-id=none
LOCAL_FORCE_STATIC_EXECUTABLE := true
LOCAL_STATIC_LIBRARIES :=
include $(BUILD_EXECUTABLE)
