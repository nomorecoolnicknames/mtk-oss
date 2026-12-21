// SPDX-License-Identifier: Apache-2.0
//
// CCCI xlog interface, MediaTek MT6735 family, Linux 4.9 kernel line.
//
// Ported from the 3.18 platform header. Re-verification result: the 4.9
// kernel tree contains NO xlog driver at all -- there is no
// drivers/misc/mediatek/xlog/ directory and no xlog_filter.c,
// xlog_internal.h, XLOGF_* or /proc/xlog reference anywhere under drivers/
// or include/. Every value below is therefore unknown on k4.9; the names
// are kept so components compile unchanged against either platform
// directory. Do not rely on these nodes existing on a 4.9 kernel.
#ifndef MTKOSS_PLATFORM_MT6735_K49_CCCI_XLOG_H
#define MTKOSS_PLATFORM_MT6735_K49_CCCI_XLOG_H

/* unknown on k4.9: no xlog driver exists in the 4.9 tree (no
 * drivers/misc/mediatek/xlog/, no /proc/xlog registration anywhere under
 * drivers/); would be settled by a 4.9 kernel config/tree that includes
 * the MediaTek xlog driver (CONFIG_MTK_XLOG or equivalent) and its
 * xlog_filter.c proc node. 3.18 value: "/proc/xlog/setfil"
 * (drivers/misc/mediatek/xlog/xlog_filter.c). */
#define CCCI_XLOG_SETFIL_NODE "/proc/xlog/setfil"

/* unknown on k4.9: no xlog driver in the 4.9 tree, so no XLOGF_GET_LEVEL
 * command exists; would be settled by the xlog_internal.h of a 4.9 tree
 * that ships the xlog driver. 3.18 value: 13
 * (drivers/misc/mediatek/xlog/xlog_internal.h). */
#define CCCI_XLOG_GET_LEVEL 13

/* unknown on k4.9: no xlog driver in the 4.9 tree, so no default filter
 * level is defined; would be settled by the xlog_internal.h of a 4.9 tree
 * that ships the xlog driver. 3.18 value: 0x00223222
 * (drivers/misc/mediatek/xlog/xlog_internal.h). */
#define CCCI_XLOG_DEFAULT_LEVEL 0x00223222u

#endif
