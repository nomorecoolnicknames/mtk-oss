// SPDX-License-Identifier: Apache-2.0
/*
 * The open H.264 encoder driver for the MT6737 VENC engine.
 *
 * This implements the eVEncDrv* interface of the stock libvcodecdrv.so on
 * the kernel's /dev/Vcodec ABI, for the H.264 hardware encoder path only.
 * The engine itself is driven by closed firmware — the 16448-byte RCPU
 * image — which this driver loads at run time from the phone's own stock
 * libvcodecdrv.so (venc_rcpu.c, SPEC.md 4b) and hands to the engine through
 * the VENC_RCPU port, exactly where the stock driver puts it.  Everything
 * around the firmware — power, lock, M4U ports, work buffers, the register
 * program, SPS/PPS, the produced-size readback — is open code written from
 * SPEC.md sections 4a and 8-11.
 *
 * The ION allocation sequence mirrors the stock driver's buffer for buffer
 * (872 + 256 at create, 200 at init, W0..W8 at setParam, SPEC.md 4 and 8.4)
 * so that the physical addresses programmed into the registers are the same
 * ones the stock driver would program; the differential test compares them.
 * The 872/256-byte context buffers hold no open-driver state (the context
 * lives in process memory) — they exist to keep that sequence identical.
 *
 * Deliberate differences from the stock driver are listed in SPEC.md 11:
 * cache maintenance by handle instead of flush-all, NV12 refused at
 * setParam instead of aborting mid-encode, and parameter combinations
 * outside the probed grid refused instead of guessed.
 */
#include "venc_drv.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "vcodec_abi.h"
#include "venc_drv_if.h"
#include "venc_header.h"
#include "venc_ion.h"
#include "venc_rcpu.h"
#include "venc_reg.h"

#define VENC_DEV_NODE   "/dev/Vcodec"
#define M4U_DEV_NODE    "/proc/m4u"
/* The VENC register window the kernel accepts (videocodec_kernel_driver_D1.c,
 * VENC_BASE 0x17002000 region 0x1000; SPEC.md 5). */
#define VENC_REG_PA     0x17002000UL
#define VENC_REG_LEN    0x1000UL
/* M4U_T_CONFIG_PORT_ARRAY, _IOW('g', 26, int) (m4u_priv.h:331); the array is
 * one attribute byte per port index, 3 = EN | VIRTUAL (m4u_v2.h:42-47). */
#define M4U_T_CONFIG_PORT_ARRAY 0x4004671aUL
#define M4U_PORT_ARRAY_LEN 51
#define M4U_PORT_ATTR   3

/* The encoder's M4U ports (mt6735/m4u_port.h:47-59, SPEC.md 4b): RCPU, REC,
 * BSDMA, SV_COMV, RD_COMV, CUR_LUMA, CUR_CHROMA, REF_LUMA, REF_CHROMA. */
static const unsigned char k_m4u_ports[] = { 35, 36, 37, 38, 39, 44, 45, 46, 47 };

/* Work buffer sizes in allocation order at setParam(PARAM_ENC), all align
 * 128 (SPEC.md 8.4).  W1 carries the RCPU image.  The sizes are the stock
 * driver's formulas (H264_AllocWorkBuf, libvcodecdrv.so 0x37e50; SPEC.md
 * 8.4), proven against the stock allocation trace on 25 resolutions:
 *   W0 = 1024, W1 = 16448 (RCPU), W8 = 128           constants
 *   W2 = W4 = align16(w) * align32(h)                luma-sized
 *   W3 = W5 = W2 / 2                                 chroma-sized
 *   W6 = W7 = 2 * floor64(2*align16(h)*ceil(w/128) + 63)
 * where align16(x) = (x+15)&~15, align32(x) = (x+31)&~31, ceil(w/128) =
 * (w+127)>>7, floor64(x) = x&~63.  (The stock code has a second branch for
 * each of W2/W6/W7 when its handle+0x650 / handle+0xc4 feature flags are
 * set; those flags are never set in the probed configuration and the open
 * driver does not implement the branches — SPEC.md 11.) */
#define WORK_BUF_N 9
#define WORK_RCPU 1     /* index of the RCPU image buffer */

static uint32_t align16_u(uint32_t x) { return (x + 15u) & ~15u; }
static uint32_t align32_u(uint32_t x) { return (x + 31u) & ~31u; }

static void work_sizes(uint32_t w, uint32_t h, size_t out[WORK_BUF_N])
{
    uint32_t w2 = align16_u(w) * align32_u(h);
    uint32_t w6 = 2u * ((2u * align16_u(h) * ((w + 127u) >> 7) + 63u) & ~63u);

    out[0] = 1024;
    out[1] = 16448;
    out[2] = w2;
    out[3] = w2 / 2;
    out[4] = w2;
    out[5] = w2 / 2;
    out[6] = w6;
    out[7] = w6;
    out[8] = 128;
}

/* Register offsets used by the per-frame program (SPEC.md 8.1-8.4). */#define REG_GO          0x00
#define REG_CFG_INTRA   0x04
#define REG_CFG_08      0x08
#define REG_CFG_PROFILE 0x0c
#define REG_FRAME_WORD  0x10
#define REG_FRAME_IDX0  0x14
#define REG_FRAME_IDX1  0x18
#define REG_CFG_1c      0x1c
#define REG_MB_DIM      0x24
#define REG_CFG_28      0x28
#define REG_CFG_30      0x30
#define REG_BITRATE     0x48
#define REG_FRAMERATE   0x4c
#define REG_CFG_50      0x50
#define REG_IRQ_STATUS  0x58
#define REG_BS_PA       0x64
#define REG_Y_PA        0x6c
#define REG_U_PA        0x70
#define REG_CFG_68      0x68
#define REG_WB_74       0x74
#define REG_WB_78       0x78
#define REG_WB_7c       0x7c
#define REG_WB_80       0x80
#define REG_WB_84       0x84
#define REG_WB_88       0x88
#define REG_RCPU_PA     0x8c
#define REG_W0_PA       0x90
#define REG_V_PA        0x94
#define REG_BYTE_COUNT  0x98
#define REG_QP          0xa4
#define REG_RESET       0xa8
#define REG_IRQ_EN      0xec
#define REG_CFG_124     0x124
#define REG_CFG_128     0x128
#define REG_CFG_12c     0x12c   /* PA 0x1700212c; named 0x212c in early SPEC drafts */

