/* SPDX-License-Identifier: Apache-2.0 */
/*
 * State of the open H.264 driver: the ION buffers the hardware works in, the
 * reference bookkeeping, and the picture waiting for the hardware.
 *
 * h264_drv.c owns the lifetime (create, init, deinit, release), walks the NAL
 * units of an access unit and hands the pictures to h264_pic.c, which works
 * out their order and programs the registers.  The fields of h264_ctx_t are
 * what the two halves share; SPEC.md 7.2 and 7.5 explain each buffer.
 */
#ifndef MTKOSS_H264_DRV_H
#define MTKOSS_H264_DRV_H

#include <stddef.h>
#include <stdint.h>

#include "h264_parse.h"
#include "vdec_drv.h"
#include "vdec_ion.h"

/* An ION buffer as this driver uses it: the handle, the mapping, and the MVA
 * the hardware is given (vdec_ion.h, shared with the component's pictures). */
typedef vdec_ion_buf_t ion_buf_t;

/*
 * The two ION command payloads this driver sends (drivers/staging/android/ion/
 * mtk/ion_drv.h): `mm_cmd` with ION_MM_CONFIG_BUFFER tells ION which M4U port
 * the buffer belongs to, and `sys_cmd` with ION_SYS_GET_PHYS reads back the MVA
 * the hardware must be given.  Only the fields of those two commands are here.
 */
typedef struct {
    int mm_cmd;     /* ION_MM_CMDS: ION_MM_CONFIG_BUFFER = 0 */
    int handle;     /* ion_user_handle_t */
    int eModuleID;  /* 7 for this decoder (AUDIT.md section 3) */
    unsigned int security;
    unsigned int coherent;
} ion_mm_data_t;

typedef struct {
    int sys_cmd;    /* ION_SYS_CMDS: ION_SYS_GET_PHYS = 1 */
    int handle;
    unsigned int phy_addr;
    unsigned int len;
} ion_sys_data_t;

/* The decoder keeps one small reference buffer per picture slot (SPEC.md 7.5). */
#define N_SMALL_BUF 17

typedef struct {
    uint32_t fb_pa;
    uint32_t luma_size;
    uint32_t smallbuf_mva;
    uint32_t slot_index;
    int frame_num;
    int poc;
    int is_long_term;
    int long_term_idx;
} h264_ref_t;

typedef struct {
    uint8_t *vcl;
    size_t len;
    uint32_t fb_pa;
    int poc;
    h264_sps_t sps;
    h264_pps_t pps;
    h264_slice_t sl;
} h264_pending_t;

/* A decoded picture whose frame buffer the driver still holds: until it has
 * been handed out for display and is neither a reference nor the previous
 * picture, which the next one reads (SPEC.md 7.10). */
typedef struct {
    VDEC_DRV_FRAMEBUF_T *fb;
    uint32_t pa;
    int poc;
    uint32_t seq;
    int waiting; /* not yet handed out by GetParam(DISP_FRAME_BUFFER) */
} h264_out_t;
#define H264_OUT_MAX 20
#define H264_FBQ_LEN 64
typedef struct {
    VDEC_DRV_FRAMEBUF_T *q[H264_FBQ_LEN];
    unsigned r, w;
} h264_fbq_t;
typedef struct h264_ctx {
    int ion_fd;
    ion_buf_t dummy840;
    ion_buf_t dummy200;
    int vfd_val;
    int vfd_hal;
    int m4u_fd; /* /proc/m4u, for the decoder's port configuration (SPEC.md 7.7.1) */
    void *maps[13];
    size_t maplens[13];
    volatile uint32_t *sys;
    volatile uint32_t *misc;
    volatile uint32_t *vld;
    volatile uint32_t *vldtop;
    volatile uint32_t *mc;
    volatile uint32_t *avcvld;
    volatile uint32_t *avcmv;
    ion_buf_t buf32k;
    ion_buf_t small[N_SMALL_BUF];
    uint32_t small_size;
    uint32_t small_min_mva;
    uint32_t small_max_mva;
    ion_buf_t buf122k;
    ion_buf_t buf61k;
    ion_buf_t work0;
    ion_buf_t work1;
    h264_sps_t sps;
    int have_sps;
    h264_pps_t pps;
    int have_pps;
    h264_ref_t refs[16];
    int nrefs;
    int pic_index;
    int prev_poc_msb;
    int prev_poc_lsb;
    int prev_frame_num;
    int prev_frame_num_offset;
    int dpb_size;
    int slot_live[N_SMALL_BUF];
    int slot_poc[N_SMALL_BUF];
    int slot_seq[N_SMALL_BUF];
    int next_seq;
    uint32_t prev_fb_pa;
    int have_prev_fb;
    int emi_count;
    int power_on; /* INC_PWR_USER and INC_DEC_EMI_USER were taken (7.8) */
    int initialized;
    h264_pending_t pending;
    int has_pending;
    VDEC_DRV_FRAMEBUF_T *pending_fb; /* the caller's buffer of `pending` */
    h264_out_t outs[H264_OUT_MAX];
    int nouts;
    uint32_t out_seq;
    h264_fbq_t disp_q; /* display order, for GetParam(DISP_FRAME_BUFFER) */
    h264_fbq_t free_q; /* for GetParam(FREE_FRAME_BUFFER) */
} h264_ctx_t;

/* h264_pic.c: the sequence geometry the caller needs for SEQINFO and the
 * buffer sizes, the size of the reference picture order, and one picture
 * through the hardware. */
uint32_t h264_display_width(const h264_sps_t *sps);
uint32_t h264_display_height(const h264_sps_t *sps);
int h264_dpb_size(const h264_sps_t *sps);
int h264_pic_start(h264_ctx_t *c, const uint8_t *nal, size_t len, int nal_ref_idc, int nal_type,
                   uint32_t fb_pa);
int h264_pic_flush(h264_ctx_t *c);
void h264_pic_clear(h264_pending_t *p);
/* h264_drv.c: release everything Init took, for DeInit and for Init's own
 * failure paths. */
void h264_teardown(h264_ctx_t *c);

#endif /* MTKOSS_H264_DRV_H */
