// SPDX-License-Identifier: Apache-2.0
/* Android framework property names and AIDs shared by the MediaTek
 * connectivity userspace on the MT6735/MT6737 family. */
#pragma once

/* Properties read and written by the loader, launcher and BT vendor library
 * (SPEC.md sections 5, 11, 13, 17, 20). */
#define CONNECTIVITY_PROP_CHIP_ID "persist.mtk.wcn.combo.chipid"
#define CONNECTIVITY_PROP_DRIVER_READY "service.wcn.driver.ready"
#define CONNECTIVITY_PROP_COREDUMP_MODE "service.wcn.coredump.mode"
#define CONNECTIVITY_PROP_BUILD_TYPE "ro.build.type"
#define CONNECTIVITY_PROP_NVRAM_READY "service.nvram_init"
#define CONNECTIVITY_PROP_BT_SYSLOG "persist.bt.syslog.enable"

/* Android AIDs passed literally to chown() by the stock loader
 * (bionic android_filesystem_config.h: AID_SYSTEM=1000, AID_SHELL=2000;
 * stock wmt_loader 0x7d0/0x3e8, SPEC.md section 4.5). */
#define CONNECTIVITY_AID_SHELL 2000
#define CONNECTIVITY_AID_SYSTEM 1000
