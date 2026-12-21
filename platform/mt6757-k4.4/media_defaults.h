// SPDX-License-Identifier: Apache-2.0
/*
 * Platform defaults for the media run-time configuration on MT6757.
 * The component reads per-phone overrides from /vendor/etc/mtkoss/media.conf
 * with common/config; see components/media/CONFIG.md.
 *
 * The BWC_MONITOR constants are the same as the MT6735 platform: the Pro 7s
 * stock libbwc.so returns 0x7e9000 from get_smi_bw_state() (movw/movt at
 * 0x6f42) and 0xdd7c00 as the query_hwc_max_pixel() fallback (movw/movt at
 * 0x6f2a), matching the MT6735 stock library (literal pools at 0x5df4 and
 * 0x5ce4).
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
