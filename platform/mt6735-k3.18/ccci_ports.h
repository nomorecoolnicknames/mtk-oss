// SPDX-License-Identifier: Apache-2.0
#ifndef MTKOSS_PLATFORM_MT6735_K318_CCCI_PORTS_H
#define MTKOSS_PLATFORM_MT6735_K318_CCCI_PORTS_H

/* CCCI character ports are created by ccci_register_dev_node(),
 * drivers/misc/mediatek/eccci/ccci_core.c:593, with the names in the port
 * tables of drivers/misc/mediatek/eccci/port_cfg.c. */
#define CCCI_DEV_MONITOR "/dev/ccci_monitor"      /* drivers/misc/mediatek/eccci/port_cfg.c:18 */
#define CCCI_DEV_MONITOR_MD2 "/dev/ccci2_monitor" /* drivers/misc/mediatek/eccci/port_cfg.c:69 */
#define CCCI_DEV_MONITOR_MD3 "/dev/ccci3_monitor" /* drivers/misc/mediatek/eccci/port_cfg.c:112 */
#define CCCI_DEV_TTY0 "/dev/ttyC0"                /* drivers/misc/mediatek/eccci/port_cfg.c:21 */
#define CCCI_DEV_TTY0_MD2 "/dev/ccci2_tty0"       /* drivers/misc/mediatek/eccci/port_cfg.c:72 */
#define CCCI_DEV_FS "/dev/ccci_fs"                /* drivers/misc/mediatek/eccci/port_cfg.c:22 */
#define CCCI_DEV_FS_MD2 "/dev/ccci2_fs"           /* drivers/misc/mediatek/eccci/port_cfg.c:73 */
#define CCCI_DEV_FS_MD3 "/dev/ccci3_fs"           /* drivers/misc/mediatek/eccci/port_cfg.c:115 */
#define CCCI_DEV_IOCTL0 "/dev/ccci_ioctl0"        /* drivers/misc/mediatek/eccci/port_cfg.c:30 */
#define CCCI_DEV_IOCTL0_MD2 "/dev/ccci2_ioctl0"   /* drivers/misc/mediatek/eccci/port_cfg.c:81 */
#define CCCI_DEV_IOCTL0_MD3 "/dev/ccci3_ioctl0"   /* drivers/misc/mediatek/eccci/port_cfg.c:118 */
#define CCCI_DEV_IPC5 "/dev/ccci_ipc_5"           /* drivers/misc/mediatek/eccci/port_cfg.c:47 */

#define CCCI_DEV_PTMX "/dev/ptmx" /* drivers/tty/pty.c:985-987 */
#define CCCI_DEV_NULL "/dev/null" /* drivers/char/mem.c:833 */

#endif
