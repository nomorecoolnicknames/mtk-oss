# SPDX-License-Identifier: Apache-2.0
# Read by mtk-oss.mk: what the device installs when it lists this component.
#
# The open H.264 encoder: the Codec2 component c2.mtkoss.avc.encoder and the
# service that carries it, which also carries c2.mtkoss.avc.decoder when the
# vdec component is built (components/venc/Android.mk defines the service
# binary in that case and components/vdec/Android.mk leaves its own out — one
# store instance, so the package list below names the same modules vdec's
# component.mk names; a device listing both components gets them once).
#
# The RCPU firmware image the driver needs is NOT installed by this component:
# the driver reads it at run time from the phone's own stock libvcodecdrv.so
# and refuses to start if the SHA-256 in devices/*/venc/venc.conf does not
# match (SPEC.md 4b), the same pattern as components/gnss.
MTKOSS_venc_PACKAGES := \
    android.hardware.media.c2@1.1-service.mtkoss \
    android.hardware.media.c2@1.1-mtkoss-seccomp-policy \
    media_codecs_mtkoss.xml \
    init.mtkoss.c2.rc \
    manifest_media_c2_mtkoss.xml

# No stock file is left out of the image by this component: the stock
# libMtkOmxVenc.so also encodes MPEG-4/H.263, which stay closed, and the
# stock libvcodecdrv.so is still needed at run time as the RCPU image source
# (above) and by the camera.  Replacing the OMX.MTK.VIDEO.ENCODER.AVC role
# with c2.mtkoss.avc.encoder is a device-tree change (drop the stock entry
# from its media_codecs XML), not a file this component removes.
MTKOSS_venc_REPLACES :=

# The service binary links the decoder component of components/vdec
# (components/venc/Android.mk), so a device that lists venc must list vdec
# too.
MTKOSS_venc_REQUIRES := vdec
