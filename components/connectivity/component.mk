# SPDX-License-Identifier: Apache-2.0
# Read by mtk-oss.mk: what the device installs when it lists this component.
MTKOSS_connectivity_PACKAGES := wmt_loader 6620_launcher libbt-vendor
MTKOSS_connectivity_REPLACES := \
    bin/wmt_loader \
    bin/6620_launcher \
    lib/libbt-vendor.so \
    lib/libbluetooth_mtk.so
MTKOSS_connectivity_REQUIRES := nvram
