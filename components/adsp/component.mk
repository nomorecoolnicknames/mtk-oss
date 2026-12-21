# SPDX-License-Identifier: Apache-2.0
# Read by mtk-oss.mk: what the device installs when it lists this component.
#
# This component installs no code.  It removes the closed MediaTek audio
# processing libraries that only the stock audio HAL loaded; the open HAL
# (components/audio) links none of them (SPEC.md section 2).  The phony
# package below is only a marker so a device can list "adsp" in
# MTKOSS_COMPONENTS; the removal itself happens through MTKOSS_adsp_REPLACES,
# which mtk-oss.mk collects into MTKOSS_REPLACED_FILES for the vendor makefile
# to filter out of PRODUCT_COPY_FILES.
#
# Listing adsp without audio is a build error on purpose: with the stock HAL
# still in the image these libraries are loaded at dlopen() time (the HAL is
# linked BIND_NOW) and must stay.  SPEC.md section 2 has the loader table.
MTKOSS_adsp_PACKAGES := mtkoss-adsp

MTKOSS_adsp_REPLACES := \
    lib/libblisrc.so \
    lib/libblisrc32.so \
    lib/libbessound_hd_mtk.so \
    lib/libbessurround_mtk.so \
    lib/libaudiocompensationfilter.so \
    lib/libaudiocomponentengine.so \
    lib/libaudiocustparam.so \
    lib/libaudioresampler.so \
    lib/libcvsd_mtk.so \
    lib/libmsbc_mtk.so \
    lib/libmtklimiter.so \
    lib/libmtkshifter.so \
    lib/libspeech_enh_lib.so

MTKOSS_adsp_REQUIRES := audio
