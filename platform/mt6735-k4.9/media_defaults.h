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

/* BWC_MONITOR::get_smi_bw_state constant.
 * unknown on k4.9: the 3.18 value 0x7e9000 (1920*1080*4) came from the stock
 * libbwc.so (SPEC.md part 2), not from kernel source, and no 4.9 kernel
 * counterpart exists -- the MTK_IOC_SMI_BWC_STATE ioctl it would read
 * (mtk_smi.h:175) has no handler in the built driver's dispatch
 * (smi_legacy.c:884-960), and no SMI constant equals 1920*1080*4 (the
 * closest, SF_HWC_PIXEL_MAX_VR, is 1920*1080*4 + 1036800,
 * smi_configuration.h:27). Would be settled by the 4.9 stock libbwc.so or an
 * on-device readback. The 3.18 value is retained only so components compile
 * unchanged; do not treat it as verified. */
#define MEDIA_DEFAULT_MONITOR_SMI_BW_STATE 0x7e9000 /* 3.18: 0x7e9000; unknown on k4.9 (see above) */

/* BWC_MONITOR::query_hwc_max_pixel fallback when get_smi_bw_state() is 0.
 * Verified on 4.9: equals SF_HWC_PIXEL_MAX_NORMAL (1920 * 1080 * 7 =
 * 0xdd7c00), the initial hw_ovl_limit of g_smi_bwc_mm_info
 * (smi_legacy.c:81 define, :82-85 initializer; same constant at
 * smi_configuration.h:26). Unchanged from 3.18. */
#define MEDIA_DEFAULT_MONITOR_HWC_MAX_PIXEL 0xdd7c00 /* smi_legacy.c:81,84 */

#endif /* MTKOSS_MEDIA_DEFAULTS_H */
