# SPDX-License-Identifier: Apache-2.0
# Read by mtk-oss.mk: what the device installs when it lists this component.
MTKOSS_nvram_PACKAGES := \
    libcustom_nvram \
    libnvram \
    libnvram_platform \
    libnvram_sec \
    libnvram_daemon_callback \
    libnvramagentclient \
    nvram_daemon \
    nvram_agent_binder \
    libfile_op \
    libhwm
MTKOSS_nvram_REPLACES := \
    lib/libcustom_nvram.so \
    lib/libnvram.so \
    lib/libnvram_platform.so \
    lib/libnvram_sec.so \
    lib/libnvram_daemon_callback.so \
    lib/libnvramagentclient.so \
    bin/nvram_daemon \
    bin/nvram_agent_binder \
    lib/libfile_op.so \
    lib/libhwm.so
MTKOSS_nvram_REQUIRES :=
