// SPDX-License-Identifier: Apache-2.0
/*
 * Platform defaults for the FM customer configuration on MT6735/MT6737.
 * The component reads per-phone overrides from /vendor/etc/mtkoss/fm.conf
 * with common/config; see components/fm/CONFIG.md.
 */
#ifndef MTKOSS_FM_DEFAULTS_H
#define MTKOSS_FM_DEFAULTS_H

#include "fm_kernel.h"

/* Property WMT publishes the combo chip id in (SPEC.md section 3.2); the
 * stock libfmcust reads it with property_get(). */
#define FM_DEFAULT_CHIPID_PROPERTY "persist.mtk.wcn.combo.chipid"

/* FM chip id used when the property is empty or unknown: kernel fm_open()
 * maps the MT6625/MT6627 family to 0x6627 (fm_main.c:271-279). */
#define FM_DEFAULT_CHIP_ID 0x6627

/* Customer configuration values of the stock libfmcust (SPEC.md section 3.2). */
#define FM_DEFAULT_BAND FM_BAND_UE
#define FM_DEFAULT_LOW_BAND 8750
#define FM_DEFAULT_HIGH_BAND 10800
#define FM_DEFAULT_SEEK_SPACE 1
#define FM_DEFAULT_MAX_SCAN_NUM 80
#define FM_DEFAULT_SEEK_LEV 4
#define FM_DEFAULT_SCAN_SORT FM_SCAN_SORT_NON
#define FM_DEFAULT_SHORT_ANA_SUP 1
#define FM_DEFAULT_RSSI_TH_L2 (-102)

/* Compiled default for the de-sense RSSI threshold (mt6627_fm_cust_cfg.h:35);
 * a phone's /system/etc/fmr/mt6627_fm_cust.cfg can override it. */
#define FM_DEFAULT_DESENSE_RSSI_TH (-258)

#endif /* MTKOSS_FM_DEFAULTS_H */
