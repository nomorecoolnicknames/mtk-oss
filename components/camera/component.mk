# SPDX-License-Identifier: Apache-2.0
# Read by mtk-oss.mk: what the device installs when it lists this component.
#
# Nothing is replaced yet: the stock camera libraries stay where they are, and this library is
# installed beside them for the HAL work that follows. When the HAL itself is replaced, the stock
# files go into MTKOSS_camera_REPLACES (lib/hw/camera.mt6737t.so and the libcam* set). The preview pipe
# neither allocates memory nor maps it for the DMA engine: the HAL that drives it hands in buffers it
# got from the graphics and media components, so nothing here depends on them.
#
# The open HAL module (camera.$(TARGET_BOARD_PLATFORM), Android.mk) is built but not installed: it
# is feature-incomplete against the stock module (no recording, no auto focus, no preview
# callbacks, sub sensor unimplemented) and has never run on a phone, so installing it today would
# regress the camera app. Its DMA buffer source is the device one (ION + /proc/m4u,
# src/hal_bufsrc_ion.c), differential-tested against the stock libcamdrv.so (tests/run.sh §2d).
# NOTES.md lists exactly what is missing before camera.$(TARGET_BOARD_PLATFORM) can join PACKAGES
# and lib/hw/camera.$(TARGET_BOARD_PLATFORM).so can join REPLACES.
#
# REQUIRES graphics (the HAL links libion_mtk from components/graphics) and jpeg (libmtkoss_jpeg).
MTKOSS_camera_PACKAGES := libmtkoss_camera isp-dump
MTKOSS_camera_REPLACES :=
MTKOSS_camera_REQUIRES := graphics jpeg
