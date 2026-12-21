/* Probe: drive the stock H.264 hardware encoder through a few frames and
 * record what it does (ioctls, register program, bitstream output).
 * Links the stock libraries directly (see qcap_t.c for why). */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <unistd.h>

typedef int32_t  VAL_INT32_T;
typedef uint32_t VAL_UINT32_T;
typedef unsigned long VAL_ULONG_T;
typedef unsigned long VAL_HANDLE_T;
typedef char     VAL_BOOL_T;
typedef void     VAL_VOID_T;

/* val_types_public.h */
typedef struct {
    union { VAL_ULONG_T u4VA; uint64_t u4VA_ext64; };
    union { VAL_ULONG_T u4PA; uint64_t u4PA_ext64; };
    union { VAL_ULONG_T u4Size; uint64_t u4Size_ext64; };
} VAL_MEM_ADDR_T;                 /* 24 bytes on ILP32 */

typedef enum {
    VAL_MEM_TYPE_FOR_SW = 0, VAL_MEM_TYPE_FOR_HW_CACHEABLE = 1,
    VAL_MEM_TYPE_FOR_HW_CACHEABLE_MCI = 2, VAL_MEM_TYPE_FOR_HW_NONCACHEABLE = 3
} VAL_MEM_TYPE_T;
typedef enum { VAL_MEM_ALIGN_1 = 1, VAL_MEM_ALIGN_32 = (1<<5), VAL_MEM_ALIGN_4K = (1<<12) } VAL_MEM_ALIGN_T;
typedef enum { VAL_MEM_CODEC_FOR_VENC = 0, VAL_MEM_CODEC_FOR_VDEC } VAL_MEM_CODEC_T;

typedef struct {                  /* VAL_MEMORY_T, 88 bytes on ILP32 */
    VAL_MEM_TYPE_T eMemType;      /* 0x00 */
    union { VAL_ULONG_T u4MemSize; uint64_t x1; };       /* 0x08 */
    union { VAL_VOID_T *pvMemVa; uint64_t x2; };        /* 0x10 */
    union { VAL_VOID_T *pvMemPa; uint64_t x3; };        /* 0x18 */
    VAL_MEM_ALIGN_T eAlignment;   /* 0x20 */
    union { VAL_VOID_T *pvAlignMemVa; uint64_t x4; };   /* 0x28 */
    union { VAL_VOID_T *pvAlignMemPa; uint64_t x5; };   /* 0x30 */
    VAL_MEM_CODEC_T eMemCodec;    /* 0x38 */
    VAL_UINT32_T i4IonShareFd;    /* 0x3c */
    union { void *pIonBufhandle; uint64_t x6; };        /* 0x40 */
    union { VAL_VOID_T *pvReserved; uint64_t x7; };     /* 0x48 */
    union { VAL_ULONG_T u4ReservedSize; uint64_t x8; }; /* 0x50 */
} VAL_MEMORY_T;

/* venc_drv_if_public.h */
typedef enum { /* VENC_DRV_YUV_FORMAT_T */
    YUV_NONE=0, YUV_GRAY=1, YUV_422=2, YUV_420=3, YUV_411=4, YUV_YV12=5,
    YUV_NV12=6, YUV_NV21=7, YUV_BLK16X32=8, YUV_BLK64X32=9, YUV_YV12_1688=10
} YUVFMT;
typedef enum { /* VENC_DRV_START_OPT_T */
    OPT_NONE=0, OPT_SEQ_HEADER=1, OPT_SPS=2, OPT_PPS=3, OPT_FRAME=4,
    OPT_KEY_FRAME=5, OPT_FINAL=6, OPT_DUMMY_NAL=7
} STARTOPT;
typedef enum { /* VENC_DRV_SET_TYPE_T (only what we use) */
    SET_RST=1, SET_CB=2, SET_PARAM_RC=3, SET_PARAM_ME=4, SET_PARAM_EIS=5,
    SET_PARAM_ENC=6, SET_STATISTIC_ON=7, SET_STATISTIC_OFF=8, SET_OMX_TIDS=9,
    SET_MPEG4_SHORT=10, SET_FORCE_INTRA_ON=11, SET_FORCE_INTRA_OFF=12,
    SET_TIME_LAPSE=13, SET_ALLOC_WORK_BUF=14, SET_DUMP_WORK_BUF=15,
    SET_FREE_WORK_BUF=16, SET_ADJUST_BITRATE=17, SET_I_FRAME_INTERVAL=18,
    SET_WFD_MODE=19, SET_RECORD_SIZE=20, SET_USE_MCI_BUF=21,
    SET_ADJUST_FRAMERATE=22, SET_INIT_QP=23, SET_SKIP_FRAME=24,
    SET_SCENARIO=25, SET_PREPEND_HEADER=26
} SETTYPE;
typedef enum { /* VENC_DRV_GET_TYPE_T */
    GET_UNKNOWN=0, GET_PARAM_RC=1, GET_PARAM_ME=2, GET_PARAM_EIS=3,
    GET_PARAM_ENC=4, GET_STATISTIC=5, GET_CPU_LOADING=6, GET_YUV_FORMAT=7
} GETTYPE;

