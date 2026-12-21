// SPDX-License-Identifier: Apache-2.0
//
// MediaTek Android framework names shared by every MT6735-family phone,
// Linux 4.9 kernel line.
//
// Ported from the 3.18 platform header. These are USERSPACE contract values
// (properties, init services, status strings and framework paths) rather
// than kernel ABI: the kernel neither sets nor reads them, so they cannot
// be verified against kernel source and they do not change with the kernel
// line. Every name and value is carried over unchanged from the 3.18
// header; the family-level evidence for each group lives in
// components/ccci/SPEC.md, and a specific 4.9 phone would be settled by its
// own stock property list, init.rc and daemon binaries. The one exception
// is the open-extension property CCCI_PROP_MDLOG_ENABLE, which is this
// project's own addition (see its comment).
#ifndef MTKOSS_PLATFORM_MT6735_K49_CCCI_FRAMEWORK_H
#define MTKOSS_PLATFORM_MT6735_K49_CCCI_FRAMEWORK_H

/* muxreport properties (family evidence: components/ccci/SPEC.md,
 * muxreport section). Userspace contract, unchanged by the kernel line. */
#define CCCI_PROP_MD1_ENABLE "ro.mtk_enable_md1"
#define CCCI_PROP_MD2_ENABLE "ro.mtk_enable_md2"
#define CCCI_PROP_MD5_ENABLE "ro.mtk_enable_md5"
#define CCCI_PROP_MUX_REPORT_CASE "ril.mux.report.case"
#define CCCI_MUX_REPORT_CASE_RESET "2"
#define CCCI_MUX_REPORT_CASE_SWITCH "6"

/* md_ctrl properties and vold values (family evidence: components/ccci/
 * SPEC.md, md_ctrl section). Userspace contract. */
#define CCCI_PROP_RO_CRYPTO_STATE "ro.crypto.state"
#define CCCI_PROP_VOLD_DECRYPT "vold.decrypt"
#define CCCI_PROP_VOLD_ENCRYPTION_TYPE "vold.encryption.type"
#define CCCI_CRYPTO_STATE_ENCRYPTED "encrypted"
#define CCCI_VOLD_DECRYPT_MIN_FRAMEWORK "trigger_restart_min_framework"
#define CCCI_VOLD_DECRYPT_FRAMEWORK "trigger_restart_framework"
#define CCCI_ENCRYPTION_TYPE_DEFAULT "default"
#define CCCI_ENCRYPTION_TYPE_NOT_DEFAULT "not_default"
#define CCCI_MUXREPORT_PATH "/system/bin/muxreport"

/* libccci_util project-config names and properties (family evidence:
 * components/ccci/SPEC.md, libccci_util section). Userspace contract. */
#define CCCI_PROP_MTK_IMS_SUPPORT "ro.mtk_ims_support"
#define CCCI_PROP_MTK_VOLTE_SUPPORT "ro.mtk_volte_support"
#define CCCI_PRJ_CFG_SLOT1 "BOOTUP_MODE_SLOT1"
#define CCCI_PRJ_CFG_SLOT2 "BOOTUP_MODE_SLOT2"
#define CCCI_PRJ_CFG_IMS "MTK_IMS_SUPPORT"
#define CCCI_PRJ_CFG_VOLTE "MTK_VOLTE_SUPPORT"
#define CCCI_PRJ_CFG_SLOT1_VALUE "0"
#define CCCI_PRJ_CFG_SLOT2_VALUE "1"
#define CCCI_PRJ_CFG_ENABLED_VALUE "1"

/* ccci_mdinit properties, services and files (family evidence:
 * components/ccci/SPEC.md, ccci_mdinit section). Userspace contract. */