/* Captured constants (SPEC.md 8.2); their semantics are unknown, they are
 * reproduced as captured. */
#define CFG_08_VAL      0x626e5fae
#define CFG_PROFILE_BASE 0x104e0000   /* baseline */
#define CFG_PROFILE_OTHER 0x924e0000  /* any other profile */
#define CFG_30_BASE     0x07c00000
#define CFG_30_MAIN     0xa7e00000    /* profile enum 4 */
#define CFG_30_OTHER    0xc7e00000
#define CFG_128_BASE    0x00000000
#define CFG_128_OTHER   0x00010000
#define QP_CONST        0x3f          /* SPEC.md 10: 0x3f in every scenario */

/* Frame words (SPEC.md 8.3). */
#define FRAME_FIRST_IDR 0x0010b406
#define FRAME_IDR       0x0010b40e
#define FRAME_FIRST_P  0x00108400
#define FRAME_P         0x00108500
#define GO_FIRST_IDR    0x0f60bff0
#define GO_OTHER        0x0fa0bff0

/* The driver-side rate control (SPEC.md 8.2).  The stock driver's
 * H264_BitRateAdjustment (libvcodecdrv.so 0x37390, called from
 * H264_EncodeFrameEnc 0x3926e after every completed frame) keeps a
 * byte-count EMA in its handle+0xec and steps handle+0xfc — the high byte
 * of register 0x50 — by 1..7 according to where the ratio of actual to
 * target bitrate falls between six thresholds, clamped to
 * [handle+0xf8, handle+0xf4] = [35, 51].  Register 0x50 is written
 * (fc << 8) | handle+0x100 (= 8) twice per frame, before that frame's
 * adjustment runs. */
#define RC_MIN      35u     /* handle+0xf8 */
#define RC_MAX      51u     /* handle+0xf4 */
#define RC_LOW_BYTE 8u      /* handle+0x100 */
#define RC_AFTER    15u     /* handle+0xdc: adjust only when counter > 15 */

/* The six ratio thresholds, the exact binary64 values of the stock
 * literal pool (libvcodecdrv.so 0x375d8..0x37600).  The stock code scales
 * them by handle+0xe4 / 128.0, which is 128/128 = 1.0 in every probed
 * configuration, so the constants apply unscaled (SPEC.md 8.2). */
static const double k_rc_threshold[6] = {
    0x1.1f24fa8b4bf90p+0, 0x1.424d099e0e736p+0, 0x1.69c304ccee5acp+0,
    0x1.960dcb9a9da59p+0, 0x1.c7c4d22c881e4p+0, 0x1.ff92189bd8384p+0
};

static uint32_t rc_step(double ratio)
{
    int k;

    for (k = 0; k < 6; k++)
        if (ratio < k_rc_threshold[k])
            return (uint32_t)(k + 1);
    return 7;
}

/* The chip names the stock driver enables the rate control for
 * (H264_SetEncParam 0x39b8a..0x39ba0: 12, 14, 15, 16, 19, 21, 22 — MT6752,
 * Denali-1/2/3, MT8163, MT6755, MT6797; val_types_public.h:62-84).  The
 * stock gate additionally requires its ViLTE and WFD mode flags clear;
 * the open driver has no such modes, so they are always clear here
 * (SPEC.md 8.2). */
static int rc_chip_supported(uint32_t chip_name)
{
    switch (chip_name) {
    case 12: case 14: case 15: case 16: case 19: case 21: case 22:
        return 1;
    default:
        return 0;
    }
}

#define LOCK_TIMEOUT_MS 1000
#define ISR_TIMEOUT_MS  50

typedef enum {
    FT_FIRST_IDR, FT_IDR, FT_FIRST_P, FT_P
} frame_type_t;

typedef struct {
    int magic;
    VENC_DRV_VIDEO_FORMAT_T fmt;
    /* ION */
    venc_ion_buf_t ctx872;      /* create-time, mirrors the stock sequence */
    venc_ion_buf_t ctx256;      /* create-time, mirrors the stock sequence */
    venc_ion_buf_t lock200;     /* the lock handle the ioctls are keyed on */
    venc_ion_buf_t w[WORK_BUF_N];
    int work_allocated;
    /* /dev/Vcodec */
    int fd_val;                 /* first open: power, lock, ISR */
    int fd_hal;                 /* second open: the register window */
    void *reg_va;
    venc_reg_handle_t reg_h;
    int m4u_fd;
    int powered;
    /* parameters */
    VENC_DRV_PARAM_ENC_T enc;
    VENC_DRV_PARAM_ENC_EXTRA_T extra;
    int have_param;
    uint8_t *rcpu;
    size_t rcpu_len;
    uint32_t chip_name;             /* config chip.name (SPEC.md 8.6) */
    /* driver-side rate control (SPEC.md 8.2): the stock driver's
     * H264_BitRateAdjustment state, mirrored field for field */
    int rc_on;                      /* the stock handle+0x7bc gate */
    uint32_t rc_ec;                 /* handle+0xec: 8x EMA of produced bytes */
    uint32_t rc_fc;                 /* handle+0xfc: the 0x50 high byte */
    uint32_t rc_f0;                 /* handle+0xf0: the RC target */
    uint32_t rc_fps;                /* handle+0x94: fps from the Q16 field */
    /* frame state */
    uint32_t frame_idx;
    const char *conf_path;
} venc_ctx_t;

#define CTX_MAGIC 0x56454e43  /* "VENC" */

/* One H264_BitRateAdjustment call, after a frame completed: `produced` is
 * the register 0x98 readback, `counter` the frame index (the stock
 * handle+0x4f4, incremented after this call).  All arithmetic is uint32_t,
 * matching the stock's wrapping 32-bit ops; the ratio comparisons are
 * binary64, matching its VFP doubles — including the inf/NaN results when
 * the target or the produced count is zero, which fall through to a step
 * of 7 exactly like the stock's unordered-compare chain (SPEC.md 8.2). */
