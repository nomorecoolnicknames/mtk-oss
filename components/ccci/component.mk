# SPDX-License-Identifier: Apache-2.0
# Read by mtk-oss.mk: what the device installs when it lists this component.
MTKOSS_ccci_PACKAGES := ccci_fsd ccci_mdinit muxreport md_ctrl gsm0710muxd libccci_util
MTKOSS_ccci_REPLACES := bin/ccci_fsd bin/ccci_mdinit bin/muxreport bin/md_ctrl bin/gsm0710muxd lib/libccci_util.so
MTKOSS_ccci_REQUIRES := nvram