#define CCCI_PROP_SERVICE_NVRAM_INIT "service.nvram_init"
#define CCCI_SERVICE_NVRAM_READY "Ready"
#define CCCI_PROP_RIL_EE_DELAY "persist.ril.ee.delay"
#define CCCI_RIL_EE_DELAY_DEFAULT "none"
#define CCCI_PROP_RIL_PID_FMT "ril.pid.%d"
#define CCCI_PROP_MD_STATUS_FMT "mtk.md%d.status"
#define CCCI_PROP_MD_STARTTIME_FMT "mtk.md%d.starttime"
#define CCCI_PROP_NET_CDMA_MDMSTAT "net.cdma.mdmstat"
#define CCCI_PROP_RIL_ACTIVE_MD "ril.active.md"
#define CCCI_PROP_RIL_GETCCCI_RESPONSE "ril.getccci.response"
#define CCCI_PROP_MEDITEK_DEBUG_MD_RESET_WAIT "mediatek.debug.md.reset.wait"
#define CCCI_PROP_DEBUG_MD_RESET "debug.md.reset"
#define CCCI_PROP_INIT_SVC_FMT "init.svc.%s"
#define CCCI_PROP_CTL_START "ctl.start"
#define CCCI_PROP_CTL_STOP "ctl.stop"
#define CCCI_PROP_TELEPHONY_MODE_SLOT1 "mtk_telephony_mode_slot1"
#define CCCI_PROP_TELEPHONY_MODE_SLOT2 "mtk_telephony_mode_slot2"
#define CCCI_SERVICE_RIL_DAEMON_MTK "ril-daemon-mtk"
#define CCCI_SERVICE_CCCI_FSD "ccci_fsd"
#define CCCI_SERVICE_GSM0710MUXD "gsm0710muxd"
#define CCCI_SERVICE_EMDLOGGER1 "emdlogger1"

/* Open extension, not a stock name (components/ccci NOTES.md "emdlogger1"):
 * the open ccci_mdinit starts emdlogger1 only when this property is "1".
 * Unset or any other value means off — modem logging is off on the reference
 * phone and emdlogger1 is a closed blob the image can then leave out. Read
 * once at start-up; set it before the daemon starts (it is a persist
 * property). This project's own addition, identical on both kernel lines. */
#define CCCI_PROP_MDLOG_ENABLE "persist.mtkoss.mdlog"
#define CCCI_SETTINGS_DIR "/data/ccci_cfg"
#define CCCI_SETTINGS_FILE "/data/ccci_cfg/settings"
#define CCCI_TIMEZONE_FILE "/data/ccci_cfg/timezone"

/* ccci_mdinit status property values (family evidence: components/ccci/
 * SPEC.md, ccci_mdinit section). Userspace contract. */
#define CCCI_STATUS_UNDEFINED "undefined"
#define CCCI_STATUS_INIT "init"
#define CCCI_STATUS_INIT_DONE "init_done"
#define CCCI_STATUS_READY "ready"
#define CCCI_STATUS_BOOTUP "bootup"
#define CCCI_STATUS_RESET "reset"
#define CCCI_STATUS_WAIT_RESET "wait to reset"
#define CCCI_STATUS_WAIT_STOP "wait to stop"
#define CCCI_STATUS_STOP "stop"
#define CCCI_STATUS_FLIGHT "flightmode"
#define CCCI_STATUS_EXCEPTION "exception"

/* gsm0710muxd properties, services and pty names (family evidence:
 * components/ccci/SPEC.md, gsm0710muxd section). Userspace contract. */
#define CCCI_PROP_RIL_MUX_EE_MD1 "ril.mux.ee.md1"
#define CCCI_PROP_RIL_TELEPHONY_MODE "ril.telephony.mode"
#define CCCI_PROP_RO_MTK_DT_SUPPORT "ro.mtk_dt_support"
#define CCCI_PROP_RIL_MUX_DEBUGLOG_ENABLE "ril.mux.debuglog.enable"
#define CCCI_PROP_RIL_MUX_REPORT "ril.muxreport"
#define CCCI_SERVICE_RIL_DAEMON "ril-daemon"
/* AID_RADIO, fixed by the Android userspace on every phone (not a kernel
 * value). */
#define CCCI_MUXD_PTY_UID 1001
#define CCCI_MUXD_PTY_GID 1001
#define CCCI_MUXD_LOG_FILE "/tmp/gsm0710muxd.log"

/* ccci_fsd status property and wake lock (family evidence: components/ccci/
 * SPEC.md, ccci_fsd section). Userspace contract. */
#define CCCI_FSD_STATUS_PROP_FMT "mtk.md%d.status"
#define CCCI_FSD_STATUS_READY "ready"
#define CCCI_FSD_WAKE_LOCK "ccci_fsd"

#endif
