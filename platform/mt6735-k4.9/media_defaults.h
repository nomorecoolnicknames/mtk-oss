// SPDX-License-Identifier: Apache-2.0
/*
 * Platform defaults for the media run-time configuration on MT6735/MT6737,
 * 4.9 kernel line. The component reads per-phone overrides from
 * /vendor/etc/mtkoss/media.conf with common/config; see
 * components/media/CONFIG.md.
 *
 * Kernel references (4.9 tree):
 *   drivers/misc/mediatek/smi/smi_legacy.c
 *   drivers/misc/mediatek/smi/smi_configuration.h
 *   drivers/misc/mediatek/include/mt-plat/mtk_smi.h
 */
#ifndef MTKOSS_MEDIA_DEFAULTS_H
#define MTKOSS_MEDIA_DEFAULTS_H

/* BWC_MONITOR::get_smi_bw_state constant, 1920 * 1080 * 4: a value of the
 * stock userspace, not of the kernel. The M5c stock libbwc.so returns the same
 * number as the CT07 one (components/media/tests, bwc_normal). */
#define MEDIA_DEFAULT_MONITOR_SMI_BW_STATE 0x7e9000

/* BWC_MONITOR::query_hwc_max_pixel fallback when get_smi_bw_state() is 0.
 * Verified on 4.9: equals SF_HWC_PIXEL_MAX_NORMAL (1920 * 1080 * 7 =
 * 0xdd7c00), the initial hw_ovl_limit of g_smi_bwc_mm_info
 * (smi_legacy.c:81 define, :82-85 initializer; same constant at
 * smi_configuration.h:26). Unchanged from 3.18. */
#define MEDIA_DEFAULT_MONITOR_HWC_MAX_PIXEL 0xdd7c00 /* smi_legacy.c:81,84 */

#endif /* MTKOSS_MEDIA_DEFAULTS_H */