static void rc_update(venc_ctx_t *c, uint32_t produced, uint32_t counter)
{
    uint32_t r1;
    double ratio;

    if (!c->rc_on)
        return;
    if (counter == 0) {
        c->rc_ec = produced << 3;
        return;
    }
    c->rc_ec = (produced * 8u + 7u * c->rc_ec) >> 3;
    if (counter <= RC_AFTER)
        return;
    r1 = c->rc_ec * c->rc_fps;
    if (r1 > c->rc_f0) {
        ratio = c->rc_f0 ? (double)r1 / (double)c->rc_f0 : INFINITY;
        c->rc_fc += rc_step(ratio);
    } else if (c->rc_fc > RC_MIN) {
        ratio = r1 ? (double)c->rc_f0 / (double)r1
                   : (c->rc_f0 ? INFINITY : NAN);
        c->rc_fc -= rc_step(ratio);
    }
    if (c->rc_fc < RC_MIN)
        c->rc_fc = RC_MIN;
    else if (c->rc_fc > RC_MAX)
        c->rc_fc = RC_MAX;
}

/* ---- process-wide ION client and allocation registry ------------------ */

/* The stock utility opens one ION client per process, lazily, on the first
 * allocation (SPEC.md 4). */
static int s_ion_fd = -1;

/* Set by venc_drv_set_config_path (tests); copied into each new context. */
static const char *s_conf_path;

static int ion_fd(void)
{
    if (s_ion_fd < 0)
        s_ion_fd = venc_ion_open();
    return s_ion_fd;
}

/* Every buffer allocated through eVideoMemAlloc, so eVideoMemFree and the
 * cache maintenance can find the handle again from the user's record. */
#define MAX_ALLOCS 64
static struct {
    void *va;
    venc_ion_buf_t buf;
} s_allocs[MAX_ALLOCS];
static int s_nallocs;

static int alloc_register(const venc_ion_buf_t *buf)
{
    if (s_nallocs >= MAX_ALLOCS)
        return -1;
    s_allocs[s_nallocs].va = buf->va;
    s_allocs[s_nallocs].buf = *buf;
    s_nallocs++;
    return 0;
}

static venc_ion_buf_t *alloc_find(const void *va)
{
    int i;

    for (i = 0; i < s_nallocs; i++)
        if (s_allocs[i].va == va)
            return &s_allocs[i].buf;
    return NULL;
}

static void alloc_forget(const void *va)
{
    int i;

    for (i = 0; i < s_nallocs; i++) {
        if (s_allocs[i].va == va) {
            s_allocs[i] = s_allocs[--s_nallocs];
            return;
        }
    }
}

/* Allocates one ION buffer the way the stock eVideoMemAlloc does and
 * registers it. */
static int mem_alloc(venc_ion_buf_t *buf, size_t len, size_t align)
{
    if (venc_ion_alloc(ion_fd(), buf, len, align) != 0)
        return -1;
    if (alloc_register(buf) != 0) {
        venc_ion_free(ion_fd(), buf);
        return -1;
    }
    return 0;
}

static void mem_free(venc_ion_buf_t *buf)
{
    if (!buf->va)
        return;
    alloc_forget(buf->va);
    venc_ion_free(ion_fd(), buf);
}

/* ---- exported eVideoMemAlloc / eVideoMemFree --------------------------- */

VAL_RESULT_T eVideoMemAlloc(VAL_MEMORY_T *a_prParam, VAL_UINT32_T a_u4ParamSize)
{
    venc_ion_buf_t buf;

    /* The stock library rejects any parameter size other than 0x58
     * (include/vcodec_abi.h); only VAL_MEM_TYPE_FOR_HW_CACHEABLE with
     * VAL_MEM_CODEC_FOR_VENC was ever probed (SPEC.md 4), other types are
     * refused here rather than guessed. */
    if (!a_prParam || a_u4ParamSize != sizeof(VAL_MEMORY_T))
        return VAL_RESULT_INVALID_PARAMETER;
    if (a_prParam->eMemType != VAL_MEM_TYPE_FOR_HW_CACHEABLE ||
        a_prParam->eMemCodec != VAL_MEM_CODEC_FOR_VENC)
        return VAL_RESULT_INVALID_PARAMETER;
    if (mem_alloc(&buf, (size_t)a_prParam->u4MemSize,
                  (size_t)a_prParam->eAlignment) != 0)
        return VAL_RESULT_INVALID_MEMORY;
    a_prParam->pvMemVa = buf.va;
    a_prParam->pvMemPa = (VAL_VOID_T *)(uintptr_t)buf.mva;
    a_prParam->pvAlignMemVa = buf.va;
    a_prParam->pvAlignMemPa = (VAL_VOID_T *)(uintptr_t)buf.mva;
    a_prParam->pIonBufhandle = (struct ion_handle *)(uintptr_t)buf.handle;
    a_prParam->i4IonShareFd = (VAL_UINT32_T)buf.share_fd;
    return VAL_RESULT_NO_ERROR;
}

VAL_RESULT_T eVideoMemFree(VAL_MEMORY_T *a_prParam, VAL_UINT32_T a_u4ParamSize)
{
    venc_ion_buf_t *buf;

    if (!a_prParam || a_u4ParamSize != sizeof(VAL_MEMORY_T))
        return VAL_RESULT_INVALID_PARAMETER;
    buf = alloc_find(a_prParam->pvMemVa);
    if (!buf)
        return VAL_RESULT_INVALID_MEMORY;
    mem_free(buf);
    return VAL_RESULT_NO_ERROR;
}

/* ---- internal helpers: power, lock, ISR, M4U -------------------------- */

static int power_ctrl(venc_ctx_t *c, int on)
{
    VAL_POWER_T p;

    memset(&p, 0, sizeof(p));
    p.pvHandle = c;
    p.u4HandleSize = sizeof(*c);
    p.eDriverType = VAL_DRIVER_TYPE_H264_ENC;
    p.fgEnable = on ? 1 : 0;
    /* The kernel returns 0xFF on success, negative on failure
     * (videocodec_kernel_driver_D1.c:1630). */
    return ioctl(c->fd_val, on ? VCODEC_INC_PWR_USER : VCODEC_DEC_PWR_USER, &p);
}

static int emi_ctrl(venc_ctx_t *c, int inc)
{
    uint32_t counter = 0;

    /* The kernel keeps the counter and copies it back (D1.c:1349-1432). */
    return ioctl(c->fd_val,
                 inc ? VCODEC_INC_ENC_EMI_USER : VCODEC_DEC_ENC_EMI_USER,
                 &counter);
}

