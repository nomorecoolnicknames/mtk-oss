// SPDX-License-Identifier: Apache-2.0
/*
 * Other kernel device nodes the stock display stack and its libraries open.
 * Values from the 3.18 kernel tree.
 */
#pragma once

/* binder.c:5845 names each misc device from CONFIG_ANDROID_BINDER_DEVICES;
 * arch/arm64/configs/ct07_go_defconfig:422 sets "binder,hwbinder,vndbinder". */
#define HWC_BINDER_DEVICE "/dev/binder"

/* cmdq_def.h:6 CMDQ_DRIVER_DEVICE_NAME and cmdq_driver.c:927-928 device_create */
#define HWC_CMDQ_DEVICE "/dev/mtk_cmdq"
