# SPDX-License-Identifier: Apache-2.0
# Read by mtk-oss.mk: what the device installs when it lists this component.
#
# Nothing is replaced yet: the stock camera libraries stay where they are, and this library is
# installed beside them for the HAL work that follows. When the HAL itself is replaced, the stock
# files go into MTKOSS_camera_REPLACES (lib/hw/camera.mt6737t.so and the libcam* set). The preview pipe
# neither allocates memory nor maps it for the DMA engine: the HAL that drives it hands in buffers it
# got from the graphics and media components, so nothing here depends on them.
MTKOSS_camera_PACKAGES := libmtkoss_camera isp-dump
MTKOSS_camera_REPLACES :=
MTKOSS_camera_REQUIRES :=