typedef struct { /* VENC_DRV_PARAM_ENC_T */
    int32_t eVEncFormat; uint32_t u4Profile, u4Level, u4Width, u4Height;
    uint32_t u4BufWidth, u4BufHeight, u4NumPFrm, u4NumBFrm;
    int32_t eFrameRate; VAL_BOOL_T fgInterlace;
    union { VAL_VOID_T *pvExtraEnc; uint64_t x9; };
    VAL_MEMORY_T rExtraEncMem;
    VAL_BOOL_T fgUseMCI, fgMultiSlice, fgMBAFF;
} PARAM_ENC_T;

typedef struct { /* VENC_DRV_PARAM_ENC_EXTRA_T */
    uint32_t u4IntraFrameRate, u4BitRate, u4FrameRateQ16, u4UseMBAFF;
} PARAM_ENC_EXTRA_T;

typedef struct { uint32_t u4TimeStamp[2]; } TIMESTAMP_T;
typedef struct { uint32_t u4X, u4Y; } EIS_INPUT_T;

typedef struct { /* VENC_DRV_PARAM_FRM_BUF_T */
    VAL_MEM_ADDR_T rFrmBufAddr;
    VAL_MEM_ADDR_T rCoarseAddr;
    TIMESTAMP_T rTimeStamp;
    EIS_INPUT_T rEISInput;
    uint32_t rSecMemHandle;
} PARAM_FRM_BUF_T;

typedef struct { /* VENC_DRV_PARAM_BS_BUF_T */
    VAL_MEM_ADDR_T rBSAddr;
    union { VAL_ULONG_T u4BSStartVA; uint64_t x10; };
    union { VAL_ULONG_T u4BSSize; uint64_t x11; };
    TIMESTAMP_T rTimeStamp;
    uint32_t rSecMemHandle;
} PARAM_BS_BUF_T;

typedef struct { /* VENC_DRV_DONE_RESULT_T */
    int32_t eMessage;
    union { PARAM_BS_BUF_T *prBSBuf; uint64_t x12; };
    union { PARAM_FRM_BUF_T *prFrmBuf; uint64_t x13; };
    VAL_BOOL_T fgIsKeyFrm;
    uint32_t u4HWEncodeTime;
} DONE_RESULT_T;

extern int eVEncDrvCreate(VAL_HANDLE_T *h, int fmt);
extern int eVEncDrvInit(VAL_HANDLE_T h);
extern int eVEncDrvDeInit(VAL_HANDLE_T h);
extern int eVEncDrvRelease(VAL_HANDLE_T h, int fmt);
extern int eVEncDrvSetParam(VAL_HANDLE_T h, int type, void *in, void *out);
extern int eVEncDrvGetParam(VAL_HANDLE_T h, int type, void *in, void *out);
extern int eVEncDrvEncode(VAL_HANDLE_T h, int opt, PARAM_FRM_BUF_T *frm,
                          PARAM_BS_BUF_T *bs, DONE_RESULT_T *res);
extern int eVideoMemAlloc(VAL_MEMORY_T *p, uint32_t sz);
extern int eVideoMemFree(VAL_MEMORY_T *p, uint32_t sz);

#define W 320
#define H 240
#define BS_SIZE (256*1024)

static VAL_MEMORY_T frm_mem, bs_mem;

static int alloc_buf(VAL_MEMORY_T *m, size_t size, const char *tag)
{
    memset(m, 0, sizeof *m);
    m->eMemType = VAL_MEM_TYPE_FOR_HW_CACHEABLE;
    m->u4MemSize = size;
    m->eAlignment = VAL_MEM_ALIGN_4K;
    m->eMemCodec = VAL_MEM_CODEC_FOR_VENC;
    int r = eVideoMemAlloc(m, sizeof *m);
    printf("alloc %s size=%zu ret=%d va=%p pa=%p\n", tag, size, r,
           m->pvMemVa, m->pvMemPa);
    return r;
}

