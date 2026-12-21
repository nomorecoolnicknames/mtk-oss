# SPDX-License-Identifier: Apache-2.0
# Read by mtk-oss.mk: what the device installs when it lists this component.
#
# This component is mostly verdicts and removal evidence (README.md, SPEC.md,
# REMOVED.md, NOTES.md, tests/run.sh).  The only module it builds is the
# libmatv_cust stub; the rest of the removals are device-tree changes that
# REMOVED.md lists, gated here by variables so a port opts in deliberately.

MTKOSS_mmclean_PACKAGES := libmatv_cust

# The stub replaces the inert stock mobile-TV library.
MTKOSS_mmclean_REPLACES := lib/libmatv_cust.so

# Drop the closed OMX stack and the blobs that only it loads.  Preconditions
# (REMOVED.md section 1): the device manifest no longer declares
# android.hardware.media.omx (or vendor.media.omx=0), the stock
# etc/media_codecs*.xml and etc/mtk_omx_core.cfg entries are out of
# proprietary-files.txt, and the MtkCodecService service line is out of the
# init rc.  libvcodecdrv.so, libvcodec_utility.so, libvcodec_oal.so,
# libvcodec_cap.so and the hard-linked codec libs stay: the closed camera's
# libdpframework.so links them (SPEC.md section 5).
ifeq ($(MTKOSS_MMCLEAN_DROP_OMX),1)
MTKOSS_mmclean_REPLACES += \
    bin/MtkCodecService \
    etc/media_codecs.xml \
    etc/media_codecs_mediatek_audio.xml \
    etc/media_codecs_mediatek_video.xml \
    etc/media_codecs_performance.xml \
    etc/mtk_omx_core.cfg \
    lib/libBnMtkCodec.so \
    lib/libMtkOmxAdpcmDec.so \
    lib/libMtkOmxAdpcmEnc.so \
    lib/libMtkOmxAlacDec.so \
    lib/libMtkOmxApeDec.so \
    lib/libMtkOmxCore.so \
    lib/libMtkOmxFlacDec.so \
    lib/libMtkOmxG711Dec.so \
    lib/libMtkOmxGsmDec.so \
    lib/libMtkOmxMp3Dec.so \
    lib/libMtkOmxRawDec.so \
    lib/libMtkOmxVdecEx.so \
    lib/libMtkOmxVenc.so \
    lib/libMtkOmxVorbisEnc.so \
    lib/libHEVCdec_sa.ca7.android.so \
    lib/libJpgDecPipe.so \
    lib/libmhalImageCodec.so \
    lib/libmmprofile.so \
    lib/libstagefrighthw.so \
    lib/libSwJpgCodec.so \
    lib/libvp9dec_sa.ca7.so \
    lib/liblic_divx.so \
    lib/liblic_s263.so
endif

# Drop the mobile-TV daemon and the mmprofile logger daemon.  Preconditions
# (REMOVED.md sections 2 and 4): no init rc starts them (none does today).
# bin/mmp talks to the kernel debugfs directly and links no mmprofile library,
# so the two daemons are independent of the library drops above.
ifeq ($(MTKOSS_MMCLEAN_DROP_DAEMONS),1)
MTKOSS_mmclean_REPLACES += bin/matv bin/mmp
endif

# Drop the Widevine L3 libraries.  Nothing loads them on Android 11: the
# drm@1.0 service scans only /vendor/lib/mediadrm (SPEC.md section 7).  Keep
# them closed instead if the owner wants Widevine L3; no open replacement
# exists and this project does not reverse DRM.
ifeq ($(MTKOSS_MMCLEAN_DROP_WVDRM),1)
MTKOSS_mmclean_REPLACES += vendor/lib/libWVStreamControlAPI_L3.so vendor/lib/libwvdrm_L3.so
endif

# Drop libgui_ext.so and its never-started daemon.  Preconditions
# (REMOVED.md section 3): the OMX stack is dropped (MTKOSS_MMCLEAN_DROP_OMX=1)
# and the open hwc component replaces the stock hwcomposer.mt6737t.so, which
# is the last staying loader.  bin/guiext-server links libgui_ext.so, so the
# two leave together.
ifeq ($(MTKOSS_MMCLEAN_DROP_GUIEXT),1)
MTKOSS_mmclean_REPLACES += lib/libgui_ext.so bin/guiext-server
endif

MTKOSS_mmclean_REQUIRES :=
