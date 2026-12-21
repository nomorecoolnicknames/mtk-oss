// SPDX-License-Identifier: Apache-2.0
/*
 * Other kernel device nodes the stock display stack and its libraries open.
 * Values from the 4.9 kernel tree.
 */
#pragma once

/* drivers/android/binder.c:200 takes the device list from
 * CONFIG_ANDROID_BINDER_DEVICES and init_binder_device()
 * (binder.c:6899-6916) misc_register()s one device per name
 * (misc_register at binder.c:6916);
 * arch/arm64/configs/m5c_defconfig:3491 sets
 * CONFIG_ANDROID_BINDER_DEVICES="binder,hwbinder,vndbinder", so the first
 * node is /dev/binder. Same list as the 3.18 line. */
#define HWC_BINDER_DEVICE "/dev/binder"

/* CMDQ v2 is the variant built for this platform
 * (drivers/misc/mediatek/cmdq/Makefile:17-19 maps "mt6735" to v2/).
 * drivers/misc/mediatek/cmdq/v2/cmdq_def.h:19 defines
 * CMDQ_DRIVER_DEVICE_NAME "mtk_cmdq"; v2/cmdq_driver.c:1230-1232 does
 * class_create()+device_create() with that name, giving /dev/mtk_cmdq
 * (a /proc/mtk_cmdq node is also created at v2/cmdq_driver.c:1262).
 * 3.18 cited the v1 paths (cmdq_def.h:6, cmdq_driver.c:927-928); the
 * device name is unchanged. */
#define HWC_CMDQ_DEVICE "/dev/mtk_cmdq"
