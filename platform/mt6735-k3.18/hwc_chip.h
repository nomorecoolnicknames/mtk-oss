// SPDX-License-Identifier: Apache-2.0
/*
 * Chip information proc node read by the stock composer at start-up.
 * drivers/misc/mediatek/chip/mt_chip_common.c:60-61 names hw_code,
 * :73-78 prints it as %04X, and :120-133 creates /proc/chip/hw_code.
 */
#pragma once

#define HWC_CHIP_HW_CODE_PATH "/proc/chip/hw_code"
#define HWC_CHIP_HW_CODE_FMT "%04X"
