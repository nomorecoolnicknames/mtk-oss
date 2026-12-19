# SPDX-License-Identifier: Apache-2.0
# Read by mtk-oss.mk: what the device installs when it lists this component.
#
# The Codec2 service carries the open H.264 driver inside it, so nothing stock
# is replaced and no closed video library is needed at run time: the phone's
# libvcodecdrv.so and libvcodec_utility.so stay on the device for the other
# codecs and for the camera's libdpframework, which links them (NOTES.md).
MTKOSS_vdec_PACKAGES := \
    android.hardware.media.c2@1.1-service.mtkoss \
    android.hardware.media.c2@1.1-mtkoss-seccomp-policy \
    media_codecs_mtkoss.xml \
    init.mtkoss.c2.rc \
    manifest_media_c2_mtkoss.xml

# A device that replaces the whole closed video stack asks for it.  This
# replaces libvcodecdrv.so and libvcodec_utility.so, so every codec then goes
# through the open libraries: H.264 decodes, the formats this component does not
# implement do not (SPEC.md 5.4 and 7.9).  Enable it only on
# a device that needs nothing but H.264.
ifeq ($(MTKOSS_VDEC_REPLACE_VCODEC),1)
MTKOSS_vdec_PACKAGES += libvcodecdrv libvcodec_utility
endif

MTKOSS_vdec_REPLACES :=
ifneq ($(MTKOSS_VDEC_REPLACE_VCODEC),)
ifneq ($(MTKOSS_VDEC_REPLACE_VCODEC),0)
MTKOSS_vdec_REPLACES := lib/libvcodecdrv.so lib/libvcodec_utility.so
endif
endif

MTKOSS_vdec_REQUIRES :=