int main(int argc, char **argv)
{
    int frames = argc > 1 ? atoi(argv[1]) : 3;
    setvbuf(stdout, NULL, _IONBF, 0);
    VAL_HANDLE_T h = 0;
    int r;

    r = eVEncDrvCreate(&h, 5 /* H264 */);
    printf("create ret=%d handle=%lu\n", r, h);
    if (r || !h) return 1;

    /* encoder parameters: 320x240, baseline, 30 fps, 384 kbps, I every 30 */
    PARAM_ENC_EXTRA_T extra;
    memset(&extra, 0, sizeof extra);
    extra.u4IntraFrameRate = 30;
    extra.u4BitRate = 384;             /* kbps */
    extra.u4FrameRateQ16 = 30 << 16;
    extra.u4UseMBAFF = 0;

    PARAM_ENC_T enc;
    memset(&enc, 0, sizeof enc);
    enc.eVEncFormat = YUV_YV12;         /* Android YV12 */
    enc.u4Profile = 1;                  /* baseline */
    enc.u4Level = 11;
    enc.u4Width = W; enc.u4Height = H;
    enc.u4BufWidth = W; enc.u4BufHeight = H;
    enc.u4NumPFrm = 29; enc.u4NumBFrm = 0;
    enc.eFrameRate = 30;
    enc.fgInterlace = 0;
    enc.pvExtraEnc = &extra;
    enc.fgUseMCI = 0; enc.fgMultiSlice = 0; enc.fgMBAFF = 0;

    r = eVEncDrvInit(h);
    printf("init ret=%d\n", r);
    if (r) return 1;

    r = eVEncDrvSetParam(h, SET_PARAM_ENC, &enc, NULL);
    printf("setParam(PARAM_ENC) ret=%d\n", r);

    /* read back what the driver accepted */
    {
        PARAM_ENC_T back; memset(&back, 0xAA, sizeof back);
        r = eVEncDrvGetParam(h, GET_PARAM_ENC, NULL, &back);
        printf("getParam(PARAM_ENC) ret=%d fmt=%d %ux%u buf=%ux%u numP=%u fps=%d\n",
               r, back.eVEncFormat, back.u4Width, back.u4Height,
               back.u4BufWidth, back.u4BufHeight, back.u4NumPFrm, back.eFrameRate);
    }
    {
        int32_t yuv = -1;
        r = eVEncDrvGetParam(h, GET_YUV_FORMAT, NULL, &yuv);
        printf("getParam(YUV_FORMAT) ret=%d yuv=%d\n", r, yuv);
    }

    if (alloc_buf(&frm_mem, W * H * 3 / 2, "frame") ||
        alloc_buf(&bs_mem, BS_SIZE, "bitstream"))
        return 1;

    /* fill the frame with a deterministic pattern */
    {
        uint8_t *p = frm_mem.pvMemVa;
        for (size_t i = 0; i < W * H * 3 / 2; i++)
            p[i] = (uint8_t)(i * 7 + (i >> 8));
    }

    for (int i = 0; i < frames; i++) {
        PARAM_FRM_BUF_T frm; memset(&frm, 0, sizeof frm);
        PARAM_BS_BUF_T bs;  memset(&bs, 0, sizeof bs);
        DONE_RESULT_T res;  memset(&res, 0, sizeof res);

        frm.rFrmBufAddr.u4VA = (VAL_ULONG_T)frm_mem.pvMemVa;
        frm.rFrmBufAddr.u4PA = (VAL_ULONG_T)frm_mem.pvMemPa;
        frm.rFrmBufAddr.u4Size = W * H * 3 / 2;
        frm.rTimeStamp.u4TimeStamp[0] = i * 33333;
        frm.rTimeStamp.u4TimeStamp[1] = 0;

        bs.rBSAddr.u4VA = (VAL_ULONG_T)bs_mem.pvMemVa;
        bs.rBSAddr.u4PA = (VAL_ULONG_T)bs_mem.pvMemPa;
        bs.rBSAddr.u4Size = BS_SIZE;
        bs.u4BSStartVA = (VAL_ULONG_T)bs_mem.pvMemVa;
        bs.u4BSSize = BS_SIZE;

        memset(bs_mem.pvMemVa, 0, 64);
        r = eVEncDrvEncode(h, i == 0 ? OPT_KEY_FRAME : OPT_FRAME,
                           &frm, &bs, &res);
        printf("encode frame %d opt=%d ret=%d msg=%d key=%d hwtime=%u bsSize=%lu\n",
               i, i == 0 ? OPT_KEY_FRAME : OPT_FRAME, r, res.eMessage,
               res.fgIsKeyFrm, res.u4HWEncodeTime, (unsigned long)bs.u4BSSize);
        if (r == 0) {
            uint8_t *b = bs_mem.pvMemVa;
            printf("  bs[0..31]:");
            for (int k = 0; k < 32; k++) printf(" %02x", b[k]);
            printf("\n");
        }
    }

    r = eVEncDrvDeInit(h);
    printf("deinit ret=%d\n", r);
    r = eVEncDrvRelease(h, 5);
    printf("release ret=%d\n", r);
    return 0;
}