static void fill_lock(venc_ctx_t *c, VAL_HW_LOCK_T *l, uint32_t timeout_ms)
{
    memset(l, 0, sizeof(*l));
    l->pvHandle = c->lock200.va;
    l->u4HandleSize = (VAL_UINT32_T)c->lock200.len;
    l->u4TimeoutMs = timeout_ms;
    l->eDriverType = VAL_DRIVER_TYPE_H264_ENC;
    l->bSecureInst = 0;
}

static int hw_lock(venc_ctx_t *c)
{
    VAL_HW_LOCK_T l;

    fill_lock(c, &l, LOCK_TIMEOUT_MS);
    return ioctl(c->fd_val, VCODEC_LOCKHW, &l);
}

static int hw_unlock(venc_ctx_t *c)
{
    VAL_HW_LOCK_T l;

    fill_lock(c, &l, LOCK_TIMEOUT_MS);
    return ioctl(c->fd_val, VCODEC_UNLOCKHW, &l);
}

/* Waits for the frame-done interrupt; returns the status word the kernel
 * copied back (u4IrqStatus[0], D1.c:1286-1295), or -1. */
static int wait_isr(venc_ctx_t *c)
{
    VAL_ISR_T isr;

    memset(&isr, 0, sizeof(isr));
    isr.pvHandle = c->lock200.va;
    isr.u4HandleSize = (VAL_UINT32_T)c->lock200.len;
    isr.eDriverType = VAL_DRIVER_TYPE_H264_ENC;
    isr.u4TimeoutMs = ISR_TIMEOUT_MS;
    if (ioctl(c->fd_val, VCODEC_WAITISR, &isr) < 0)
        return -1;
    return (int)isr.u4IrqStatus[0];
}

static int m4u_config_ports(venc_ctx_t *c)
{
    unsigned char ports[M4U_PORT_ARRAY_LEN];
    size_t i;

    memset(ports, 0, sizeof(ports));
    for (i = 0; i < sizeof(k_m4u_ports); i++)
        ports[k_m4u_ports[i]] = M4U_PORT_ATTR;
    c->m4u_fd = open(M4U_DEV_NODE, O_RDONLY | O_CLOEXEC);
    if (c->m4u_fd < 0)
        return -1;
    return ioctl(c->m4u_fd, M4U_T_CONFIG_PORT_ARRAY, ports) < 0 ? -1 : 0;
}

/* ---- parameter validation (SPEC.md 11.3) ------------------------------- */

/* The probed grid of SPEC.md 8: every range below is a range a register
 * formula was actually verified on.  A combination outside it has no
 * evidence behind it and is refused rather than guessed. */
static int params_supported(const VENC_DRV_PARAM_ENC_T *enc,
                            const VENC_DRV_PARAM_ENC_EXTRA_T *extra)
{
    if (enc->eVEncFormat != VENC_DRV_YUV_FORMAT_YV12)
        return 0;                       /* only YV12 was ever accepted */
    if (enc->u4Width < 128 || enc->u4Width > 1600)
        return 0;                       /* 0x28 formula proven on 128..1600 */
    if (enc->u4Height < 100 || enc->u4Height > 480)
        return 0;                       /* proven on 100..480 */
    if ((enc->u4Width | enc->u4Height) & 1u)
        return 0;                       /* odd sizes never probed; the SPS
                                         * crop offsets would be fractional
                                         * (SPEC.md 9) */
    if (extra->u4BitRate < 64000 || extra->u4BitRate > 2000000)
        return 0;                       /* 0x48 word and RC target proven on
                                         * 64000..2000000 bps (64..2000 kbps,
                                         * SPEC.md 8.6) */
    if (enc->eFrameRate != 15 && enc->eFrameRate != 30)
        return 0;                       /* 0x4c proven on 15 and 30 fps */
    if (extra->u4IntraFrameRate < 1 || extra->u4IntraFrameRate > 60)
        return 0;                       /* 0x04 and IDR period proven 10..60 */
    if (enc->u4NumBFrm != 0 || enc->fgInterlace || enc->fgUseMCI ||
        enc->fgMultiSlice || enc->fgMBAFF || extra->u4UseMBAFF)
        return 0;                       /* never probed non-zero */
    return 1;
}

/* ---- the register program (SPEC.md 8.1-8.4) ---------------------------- */

static uint32_t cfg_intra_word(const venc_ctx_t *c)
{
    return 0x58000000u + c->extra.u4IntraFrameRate * 0x4001u;
}

static uint32_t cfg_profile_word(const venc_ctx_t *c)
{
    return c->enc.u4Profile == 1 ? CFG_PROFILE_BASE : CFG_PROFILE_OTHER;
}

static uint32_t cfg_30_word(const venc_ctx_t *c)
{
    if (c->enc.u4Profile == 1)
        return CFG_30_BASE;
    if (c->enc.u4Profile == 4)
        return CFG_30_MAIN;
    return CFG_30_OTHER;
}

static uint32_t cfg_mb_dim_word(const venc_ctx_t *c)
{
    uint32_t w_mbs = (c->enc.u4Width + 15u) / 16u;
    uint32_t h_mbs = (c->enc.u4Height + 15u) / 16u;

    return (w_mbs * h_mbs) << 16 | h_mbs << 8 | w_mbs;
}

static uint32_t cfg_28_word(const venc_ctx_t *c)
{
    uint32_t w = c->enc.u4Width, h = c->enc.u4Height;
    uint32_t w_mbs = (w + 15u) / 16u, h_mbs = (h + 15u) / 16u;
    uint32_t hi = 0x6000u + (((w + 31u) >> 5) << 6) + (w >> 9);
    uint32_t lo = ((w_mbs << 11) + (h_mbs * 16u - h)) & 0xffffu;

    return hi << 16 | lo;
}

static uint32_t cfg_bitrate_word(const venc_ctx_t *c)
{
    return 0x00040000u | (c->extra.u4BitRate / 1000u);
}

/* Register 0x50: (handle+0xfc << 8) | handle+0x100, written twice per frame
 * while the rate control gate is on (SPEC.md 8.2). */
static uint32_t cfg_50_word(const venc_ctx_t *c)
{
    return (c->rc_fc << 8) | RC_LOW_BYTE;
}

/* Register 0x12c: 0x600 for the chip names whose (name & ~4) == 9 or
 * (name & ~2) == 20, else 0x1f4 (H264_SeqLvlMMRSetting 0x35e5e..0x35e86;
 * SPEC.md 8.2).  The stock write is additionally skipped when its
 * handle+0x5dc flag is clear; what that flag means is unknown (SPEC.md
 * 8.6) — it is set in every probed configuration, so the open driver
 * always writes. */
