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
LOCAL_SRC_FILES := src/sensor.c src/isp.c src/pipe.c src/program.c
LOCAL_C_INCLUDES := $(LOCAL_PATH)/src $(MTKOSS_PLATFORM_DIR)
LOCAL_SHARED_LIBRARIES := libc
LOCAL_CFLAGS := -std=c11 -Wall -Werror -Wno-unused-parameter
include $(BUILD_SHARED_LIBRARY)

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
