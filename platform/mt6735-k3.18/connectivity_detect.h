// SPDX-License-Identifier: Apache-2.0
/* /dev/wmtdetect ABI.  Kernel: drivers/misc/mediatek/connectivity/common/common_detect/ */
#pragma once

#include <stdint.h>
#include <sys/ioctl.h>

/* wmt_detect.c:36 (WMT_DETECT_DEVICE_NAME), :304 (device_create) */
#define CONNECTIVITY_WMT_DETECT_DEV "/dev/wmtdetect"

/* wmt_detect.h:81-90 (WMT_IOC_MAGIC and COMBO_IOCTL_* requests) */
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
 * (stock wmt_loader 0xa70-0xb86, SPEC.md section 4.4). */
#define CONNECTIVITY_EXT_COMBO_CHIP_ID 0x6630

/* Module-family ids used by the loader and launcher aliases (SPEC.md
 * sections 4.5 and 11). */
#define CONNECTIVITY_CHIP_FAMILY_6735 0x6735
#define CONNECTIVITY_CHIP_FAMILY_6755 0x6755
#define CONNECTIVITY_CHIP_FAMILY_6797 0x6797

/* Chip-id aliases the loader applies before COMBO_IOCTL_DO_MODULE_INIT
 * (stock wmt_loader 0xdfc-0xe28, SPEC.md section 4.5). */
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

/* conn_soc/mt6735/include/mtk_wcn_consys_hw.h:44 (PLATFORM_SOC_CHIP under
 * CONFIG_ARCH_MT6735), returned by mtk_wcn_consys_soc_chipid() at
 * conn_soc/mt6735/mtk_wcn_consys_hw.c:1223-1226, wmt_plat_get_soc_chipid() at
 * conn_soc/mt6735/wmt_plat_alps.c:1038-1043 and wmt_detect.c:119-120. */
#define CONNECTIVITY_WMT_SOC_CHIP_ID 0x0321