static uint32_t cfg_12c_word(const venc_ctx_t *c)
{
    uint32_t n = c->chip_name;

    return ((n & ~4u) == 9u || (n & ~2u) == 20u) ? 0x600u : 0x1f4u;
}

/* Register 0x1c: the frame counter rounded down to a GOP multiple,
 * (counter / gop) * gop with gop = u4IntraFrameRate (H264_FrmLvlMMRSetting
 * 0x361ba..0x361ce; SPEC.md 8.3).  Registers 0x14 and 0x18 carry the plain
 * counter. */
static uint32_t cfg_1c_word(const venc_ctx_t *c, uint32_t idx)
{
    uint32_t gop = c->extra.u4IntraFrameRate;

    return gop ? (idx / gop) * gop : 0u;
}

static uint32_t cfg_framerate_word(const venc_ctx_t *c)
{
    return ((uint32_t)c->enc.eFrameRate << 16) | 0x0503u;
}

static frame_type_t frame_type_of(const venc_ctx_t *c, uint32_t idx)
{
    uint32_t intra = c->extra.u4IntraFrameRate;

    if (idx == 0)
        return FT_FIRST_IDR;
    if (idx % intra == 0)
        return FT_IDR;
    if ((idx - 1) % intra == 0)
        return FT_FIRST_P;
    return FT_P;
}

static uint32_t frame_word_of(frame_type_t t)
{
    switch (t) {
    case FT_FIRST_IDR: return FRAME_FIRST_IDR;
    case FT_IDR:       return FRAME_IDR;
    case FT_FIRST_P:  return FRAME_FIRST_P;
    default:           return FRAME_P;
    }
}

/* Programs the configuration words, in the stock driver's order
 * (SPEC.md 8.1). */
static void program_config(venc_ctx_t *c)
{
    void *h = &c->reg_h;

    H264_WriteHW(h, REG_CFG_INTRA, cfg_intra_word(c));
    H264_WriteHW(h, REG_CFG_08, CFG_08_VAL);
    H264_WriteHW(h, REG_CFG_PROFILE, cfg_profile_word(c));
    H264_WriteHW(h, REG_MB_DIM, cfg_mb_dim_word(c));
    H264_WriteHW(h, REG_CFG_28, cfg_28_word(c));
    H264_WriteHW(h, REG_CFG_30, cfg_30_word(c));
    H264_WriteHW(h, REG_BITRATE, cfg_bitrate_word(c));
    H264_WriteHW(h, REG_FRAMERATE, cfg_framerate_word(c));
    /* 0x50 and 0x12c: written only while the rate-control gate is on,
     * with the chip-name-dependent value (SPEC.md 8.2). */
    if (c->rc_on)
        H264_WriteHW(h, REG_CFG_50, cfg_50_word(c));
    H264_WriteHW(h, REG_CFG_12c, cfg_12c_word(c));
}

/* Programs the buffer addresses, in the stock driver's order (SPEC.md
 * 8.1/8.4).  Buffer physical addresses are stored >>4.  The work-buffer
 * pairs rotate with the frame index parity.  Register 0x68 carries the
 * bitstream buffer's size in 128-byte units (rBSAddr.u4Size >> 7), written
 * just before the bitstream PA — H264_EncodeFramePartEnc 0x36ede..0x36ee6
 * (SPEC.md 8.2); round 1 recorded it as the constant 0x800 only because
 * every probe used a 256 KiB bitstream buffer (262144 >> 7 = 0x800). */
static void program_buffers(venc_ctx_t *c, uint32_t frm_pa, uint32_t bs_pa,
                            uint32_t bs_size, uint32_t idx)
{
    void *h = &c->reg_h;
    /* The plane geometry is the buffer geometry (u4BufWidth/u4BufHeight,
     * the stock handle+28/+32), not the display size.  YV12 (format 5)
     * layout per H264_EncodeFrameEnc 0x38f14..0x38fae (SPEC.md 8.4): Y at
     * the frame PA (0x6c), V at +bufW*bufH (0x94), U at +bufW*bufH +
     * (bufH/2)*align16(bufW/2) (0x70) — the chroma stride is
     * align16(bufW/2), not bufW/2, so a width that is not a multiple of 32
     * needs more than w*h*3/2 bytes of frame buffer. */
    uint32_t bw = c->enc.u4BufWidth, bh = c->enc.u4BufHeight;
    uint32_t y_pa = frm_pa;
    uint32_t v_pa = frm_pa + bw * bh;
    uint32_t u_pa = v_pa + (bh / 2u) * ((bw / 2u + 15u) & ~15u);
    /* even idx: 74=W4 78=W5 7c=W2 80=W3 84=W6 88=W7; odd swaps the pairs */
    static const unsigned char even_map[6] = { 4, 5, 2, 3, 6, 7 };
    static const unsigned char odd_map[6]  = { 2, 3, 4, 5, 7, 6 };
    static const uint32_t regs[6] = {
        REG_WB_74, REG_WB_78, REG_WB_7c, REG_WB_80, REG_WB_84, REG_WB_88
    };
    const unsigned char *map = (idx & 1u) ? odd_map : even_map;
    int i;

    H264_WriteHW(h, REG_CFG_68, bs_size >> 7);
    H264_WriteHW(h, REG_BS_PA, bs_pa >> 4);
    H264_WriteHW(h, REG_Y_PA, y_pa >> 4);
    H264_WriteHW(h, REG_U_PA, u_pa >> 4);
    H264_WriteHW(h, REG_V_PA, v_pa >> 4);
    for (i = 0; i < 6; i++)
        H264_WriteHW(h, regs[i], c->w[map[i]].mva >> 4);
    H264_WriteHW(h, REG_RCPU_PA, c->w[WORK_RCPU].mva >> 4);
    H264_WriteHW(h, REG_W0_PA, c->w[0].mva >> 4);
}

/* Cache maintenance before the engine reads the buffers: flush by handle
 * (SPEC.md 11.1), never the stock driver's flush-all. */
static void flush_input_buffers(venc_ctx_t *c, const void *frm_va,
                                const void *bs_va)
{
    int fd = ion_fd();
    int i;
    venc_ion_buf_t *b;

    b = alloc_find(frm_va);
    if (b)
        venc_ion_flush(fd, b, b->len);
    for (i = 0; i < WORK_BUF_N; i++)
        if (c->w[i].va)
            venc_ion_flush(fd, &c->w[i], c->w[i].len);
    b = alloc_find(bs_va);
    if (b)
        venc_ion_flush(fd, b, b->len);
}

