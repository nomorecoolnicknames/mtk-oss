// SPDX-License-Identifier: Apache-2.0
/* Android framework property names and AIDs shared by the MediaTek
 * connectivity userspace on the MT6735/MT6737 family, 4.9 kernel line.
 *
 * These are userspace ABI (stock loader / launcher / BT vendor library,
 * components/connectivity/SPEC.md sections 5, 11, 13, 17, 20); they are not
 * read or written by any kernel driver on either kernel line, so no kernel
 * file:line citation exists. Values are carried over unchanged from the
 * 3.18 header; they would be settled by re-analysis of the stock
 * userspace binaries (SPEC.md). */
#pragma once

/* Properties read and written by the loader, launcher and BT vendor library
 * (SPEC.md sections 5, 11, 13, 17, 20). On the 4.9 line the value written to
 * CONNECTIVITY_PROP_CHIP_ID originates from COMBO_IOCTL_GET_SOC_CHIP_ID,
 * which returns 0x0335 on this platform (see connectivity_detect.h). */
#define CONNECTIVITY_PROP_CHIP_ID "persist.mtk.wcn.combo.chipid"
#define CONNECTIVITY_PROP_DRIVER_READY "service.wcn.driver.ready"
#define CONNECTIVITY_PROP_COREDUMP_MODE "service.wcn.coredump.mode"
#define CONNECTIVITY_PROP_BUILD_TYPE "ro.build.type"
#define CONNECTIVITY_PROP_NVRAM_READY "service.nvram_init"
#define CONNECTIVITY_PROP_BT_SYSLOG "persist.bt.syslog.enable"

/* Android AIDs passed literally to chown() by the stock loader
 * (bionic android_filesystem_config.h: AID_SYSTEM=1000, AID_SHELL=2000;
 * stock wmt_loader, SPEC.md section 4.5). Userspace constants, not kernel
 * source. */
#define CONNECTIVITY_AID_SHELL 2000
#define CONNECTIVITY_AID_SYSTEM 1000
