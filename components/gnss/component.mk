# SPDX-License-Identifier: Apache-2.0
# Read by mtk-oss.mk: what the device installs when it lists this component.
# mnld replaces the stock daemon; libgnss_oss is the shared codec library.
#
# The stock daemon lives at /system/xbin/mnld in the phone's Android 6 system
# tree; the init service on a LineageOS 18.1 build may run it under another
# name (the recorded process calls itself "mnld.real").  If the service on your
# phone runs /system/bin/mnld.real, set the module name to mnld.real in
# components/gnss/Android.mk and list bin/mnld.real here instead.
MTKOSS_gnss_PACKAGES := mnld
MTKOSS_gnss_REPLACES := xbin/mnld
MTKOSS_gnss_REQUIRES :=
