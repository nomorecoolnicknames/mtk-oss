# SPDX-License-Identifier: Apache-2.0
# Read by mtk-oss.mk: what the device installs when it lists this component.
#
# The open libmtk_drvb replaces the stock blob one for one: same soname,
# same 42 exported symbols (SPEC.md section 2), so every stock user that
# still ships after the components/mmclean OMX drop keeps resolving
# (21 DT_NEEDED users: the audio effect libs, libcamalgo, libvcodec*,
# libmtksqlite3_android, mobile_log_d and, unless the open mdinit part is
# enabled, the stock ccci_mdinit).
MTKOSS_drvb_PACKAGES := libmtk_drvb

MTKOSS_drvb_REPLACES := lib/libmtk_drvb.so

MTKOSS_drvb_REQUIRES :=