/* ---- eVEncDrv* -------------------------------------------------------- */

VENC_DRV_MRESULT_T eVEncDrvCreate(VAL_HANDLE_T *a_phHandle,
                                  VENC_DRV_VIDEO_FORMAT_T a_eVideoFormat)
{
    venc_ctx_t *c;

    if (!a_phHandle)
        return VENC_DRV_MRESULT_FAIL;
    if (a_eVideoFormat != VENC_DRV_VIDEO_FORMAT_H264)
        return VENC_DRV_MRESULT_FAIL;   /* only the H.264 path is open */
    c = calloc(1, sizeof(*c));
    if (!c)
        return VENC_DRV_MRESULT_FAIL;
    c->magic = CTX_MAGIC;
    c->fmt = a_eVideoFormat;
    c->fd_val = -1;
    c->fd_hal = -1;
    c->m4u_fd = -1;
    c->conf_path = s_conf_path;
    /* The two create-time buffers of the stock driver (SPEC.md 4); the open
     * driver keeps no state in them, they keep the ION sequence identical. */
    if (mem_alloc(&c->ctx872, 872, 32) != 0 ||
        mem_alloc(&c->ctx256, 256, 32) != 0) {
        mem_free(&c->ctx256);
        mem_free(&c->ctx872);
        free(c);
        return VENC_DRV_MRESULT_FAIL;
    }
    *a_phHandle = (VAL_HANDLE_T)c;
    return VENC_DRV_MRESULT_OK;
}

VENC_DRV_MRESULT_T eVEncDrvInit(VAL_HANDLE_T a_hHandle)
{
    venc_ctx_t *c = (venc_ctx_t *)a_hHandle;

    if (!c || c->magic != CTX_MAGIC)
        return VENC_DRV_MRESULT_FAIL;
    c->fd_val = open(VENC_DEV_NODE, O_RDWR | O_CLOEXEC);
    if (c->fd_val < 0)
        return VENC_DRV_MRESULT_FAIL;
    if (power_ctrl(c, 1) < 0 || emi_ctrl(c, 1) < 0)
        goto fail;
    c->powered = 1;
    /* The lock handle buffer the LOCKHW/WAITISR ioctls are keyed on
     * (SPEC.md 4: 200 bytes, align 1). */
    if (mem_alloc(&c->lock200, 200, 1) != 0)
        goto fail;
    c->fd_hal = open(VENC_DEV_NODE, O_RDWR | O_CLOEXEC);
    if (c->fd_hal < 0)
        goto fail;
    c->reg_va = mmap(NULL, VENC_REG_LEN, PROT_READ | PROT_WRITE, MAP_SHARED,
                     c->fd_hal, (off_t)VENC_REG_PA);
    if (c->reg_va == MAP_FAILED) {
        c->reg_va = NULL;
        goto fail;
    }
    c->reg_h.pad0 = 0;
    c->reg_h.base_va = (uint32_t)(uintptr_t)c->reg_va;
    if (m4u_config_ports(c) < 0)
        goto fail;
    return VENC_DRV_MRESULT_OK;

fail:
    eVEncDrvDeInit(a_hHandle);
    return VENC_DRV_MRESULT_FAIL;
}

VENC_DRV_MRESULT_T eVEncDrvSetParam(VAL_HANDLE_T a_hHandle,
                                    VENC_DRV_SET_TYPE_T a_eType,
                                    VAL_VOID_T *a_pvInParam,
                                    VAL_VOID_T *a_pvOutParam)
{
    venc_ctx_t *c = (venc_ctx_t *)a_hHandle;
    const VENC_DRV_PARAM_ENC_T *enc;
    const VENC_DRV_PARAM_ENC_EXTRA_T *extra;
    size_t wsize[WORK_BUF_N];
    uint32_t kbps, pixels;
    int i;

    (void)a_pvOutParam;
    if (!c || c->magic != CTX_MAGIC || !a_pvInParam)
        return VENC_DRV_MRESULT_FAIL;
    if (a_eType != VENC_DRV_SET_TYPE_PARAM_ENC)
        return VENC_DRV_MRESULT_FAIL;   /* other set types unprobed (SPEC.md 8) */
    if (c->have_param)
        return VENC_DRV_MRESULT_FAIL;   /* re-configuration unprobed */
    enc = (const VENC_DRV_PARAM_ENC_T *)a_pvInParam;
    if (!enc->pvExtraEnc)
        return VENC_DRV_MRESULT_FAIL;
    extra = (const VENC_DRV_PARAM_ENC_EXTRA_T *)enc->pvExtraEnc;
    if (!params_supported(enc, extra))
        return VENC_DRV_MRESULT_FAIL;
    if (venc_conf_chip_name(c->conf_path, &c->chip_name) != 0) {
        fprintf(stderr, "venc: chip.name missing from configuration\n");
        return VENC_DRV_MRESULT_FAIL;
    }
    c->enc = *enc;
    c->extra = *extra;
    /* The work buffers, in the stock driver's allocation order (SPEC.md
     * 8.4), then the RCPU image into W1 — the bytes the stock driver copies
     * from its own .rodata, here read from the phone's stock library and
     * hash-checked (SPEC.md 4b, venc_rcpu.c). */
    work_sizes(enc->u4Width, enc->u4Height, wsize);
    for (i = 0; i < WORK_BUF_N; i++) {
        if (mem_alloc(&c->w[i], wsize[i], 128) != 0)
            goto fail;
    }
    c->work_allocated = 1;
    c->rcpu = venc_rcpu_load(c->conf_path, &c->rcpu, &c->rcpu_len);
    if (!c->rcpu || c->rcpu_len != wsize[WORK_RCPU]) {
        fprintf(stderr, "venc: RCPU image unavailable, encoder disabled\n");
        goto fail;
    }
    memcpy(c->w[WORK_RCPU].va, c->rcpu, c->rcpu_len);
    /* The stock driver flushes the whole cache here (flush-all); the open
     * driver flushes the work buffers by handle (SPEC.md 11.1). */
    for (i = 0; i < WORK_BUF_N; i++)
        venc_ion_flush(ion_fd(), &c->w[i], c->w[i].len);
    /* The rate-control setup of H264_SetEncParam (0x39b80..0x39c34;
     * SPEC.md 8.2): the gate, the target f0, the EMA and the stepping
     * value.  kbps is handle+0x90 (u4BitRate / 1000 — the interface takes
     * bps, SPEC.md 8.6), the fps handle+0x94 (the high half of the Q16
     * frame rate).  The stock computes f0 in wrapping 32-bit arithmetic;
     * so does this. */
    kbps = extra->u4BitRate / 1000u;
    pixels = enc->u4Width * enc->u4Height;
    c->rc_fps = (extra->u4FrameRateQ16 >> 16) & 0xffffu;
    c->rc_f0 = pixels >= 921600u ? (kbps * 128000u) / 100u : kbps * 1000u;
    c->rc_ec = 0;
    c->rc_fc = c->chip_name == 22u ? 38u : RC_MIN;   /* 0x39c24..0x39c2e */
    c->rc_on = rc_chip_supported(c->chip_name);
    c->have_param = 1;
    c->frame_idx = 0;
    return VENC_DRV_MRESULT_OK;

fail:
    for (i = 0; i < WORK_BUF_N; i++)
        mem_free(&c->w[i]);
    c->work_allocated = 0;
    free(c->rcpu);
    c->rcpu = NULL;
    c->rcpu_len = 0;
    return VENC_DRV_MRESULT_FAIL;
}

