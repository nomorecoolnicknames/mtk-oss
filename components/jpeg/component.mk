# SPDX-License-Identifier: Apache-2.0
# Read by mtk-oss.mk: what the device installs when it lists this component.
#
# Nothing is replaced yet: the stock JPEG libraries stay where they are. libJpgEncPipe.so cannot be
# swapped while libcam.iopipe.so and the other closed camera libraries still import its C++
# JpgEncHal class (NOTES.md); the open camera HAL is what makes the replacement possible. The
# library is installed beside the stock set for the HAL to use.
MTKOSS_jpeg_PACKAGES := libmtkoss_jpeg
MTKOSS_jpeg_REPLACES :=
MTKOSS_jpeg_REQUIRES :=
