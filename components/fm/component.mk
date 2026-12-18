# SPDX-License-Identifier: Apache-2.0
# Read by mtk-oss.mk: what the device installs when it lists this component.
MTKOSS_fm_PACKAGES := libfmcust \
    $(if $(wildcard packages/apps/FMRadio/jni/fmr/Android.mk),,libfmjni)
MTKOSS_fm_REPLACES := lib/libfmcust.so lib/libfmjni.so
MTKOSS_fm_REQUIRES :=
