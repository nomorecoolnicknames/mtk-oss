# SPDX-License-Identifier: Apache-2.0
# Read by mtk-oss.mk: what the device installs when it lists this component.
MTKOSS_audio_PACKAGES := audio.primary.$(MTKOSS_PLATFORM)
MTKOSS_audio_REPLACES := lib/hw/audio.primary.$(MTKOSS_PLATFORM).so
MTKOSS_audio_REQUIRES := nvram
