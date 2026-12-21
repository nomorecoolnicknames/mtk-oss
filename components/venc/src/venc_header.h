// SPDX-License-Identifier: Apache-2.0
/*
 * SPS/PPS generation (venc_header.c).  See SPEC.md 9 for the evidence
 * behind every field value.
 */
#ifndef MTKOSS_VENC_HEADER_H
#define MTKOSS_VENC_HEADER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The parameters the SPS/PPS depend on (SPEC.md 9: the SPS does not depend
 * on fps, bitrate or intra period). */
typedef struct {
    uint32_t width;
    uint32_t height;
    uint32_t profile_enum;   /* the VENC_DRV_PARAM_ENC_T u4Profile value */
} venc_header_cfg_t;

/* Writes the SPS / the PPS / both (SPS first) as annex-B NAL units into
 * buf; returns the total size in bytes, or 0 if cap is too small. */
size_t venc_write_sps(uint8_t *buf, size_t cap, const venc_header_cfg_t *cfg);
size_t venc_write_pps(uint8_t *buf, size_t cap, const venc_header_cfg_t *cfg);
size_t venc_write_sps_pps(uint8_t *buf, size_t cap, const venc_header_cfg_t *cfg);

#ifdef __cplusplus
}
#endif

#endif /* MTKOSS_VENC_HEADER_H */
