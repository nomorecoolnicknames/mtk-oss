// SPDX-License-Identifier: Apache-2.0
/*
 * Platform defaults for the media run-time configuration on MT6735/MT6737.
 * The component reads per-phone overrides from /vendor/etc/mtkoss/media.conf
 * with common/config; see components/media/CONFIG.md.
 */
#ifndef MTKOSS_MEDIA_DEFAULTS_H
#define MTKOSS_MEDIA_DEFAULTS_H

/* BWC_MONITOR::get_smi_bw_state constant in the stock libbwc.so
 * (1920 * 1080 * 4, SPEC.md part 2). */
#define MEDIA_DEFAULT_MONITOR_SMI_BW_STATE 0x7e9000

/* BWC_MONITOR::query_hwc_max_pixel fallback when get_smi_bw_state() is 0
 * (1920 * 1080 * 7, SPEC.md part 2). */
#define MEDIA_DEFAULT_MONITOR_HWC_MAX_PIXEL 0xdd7c00

#endif /* MTKOSS_MEDIA_DEFAULTS_H */