VENC_DRV_MRESULT_T eVEncDrvGetParam(VAL_HANDLE_T a_hHandle,
                                    VENC_DRV_GET_TYPE_T a_eType,
                                    VAL_VOID_T *a_pvInParam,
                                    VAL_VOID_T *a_pvOutParam)
{
    (void)a_hHandle; (void)a_eType; (void)a_pvInParam; (void)a_pvOutParam;
    return VENC_DRV_MRESULT_FAIL;       /* unprobed (SPEC.md 8) */
}

/* Writes a sequence header into the bitstream buffer with the CPU; no lock,
 * no registers (SPEC.md 9). */
static VENC_DRV_MRESULT_T encode_header(venc_ctx_t *c, VENC_DRV_START_OPT_T opt,
                                        VENC_DRV_PARAM_BS_BUF_T *bs,
                                        VENC_DRV_DONE_RESULT_T *res)
{
    venc_header_cfg_t cfg;
    uint8_t *dst;
    size_t cap, n = 0;

    cfg.width = c->enc.u4Width;
    cfg.height = c->enc.u4Height;
    cfg.profile_enum = c->enc.u4Profile;
    dst = (uint8_t *)(uintptr_t)bs->rBSAddr.u4VA;
    cap = (size_t)bs->rBSAddr.u4Size;
    if (!dst || cap == 0)
        return VENC_DRV_MRESULT_FAIL;
    switch (opt) {
    case VENC_DRV_START_OPT_ENCODE_SEQUENCE_HEADER:
        n = venc_write_sps_pps(dst, cap, &cfg);
        break;
    case VENC_DRV_START_OPT_ENCODE_SEQUENCE_HEADER_H264_SPS:
        n = venc_write_sps(dst, cap, &cfg);
        break;
    case VENC_DRV_START_OPT_ENCODE_SEQUENCE_HEADER_H264_PPS:
        n = venc_write_pps(dst, cap, &cfg);
        break;
    default:
        return VENC_DRV_MRESULT_FAIL;
    }
    if (n == 0)
        return VENC_DRV_MRESULT_FAIL;
    bs->u4BSSize = (VAL_ULONG_T)n;
    /* The stock driver reports msg=0 (MESSAGE_NONE) for header writes. */
    res->eMessage = VENC_DRV_MESSAGE_NONE;
    return VENC_DRV_MRESULT_OK;
}

