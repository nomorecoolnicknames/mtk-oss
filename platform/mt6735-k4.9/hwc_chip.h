// SPDX-License-Identifier: Apache-2.0
/*
 * Chip information proc node read by the stock composer at start-up.
 *
 * 4.9 kernel: the driver file was renamed (3.18 drivers/misc/mediatek/chip/
 * mt_chip_common.c -> 4.9 drivers/misc/mediatek/chip/mtk_chip_common.c).
 * /proc/chip/hw_code is still created: the "chip" proc directory at
 * mtk_chip_common.c:140 (proc_mkdir_data("chip", ...)), the "hw_code" entry
 * at mtk_chip_common.c:75 and proc_create_data at mtk_chip_common.c:150.
 * It is printed as %04X: hex2str at mtk_chip_common.c:54 and the per-entry
 * seq_printf(s, "%04X\n", ...) at mtk_chip_common.c:92.
 *
 * The VALUE is not a compile-time constant on this kernel line:
 * drivers/misc/mediatek/chip/mt6735/mt_chip.c:80-84 reads the APHW_CODE
 * register of the "mediatek,chipid" device-tree node and falls back to
 * C_UNKNOWN_CHIP_ID (0x0000FFFF, drivers/misc/mediatek/chip/
 * mtk_chip_common.h:21) when the node is absent. Which value a given unit
 * reports is settled by reading /proc/chip/hw_code on the device.
 */
#pragma once

#define HWC_CHIP_HW_CODE_PATH "/proc/chip/hw_code"
#define HWC_CHIP_HW_CODE_FMT "%04X"
