// SPDX-License-Identifier: Apache-2.0
/*
 * MediaTek Android framework names shared by every phone of the MT6735
 * family.  These are userspace contract values (property names and the rild
 * default device argument), not kernel ABI; the stock-binary evidence is in
 * components/ril/SPEC.md.
 */
#ifndef MTKOSS_PLATFORM_MT6735_K318_RIL_FRAMEWORK_H
#define MTKOSS_PLATFORM_MT6735_K318_RIL_FRAMEWORK_H

#include "ril_ccci.h"

/* Initial-attach APN cache properties read by getIaCache() (mtk-ril.so
 * 0x426a0, SPEC.md §11). */
#define RIL_PROP_IA "persist.radio.ia"
#define RIL_PROP_IA_APN "persist.radio.ia-apn"

/* rild's default rild.libargs device argument "-d /dev/ttyC0"
 * (vendor/mediatek/ril/rild/rild.c:295); the kernel port is CCCI UART2
 * (drivers/misc/mediatek/eccci/port_cfg.c:21). */
#define RIL_RILD_ARGS_DEVICE RIL_CCCI_TTY_UART2_DEV

#endif /* MTKOSS_PLATFORM_MT6735_K318_RIL_FRAMEWORK_H */