VENC_DRV_MRESULT_T eVEncDrvEncode(VAL_HANDLE_T a_hHandle,
                                  VENC_DRV_START_OPT_T a_eOpt,
                                  VENC_DRV_PARAM_FRM_BUF_T *a_prFrmBuf,
                                  VENC_DRV_PARAM_BS_BUF_T *a_prBSBuf,
                                  VENC_DRV_DONE_RESULT_T *a_prResult)
{
    venc_ctx_t *c = (venc_ctx_t *)a_hHandle;
    void *h;
    frame_type_t ft;
    uint32_t idx, produced;
    int status;

    if (!c || c->magic != CTX_MAGIC || !a_prBSBuf || !a_prResult)
        return VENC_DRV_MRESULT_FAIL;
    if (!c->have_param)
        return VENC_DRV_MRESULT_FAIL;
    h = &c->reg_h;

    if (a_eOpt == VENC_DRV_START_OPT_ENCODE_SEQUENCE_HEADER ||
        a_eOpt == VENC_DRV_START_OPT_ENCODE_SEQUENCE_HEADER_H264_SPS ||
        a_eOpt == VENC_DRV_START_OPT_ENCODE_SEQUENCE_HEADER_H264_PPS)
        return encode_header(c, a_eOpt, a_prBSBuf, a_prResult);

    /* The stock driver rejects a key-frame request before any hardware
     * traffic, reports msg=0 and consumes no frame index (SPEC.md 8.3). */
    if (a_eOpt == VENC_DRV_START_OPT_ENCODE_KEY_FRAME) {
        a_prResult->eMessage = VENC_DRV_MESSAGE_NONE;
        return VENC_DRV_MRESULT_OK;
    }
    if (a_eOpt != VENC_DRV_START_OPT_ENCODE_FRAME)
        return VENC_DRV_MRESULT_FAIL;   /* FINAL/DUMMY_NAL unprobed */

    idx = c->frame_idx;
    ft = frame_type_of(c, idx);

    if (hw_lock(c) < 0)
        return VENC_DRV_MRESULT_FAIL;

    /* Reset poll on 0xa8: W 0, W 0, R, W 1, R (SPEC.md 8.1). */
    H264_WriteHW(h, REG_RESET, 0);
    H264_WriteHW(h, REG_RESET, 0);
    (void)H264_ReadHW(h, REG_RESET);
    H264_WriteHW(h, REG_RESET, 1);
    (void)H264_ReadHW(h, REG_RESET);

    program_config(c);

    H264_WriteHW(h, REG_FRAME_WORD, frame_word_of(ft));
    H264_WriteHW(h, REG_FRAME_IDX0, idx);
    H264_WriteHW(h, REG_FRAME_IDX1, idx);
    H264_WriteHW(h, REG_CFG_1c, cfg_1c_word(c, idx));
    /* 0x48/0x4c/0x50 are written a second time with the same values; the
     * second 0x50 write is gated on the rate-control gate like the first
     * (SPEC.md 8.2). */
    H264_WriteHW(h, REG_BITRATE, cfg_bitrate_word(c));
    H264_WriteHW(h, REG_FRAMERATE, cfg_framerate_word(c));
    if (c->rc_on)
        H264_WriteHW(h, REG_CFG_50, cfg_50_word(c));
    H264_WriteHW(h, REG_CFG_124, 0);
    H264_WriteHW(h, REG_CFG_128,
                 c->enc.u4Profile == 1 ? CFG_128_BASE : CFG_128_OTHER);

    program_buffers(c, (uint32_t)a_prFrmBuf->rFrmBufAddr.u4PA,
                    (uint32_t)a_prBSBuf->rBSAddr.u4PA,
                    (uint32_t)a_prBSBuf->rBSAddr.u4Size, idx);

    /* The QP: 0x3f in every probed scenario (SPEC.md 10). */
    H264_WriteHW(h, REG_QP, QP_CONST);

    /* Flush what the engine is about to read, by handle (SPEC.md 11.1),
     * before GO — the stock driver's flush-all sits after GO instead. */
    flush_input_buffers(c, (const void *)(uintptr_t)a_prFrmBuf->rFrmBufAddr.u4VA,
                        (const void *)(uintptr_t)a_prBSBuf->rBSAddr.u4VA);

    H264_WriteHW(h, REG_GO, ft == FT_FIRST_IDR ? GO_FIRST_IDR : GO_OTHER);
    H264_WriteHW(h, REG_IRQ_EN, 1);
    H264_WriteHW(h, REG_IRQ_STATUS, 4);     /* FRM done bit (D2.c:286) */

    status = wait_isr(c);
    if (status < 0) {
        hw_unlock(c);
        a_prResult->eMessage = VENC_DRV_MESSAGE_TIMEOUT;
        return VENC_DRV_MRESULT_FAIL;
    }

    /* The produced size, read back from 0x98 (SPEC.md 4c/10). */
    produced = H264_ReadHW(h, REG_BYTE_COUNT);

    /* The driver-side rate control reacts to the produced size before the
     * frame index advances, exactly where the stock driver calls
     * H264_BitRateAdjustment (H264_EncodeFrameEnc 0x39254..0x3926e;
     * SPEC.md 8.2). */
    rc_update(c, produced, idx);

    /* Invalidate the CPU copy of the bitstream buffer before the caller
     * reads what the engine wrote (SPEC.md 11.1). */
    {
        venc_ion_buf_t *b = alloc_find((const void *)(uintptr_t)a_prBSBuf->rBSAddr.u4VA);
        if (b)
            venc_ion_invalidate(ion_fd(), b, b->len);
    }

    H264_WriteHW(h, REG_IRQ_EN, 0);
    hw_unlock(c);

    a_prBSBuf->u4BSSize = (VAL_ULONG_T)produced;
    a_prResult->eMessage = VENC_DRV_MESSAGE_OK;
    a_prResult->prBSBuf = a_prBSBuf;
    a_prResult->prFrmBuf = a_prFrmBuf;
    a_prResult->fgIsKeyFrm =
        (ft == FT_FIRST_IDR || ft == FT_IDR) ? 1 : 0;
    c->frame_idx++;
    return VENC_DRV_MRESULT_OK;
}

VENC_DRV_MRESULT_T eVEncDrvDeInit(VAL_HANDLE_T a_hHandle)
{
    venc_ctx_t *c = (venc_ctx_t *)a_hHandle;
    int i;

    if (!c || c->magic != CTX_MAGIC)
        return VENC_DRV_MRESULT_FAIL;
    /* The stock driver's teardown order (SPEC.md 4): work buffers in
     * allocation order, the register window, the lock handle, power off. */
    for (i = 0; i < WORK_BUF_N; i++)
        mem_free(&c->w[i]);
    c->work_allocated = 0;
    if (c->reg_va) {
        munmap(c->reg_va, VENC_REG_LEN);
        c->reg_va = NULL;
    }
    if (c->fd_hal >= 0) {
        close(c->fd_hal);
        c->fd_hal = -1;
    }
    mem_free(&c->lock200);
    if (c->powered) {
        emi_ctrl(c, 0);
        power_ctrl(c, 0);
        c->powered = 0;
    }
    if (c->fd_val >= 0) {
        close(c->fd_val);
        c->fd_val = -1;
    }
    if (c->m4u_fd >= 0) {
        close(c->m4u_fd);
        c->m4u_fd = -1;
    }
    c->have_param = 0;
    return VENC_DRV_MRESULT_OK;
}

VENC_DRV_MRESULT_T eVEncDrvRelease(VAL_HANDLE_T a_hHandle,
                                   VENC_DRV_VIDEO_FORMAT_T a_eVideoFormat)
{
    venc_ctx_t *c = (venc_ctx_t *)a_hHandle;

    if (!c || c->magic != CTX_MAGIC)
        return VENC_DRV_MRESULT_FAIL;
    if (a_eVideoFormat != c->fmt)
        return VENC_DRV_MRESULT_FAIL;
    /* The stock driver frees the 256-byte buffer before the 872-byte one. */
    mem_free(&c->ctx256);
    mem_free(&c->ctx872);
    free(c->rcpu);
    c->magic = 0;
    free(c);
    return VENC_DRV_MRESULT_OK;
}

VENC_DRV_MRESULT_T eVEncDrvQueryCapability(VENC_DRV_QUERY_TYPE_T a_eType,
                                           VAL_VOID_T *a_pvInParam,
                                           VAL_VOID_T *a_pvOutParam)
{
    (void)a_eType; (void)a_pvInParam; (void)a_pvOutParam;
    /* Not implemented: the open driver serves the Codec2 component, which
     * takes its capabilities from the media_codecs configuration, not from
     * this query (NOTES.md).  The stock library keeps serving the OMX path. */
    return VENC_DRV_MRESULT_FAIL;
}

void venc_drv_set_config_path(const char *path)
{
    /* Applied to contexts created afterwards; the tests create their
     * context after setting this. */
    s_conf_path = path;
}
