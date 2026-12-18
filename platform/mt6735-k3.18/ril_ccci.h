// SPDX-License-Identifier: Apache-2.0
/*
 * Kernel ABI for the MediaTek CCCI control nodes and sysfs attributes on the
 * 3.18 kernel. Line references are to that kernel tree.
 */
#ifndef MTKOSS_PLATFORM_MT6735_K318_RIL_CCCI_H
#define MTKOSS_PLATFORM_MT6735_K318_RIL_CCCI_H

/* /sys/kernel/ccci, drivers/misc/mediatek/ccci_util/ccci_util_lib_sys.c:8
 * (CCCI_KOBJ_NAME) and :618 (kernel_kobj child). */
#define RIL_CCCI_SYSFS_DIR "/sys/kernel/ccci"
#define RIL_CCCI_ATTR_BOOT RIL_CCCI_SYSFS_DIR "/boot"                 /* :128 */
#define RIL_CCCI_ATTR_VERSION RIL_CCCI_SYSFS_DIR "/version"           /* :161 */
#define RIL_CCCI_ATTR_MD_EN RIL_CCCI_SYSFS_DIR "/md_en"               /* :147 */
#define RIL_CCCI_ATTR_DEBUG RIL_CCCI_SYSFS_DIR "/debug"               /* :177 */
#define RIL_CCCI_ATTR_KCFG_SETTING RIL_CCCI_SYSFS_DIR "/kcfg_setting" /* :557 */

/* ccci_version_show prints ccci_port_ver; its initial value is 3
 * (ccci_util_lib_sys.c:150-153, :161). */
#define RIL_CCCI_PORT_VERSION 3
#define RIL_CCCI_VERSION_TEXT "3\n"

/* boot_status_show joins boot_md_show() for MD1, MD2, MD3 and MD5
 * (ccci_util_lib_sys.c:93-110). boot_md_show formats "md%d:%d/%d/%d" from
 * md_state, boot_stage and ex_stage (ccci_core.c:39-48); the ECCCI internal
 * MD_STATE enum has READY=3 (mt_ccci_common.h:748-752), BOOT_STAGE_0=0
 * (ccci_core.h:46-51) and EX_NONE=0 (ccci_core.h:53-54). A board with only MD1 enabled
 * (CONFIG_MTK_ENABLE_MD1) reports md2/3/5 as n/a (ccci_util_lib_sys.c:73-79). */
#define RIL_CCCI_BOOT_TEXT "md1:3/0/0 | md2:n/a | md3:n/a | md4:n/a | md5:n/a\n"

/* ccci_md_enable_show prints E/D per modem for MD1..MD5 followed by the
 * " (1->5)" suffix (ccci_util_lib_sys.c:131-147); MD1 enabled, others
 * disabled on this family gives "E-D-D-D-D (1->5)\n". */
#define RIL_CCCI_MD_EN_TEXT "E-D-D-D-D (1->5)\n"

/* debug_enable_show prints ccci_debug_enable with "%d\n"
 * (ccci_util_lib_sys.c:163-177); the default is 0. */
#define RIL_CCCI_DEBUG_TEXT "0\n"

/* Per-modem attributes, drivers/misc/mediatek/eccci/modem_cldma.c:3567-3586,
 * attached under /sys/kernel/ccci/mdsys<N> by ccci_util_lib_sys.c:576-593. */
#define RIL_CCCI_MDSYS_DIR_FMT RIL_CCCI_SYSFS_DIR "/mdsys%d"
#define RIL_CCCI_MDSYS_DUMP RIL_CCCI_SYSFS_DIR "/mdsys1/dump"
#define RIL_CCCI_MDSYS_CONTROL RIL_CCCI_SYSFS_DIR "/mdsys1/control"
#define RIL_CCCI_MDSYS_PARAMETER RIL_CCCI_SYSFS_DIR "/mdsys1/parameter"
#define RIL_CCCI_MDSYS_FILTER RIL_CCCI_SYSFS_DIR "/mdsys1/filter"
#define RIL_CCCI_MDSYS_MD_RXD RIL_CCCI_SYSFS_DIR "/mdsys1/md_rxd"

/* CCCI UART2 character port: drivers/misc/mediatek/eccci/port_cfg.c:21
 * registers the pty-style node "ttyC0" for the modem AT/UART port. */
#define RIL_CCCI_TTY_UART2_DEV "/dev/ttyC0"

/* Character devices for the CCCI ioctl ports: drivers/misc/mediatek/eccci/
 * port_cfg.c:30-34 names ccci_ioctl0..4, and port_char.c:506,981 wires
 * dev_char_ioctl. */
#define RIL_CCCI_DEV_IOCTL_FMT "/dev/ccci_ioctl%d"

#endif /* MTKOSS_PLATFORM_MT6735_K318_RIL_CCCI_H */
