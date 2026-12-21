// SPDX-License-Identifier: Apache-2.0
/* /dev/wmtdetect ABI, 4.9 kernel.
 * Kernel: drivers/misc/mediatek/connectivity/common/common_detect/
 * (wmt_detect.c, wmt_detect.h, sdio_detect.c, drv_init/common_drv_init.c)
 * and drivers/misc/mediatek/connectivity/common/conn_soc/mt6735/.
 */
#pragma once

#include <stdint.h>
#include <sys/ioctl.h>

/* wmt_detect.c:37 (WMT_DETECT_DEVICE_NAME "wmtdetect"), :301 (class_create),
 * :307 (device_create). 3.18 cited wmt_detect.c:36/:304; the driver moved
 * within the same directory between kernel lines. */
#define CONNECTIVITY_WMT_DETECT_DEV "/dev/wmtdetect"

/* wmt_detect.h:81-90 (WMT_IOC_MAGIC 'w' and the COMBO_IOCTL_* requests).
 * Identical to 3.18. Dispatch in wmt_detect.c:90-145: GET_CHIP_ID returns
 * mtk_wcn_wmt_chipid_query() as the ioctl return value (:91-97),
 * GET_SOC_CHIP_ID returns wmt_plat_get_soc_chipid() (:120-123); an unknown
 * request logs a warning and returns 0, NOT an error (:143-145). */
#define COMBO_IOCTL_GET_CHIP_ID _IOR('w', 0, int)
#define COMBO_IOCTL_SET_CHIP_ID _IOW('w', 1, int)
#define COMBO_IOCTL_EXT_CHIP_DETECT _IOR('w', 2, int)
#define COMBO_IOCTL_GET_SOC_CHIP_ID _IOR('w', 3, int)
#define COMBO_IOCTL_DO_MODULE_INIT _IOR('w', 4, int)
#define COMBO_IOCTL_MODULE_CLEANUP _IOR('w', 5, int)
#define COMBO_IOCTL_EXT_CHIP_PWR_ON _IOR('w', 6, int)
#define COMBO_IOCTL_EXT_CHIP_PWR_OFF _IOR('w', 7, int)
#define COMBO_IOCTL_DO_SDIO_AUDOK _IOR('w', 8, int)

/* External combo chip id that takes the retry path in the loader
 * (stock wmt_loader, components/connectivity/SPEC.md section 4.4).
 * Kernel anchors for the id itself: sdio_detect.c:39 (SDIO match table entry
 * {{SDIO_DEVICE(0x037A, 0x6630)}, 0x6630}), :178 and :226 (0x6630 special
 * cases), common_drv_init.c:92 (do_common_drv_init case 0x6630). */
#define CONNECTIVITY_EXT_COMBO_CHIP_ID 0x6630

/* Module-family ids used by the loader and launcher aliases
 * (components/connectivity/SPEC.md sections 4.5 and 11). Kernel anchors:
 * common_drv_init.c:101/:104/:105 list 0x6735, 0x6755, 0x6797 among the
 * do_soc_common_drv_init() chip ids (:95-105). */
#define CONNECTIVITY_CHIP_FAMILY_6735 0x6735
#define CONNECTIVITY_CHIP_FAMILY_6755 0x6755
#define CONNECTIVITY_CHIP_FAMILY_6797 0x6797

/* Chip-id aliases the loader applies before COMBO_IOCTL_DO_MODULE_INIT
 * (stock wmt_loader, components/connectivity/SPEC.md section 4.5). The alias
 * table itself is userspace loader behaviour, not kernel source; the raw
 * revision ids it maps are the SOC chip ids the kernel reports:
 * mtk_wcn_consys_hw.h:43-50 (PLATFORM_SOC_CHIP 0x0321/0x0335/0x0337 per
 * config) and wmt_core.c:789-793 (cases 0x0279, 0x0326, 0x0321, 0x0335,
 * 0x0337 in the chipid -> ops-table switch, wmt_core.c:771-796). */
struct connectivity_chip_alias {
    uint32_t from;
    uint32_t to;
};
static const struct connectivity_chip_alias connectivity_loader_aliases[]
        __attribute__((unused)) = {
                {0x0321, CONNECTIVITY_CHIP_FAMILY_6735}, {0x0335, CONNECTIVITY_CHIP_FAMILY_6735},
                {0x0337, CONNECTIVITY_CHIP_FAMILY_6735}, {0x0326, CONNECTIVITY_CHIP_FAMILY_6755},
                {0x0279, CONNECTIVITY_CHIP_FAMILY_6797},
};

/* SOC chip id returned by COMBO_IOCTL_GET_SOC_CHIP_ID on this platform.
 * 3.18: 0x0321 (PLATFORM_SOC_CHIP under CONFIG_ARCH_MT6735).
 * 4.9: 0x0335 -- mtk_wcn_consys_hw.h:45-46 selects PLATFORM_SOC_CHIP 0x0335
 * when CONFIG_ARCH_MT6735M/CONFIG_MACH_MT6735M is set (symbol at
 * arch/arm64/Kconfig.platforms:287, enabled in the board defconfig);
 * returned by mtk_wcn_consys_soc_chipid() at mtk_wcn_consys_hw.c:1223-1226,
 * via wmt_plat_get_soc_chipid() at wmt_plat_alps.c:1056-1063, to the
 * COMBO_IOCTL_GET_SOC_CHIP_ID case at wmt_detect.c:120-123. */
#define CONNECTIVITY_WMT_SOC_CHIP_ID 0x0335
