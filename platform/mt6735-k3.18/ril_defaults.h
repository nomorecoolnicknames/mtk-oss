// SPDX-License-Identifier: Apache-2.0
/*
 * Platform defaults for the per-phone keys of components/ril/CONFIG.md.
 * A phone lists in its ril.conf only the keys whose value differs from the
 * default; a missing file or key uses these values.
 */
#ifndef MTKOSS_PLATFORM_MT6735_K318_RIL_DEFAULTS_H
#define MTKOSS_PLATFORM_MT6735_K318_RIL_DEFAULTS_H

/* Two multiplexer channel sets of six nodes each are opened at start-up:
 * RIL_URC, four command readers and ATCI per set (SPEC.md §3, §10). */
#define RIL_DEFAULT_CHANNEL_COUNT 12

/* Logical modem identity and RAT reported in RIL_RadioCapability
 * (SPEC.md §16).  One modem, two slots: the stock library reports
 * "modem_sys1_ps<slot>" and, on the reference phone, LTE/GSM/UMTS for the
 * first slot and GSM only for the second (device.mk documents the modem's
 * default network mode 9,1). */
#define RIL_DEFAULT_LOGICAL_MODEM_UUID "modem_sys1_ps1"
#define RIL_DEFAULT_LOGICAL_MODEM_UUID_SIM2 "modem_sys1_ps2"
#define RIL_DEFAULT_RADIO_CAPABILITY_RAT 0x00014008
#define RIL_DEFAULT_RADIO_CAPABILITY_RAT_SIM2 0x00010000

#endif /* MTKOSS_PLATFORM_MT6735_K318_RIL_DEFAULTS_H */
