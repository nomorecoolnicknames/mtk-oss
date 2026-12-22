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

/* The customer constants (band, seek, antenna) differ between phones and are
 * read from the stock libfmcust.so by tools/fm-extract.py. */

/* Compiled default for the de-sense RSSI threshold (mt6627_fm_cust_cfg.h:35);
 * a phone's /system/etc/fmr/mt6627_fm_cust.cfg can override it. */
#define FM_DEFAULT_DESENSE_RSSI_TH (-258)

#endif /* MTKOSS_FM_DEFAULTS_H */
