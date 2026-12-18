// SPDX-License-Identifier: Apache-2.0
#ifndef MTKOSS_PLATFORM_MT6735_K318_CCCI_XLOG_H
#define MTKOSS_PLATFORM_MT6735_K318_CCCI_XLOG_H

/* /proc/xlog/setfil: drivers/misc/mediatek/xlog/xlog_filter.c:291,333,346. */
#define CCCI_XLOG_SETFIL_NODE "/proc/xlog/setfil"

/* XLOGF_GET_LEVEL = 13, drivers/misc/mediatek/xlog/xlog_internal.h:17;
 * handled at drivers/misc/mediatek/xlog/xlog_filter.c:235-237. */
#define CCCI_XLOG_GET_LEVEL 13

/* XLOGF_DEFAULT_LEVEL = 0x00223222, drivers/misc/mediatek/xlog/xlog_internal.h:13
 * and drivers/misc/mediatek/xlog/xlog_filter.c:20. */
#define CCCI_XLOG_DEFAULT_LEVEL 0x00223222u

#endif
