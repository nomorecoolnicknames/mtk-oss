// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_THERMAL_KERNEL_H
#define MTK_THERMAL_KERNEL_H

/*
 * Kernel ABI for the MediaTek MT6735/MT6737 thermal interface on the 3.18
 * kernel. Line references are to that kernel tree:
 *   drivers/misc/mediatek/thermal/
 *   drivers/misc/mediatek/eccci/
 *   drivers/misc/mediatek/thermal/mt6735/inc/mt_cooler_setting.h
 *   net/core/net-sysfs.c
 */

/* Base directory made by mtk_thermal_get_proc_drv_therm_dir_entry()
 * (mtk_thermal_monitor.c:2510). */
#define THERMAL_PROC_DIR "/proc/driver/thermal"

/* PID registration files. Each write parses one decimal PID with
 * kstrtouint() and the cooler sends SIGIO to it later. */
#define THERMAL_PROC_CLSD_PID "/proc/driver/thermal/clsd_pid"
/* mtk_cooler_shutdown.c:374; MTK_COOLER_SHUTDOWN_SIGNAL is enabled at :17. */
#define THERMAL_PROC_CLMUTT_TM_PID "/proc/driver/thermal/clmutt_tm_pid"
/* mtk_cooler_mutt.c:752, only while FEATURE_MUTT_V2 (mt_cooler_setting.h:9). */
#define THERMAL_PROC_CLMUTT_TMD_PID "/proc/driver/thermal/clmutt_tmd_pid"
/* mtk_cooler_mutt.c:758, only while FEATURE_THERMAL_DIAG
 * (mt_cooler_setting.h:13). */
#define THERMAL_PROC_CLWMT_PID "/proc/driver/thermal/clwmt_pid"
/* mtk_ts_wmt.c:1688, built when CONFIG_MTK_COMBO_WIFI is set
 * (thermal_zones/Makefile:38-40). */
#define THERMAL_PROC_TM_3GPID "/proc/driver/thermal/tm_3Gpid"
/* mtk_cooler_3Gmutt.c:492; not built for mt6735
 * (common/coolers/Makefile:30). */
#define THERMAL_PROC_AMDDULTHRO_TM_PID "/proc/amddulthro/tm_pid"
/* mtk_cooler_amddulthro.c:671 creates the directory and :677 the pid file;
 * not built for mt6735 (common/coolers/Makefile:22). */

/* Modem thermal-report attributes (mtk_ts_pa_thput.c:536-559). The
 * mdinfo/mdinfoex/mdinfoex_thre entries are only created when
 * CONFIG_MTK_THERMAL_PA_VIA_ATCMD is set (:25-29, :545-563). */
#define THERMAL_PROC_MDM_SW "/proc/driver/thermal/mdm_sw"
#define THERMAL_PROC_MDM_VALUE "/proc/driver/thermal/mdm_value"
#define THERMAL_PROC_MDM_TIMEOUT "/proc/driver/thermal/mdm_timeout"
#define THERMAL_PROC_MDM_MDINFO "/proc/driver/thermal/mdm_mdinfo"
#define THERMAL_PROC_MDM_MDINFOEX "/proc/driver/thermal/mdm_mdinfoex"
#define THERMAL_PROC_MDM_MDINFOEX_THRE "/proc/driver/thermal/mdm_mdinfoex_thre"

/* The stock repeater reads this version string; the 3.18 CCCI driver creates
 * no /sys/kernel/ccci node: ccci_core.c:364 comments out the sysfs init and
 * :367 calls ccci_subsys_kernel_init(), which only sets up DTSI/debug
 * (port_kernel.c:3335-3341). */
#define THERMAL_SYS_CCCI_VERSION "/sys/kernel/ccci/version"

/* Network interface state: /sys/class/net/<if>/operstate
 * (net/core/net-sysfs.c:273, registered in the device attribute group at
 * :418; values are printed by operstate_show() at :246-271). */
#define THERMAL_NET_SYSFS_DIR "/sys/class/net"
#define THERMAL_NET_OPERSTATE_ATTR "operstate"

/* SIGIO payloads sent by the coolers. siginfo_t field order and SIGIO come
 * from the kernel ABI; the assignments are in the cooler source. */
#define THERMAL_SIGIO_SI_ERRNO_CLSD 0          /* mtk_cooler_shutdown.c:229 */
#define THERMAL_SIGIO_SI_CODE_CLSD 1           /* mtk_cooler_shutdown.c:230 */
#define THERMAL_SIGIO_SI_ERRNO_CLMUTT_TMD 0    /* mtk_cooler_mutt.c:142 */
#define THERMAL_SIGIO_SI_CODE_CLMUTT_UL_BACK 2 /* mtk_cooler_mutt.c:113 */
#define THERMAL_SIGIO_SI_CODE_CLMUTT_NO_UL 3   /* mtk_cooler_mutt.c:114 */
#define THERMAL_SIGIO_SI_ERRNO_CLMUTT_TM 3     /* mtk_cooler_mutt.c:213,239 */
#define THERMAL_SIGIO_SI_CODE_CLMUTT_ON 0      /* mtk_cooler_mutt.c:240 */
#define THERMAL_SIGIO_SI_CODE_CLMUTT_OFF 1     /* mtk_cooler_mutt.c:240 */
#define THERMAL_SIGIO_SI_ERRNO_CLWMT 0         /* mtk_ts_wmt.c:745 */

/*
 * Platform defaults for per-phone run-time configuration (CONFIG.md). The
 * stock repeater probes wlan0..2 (bin/thermal 0x1ae0-0x1aea) and
 * ccemni0..3 (0x155c), so the first name of each list is the family default;
 * a board with differently named interfaces overrides it in thermal.conf.
 */
#define THERMAL_DEFAULT_WLAN_IFACE "wlan0"
#define THERMAL_DEFAULT_CCEMNI_IFACE "ccemni0"

/* The kernel prints the three modem-supplied thresholds with a comma after
 * each (mtk_ts_pa_thput.c:559); the stock repeater parses "%d,%d,%d," into
 * three ints (SPEC.md section 4.1). This is the reference value used when no
 * configuration file overrides it. */
#define THERMAL_DEFAULT_MDINFOEX_THRE "60000,62000,64000,"

/*
 * CPU thermal zone defaults compiled into mtk_ts_cpu.c: trip temperatures in
 * micro-degrees (:106), count (:118), and cooling-device bind names (:127-132).
 */
#define THERMAL_CPU_TRIP_TEMP_COUNT 5
#define THERMAL_CPU_TRIP_TEMP_MICRO_C 117000, 100000, 85000, 75000, 65000
#define THERMAL_CPU_BIND_SYSRST "mtktscpu-sysrst"
#define THERMAL_CPU_BIND_CPU "cpu02", "cpu15", "cpu22", "cpu28"

#endif /* MTK_THERMAL_KERNEL_H */
