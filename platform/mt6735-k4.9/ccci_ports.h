// SPDX-License-Identifier: Apache-2.0
//
// CCCI device nodes, MediaTek MT6735 family, Linux 4.9 kernel line.
//
// Ported from the 3.18 platform header; every node re-verified against the
// 4.9 kernel source (citations are kernel-relative file:line).
//
// Which driver is built (verified): drivers/misc/mediatek/Makefile:103-107
// descends into eccci1/ when CONFIG_MACH_MT6735M=y (arch/arm64/configs/m5c_defconfig:343) with
// CONFIG_MTK_ECCCI_DRIVER=y (arch/arm64/configs/m5c_defconfig:1507); eccci/ and dual_ccci/ are not
// compiled. All port-table citations below are to the built driver,
// drivers/misc/mediatek/eccci1/.
//
// Driver files cited (4.9 tree):
//   drivers/misc/mediatek/eccci1/port_cfg.c    MD1/MD2/MD3 port tables
//   drivers/misc/mediatek/eccci1/port_char.c   char-port node registration
//   drivers/misc/mediatek/eccci1/ccci_core.c   ccci_register_dev_node
//   drivers/tty/pty.c, drivers/char/mem.c      /dev/ptmx, /dev/null
//
// Changes vs 3.18 that this header absorbs:
//   * The port tables moved from eccci/port_cfg.c to eccci1/port_cfg.c
//     (the built driver is eccci1/, not eccci/).
//   * The monitor nodes are ordinary first entries of each port table again
//     (as in 3.18), not a separate FSM monitor as in the unbuilt eccci/.
//   * MD2 and MD3 tables exist in the source but are config-gated:
//     MD2 under CONFIG_MTK_ENABLE_MD2 (port_cfg.c:112, :214-218), which is
//     not defined anywhere in this tree (no Kconfig entry, not in the
//     defconfig); MD3 under CONFIG_MTK_ECCCI_C2K (port_cfg.c:160, :220-224),
//     unset in the defconfig (arch/arm64/configs/m5c_defconfig:1510). Only the MD1 nodes are
//     created by this kernel config.
#ifndef MTKOSS_PLATFORM_MT6735_K49_CCCI_PORTS_H
#define MTKOSS_PLATFORM_MT6735_K49_CCCI_PORTS_H

/* CCCI character ports are registered by ccci_register_dev_node()
 * (drivers/misc/mediatek/eccci1/ccci_core.c:464, device_create with the
 * port name, so the node is /dev/<name>), called from the char-port init at
 * drivers/misc/mediatek/eccci1/port_char.c:399, with the names from the
 * port tables of drivers/misc/mediatek/eccci1/port_cfg.c.
 * get_md_port_cfg() (port_cfg.c:206-233) selects the table per modem. */

/* MD1 table (port_cfg.c:19), always compiled. */
#define CCCI_DEV_MONITOR "/dev/ccci_monitor"      /* port_cfg.c:44 (first char port) */
#define CCCI_DEV_TTY0 "/dev/ttyC0"                /* port_cfg.c:47 */
#define CCCI_DEV_FS "/dev/ccci_fs"                /* port_cfg.c:48 */
#define CCCI_DEV_IOCTL0 "/dev/ccci_ioctl0"        /* port_cfg.c:56 */
#define CCCI_DEV_IPC5 "/dev/ccci_ipc_5"           /* port_cfg.c:74 */

/* MD2 table (port_cfg.c:113-157): names exist in the source but the table
 * is compiled only under CONFIG_MTK_ENABLE_MD2 (port_cfg.c:112 and
 * :214-218 in get_md_port_cfg), which is not set anywhere in this tree
 * (no Kconfig definition, absent from the defconfig), so these nodes are
 * not created by this kernel config. Would be settled by a kernel config
 * with CONFIG_MTK_ENABLE_MD2=y. */
#define CCCI_DEV_MONITOR_MD2 "/dev/ccci2_monitor" /* port_cfg.c:124 (gated) */
#define CCCI_DEV_TTY0_MD2 "/dev/ccci2_tty0"       /* port_cfg.c:127 (gated) */
#define CCCI_DEV_FS_MD2 "/dev/ccci2_fs"           /* port_cfg.c:128 (gated) */
#define CCCI_DEV_IOCTL0_MD2 "/dev/ccci2_ioctl0"   /* port_cfg.c:136 (gated) */

/* MD3 table (port_cfg.c:161-...): compiled only under CONFIG_MTK_ECCCI_C2K
 * (port_cfg.c:160 and :220-224), unset in this defconfig (arch/arm64/configs/m5c_defconfig:1510),
 * so these nodes are not created by this kernel config. */
#define CCCI_DEV_MONITOR_MD3 "/dev/ccci3_monitor" /* port_cfg.c:172 (C2K-gated) */
#define CCCI_DEV_FS_MD3 "/dev/ccci3_fs"           /* port_cfg.c:175 (C2K-gated) */
#define CCCI_DEV_IOCTL0_MD3 "/dev/ccci3_ioctl0"   /* port_cfg.c:179 (C2K-gated) */

#define CCCI_DEV_PTMX "/dev/ptmx" /* drivers/tty/pty.c:856-864 (device_create "ptmx" at :864) */
#define CCCI_DEV_NULL "/dev/null" /* drivers/char/mem.c:845 ("null" devlist entry), device_create loop at :916 */

#endif
