/* Probe v2: drive the stock H.264 hardware encoder with parameterizable
 * settings and many frames, so the register program can be characterized
 * beyond the single configuration of enc_t.c.
 *
 * Environment:
 *   V_W, V_H        frame size (default 320x240)
 *   V_BITRATE       bits per second (default 384000).  The kernel header
 *                   comment says "kbps", but the stock driver divides the
 *                   value by 1000 to get the kbps it programs, and the
 *                   stock OMX component (libMtkOmxVenc.so InitEncParams)
 *                   fills the field with bps-scale defaults (64000 for
 *                   QCIF) — bps is what the interface actually takes
 *                   (SPEC.md 8.6).
 *   V_FPS           frames per second (default 30)
 *   V_INTRA         intra period (default 30)
 *   V_PROFILE       1 baseline, 2 main, 3 high (default 1)
 *   V_LEVEL         level idc (default 11)
 *   V_FRAMES        number of encode calls (default 8)
 *   V_OPTS          comma-separated start options, one per frame
 *                   (default: all 4 = OPT_FRAME; the driver forces the
 *                   first frame to be an IDR itself)
 *   V_PREOPTS       comma-separated options called once after setParam,
 *                   before the frames (SPS/PPS probing)
 *   V_DUMP          bytes of the bitstream buffer printed after each call
 *                   (default 64)
 *
 * All register writes and ioctls land in the emulator trace (EMU_TRACE);
 * this program only prints what the driver returns. */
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

typedef struct {
    union { VAL_ULONG_T u4VA; uint64_t u4VA_ext64; };
    union { VAL_ULONG_T u4PA; uint64_t u4PA_ext64; };
    union { VAL_ULONG_T u4Size; uint64_t u4Size_ext64; };
} VAL_MEM_ADDR_T;

typedef enum {
    VAL_MEM_TYPE_FOR_SW = 0, VAL_MEM_TYPE_FOR_HW_CACHEABLE = 1,
    VAL_MEM_TYPE_FOR_HW_CACHEABLE_MCI = 2, VAL_MEM_TYPE_FOR_HW_NONCACHEABLE = 3
} VAL_MEM_TYPE_T;
typedef enum { VAL_MEM_ALIGN_1 = 1, VAL_MEM_ALIGN_32 = (1<<5), VAL_MEM_ALIGN_4K = (1<<12) } VAL_MEM_ALIGN_T;
typedef enum { VAL_MEM_CODEC_FOR_VENC = 0, VAL_MEM_CODEC_FOR_VDEC } VAL_MEM_CODEC_T;

typedef struct {
    VAL_MEM_TYPE_T eMemType;
    union { VAL_ULONG_T u4MemSize; uint64_t x1; };
    union { VAL_VOID_T *pvMemVa; uint64_t x2; };
    union { VAL_VOID_T *pvMemPa; uint64_t x3; };
    VAL_MEM_ALIGN_T eAlignment;
    union { VAL_VOID_T *pvAlignMemVa; uint64_t x4; };
    union { VAL_VOID_T *pvAlignMemPa; uint64_t x5; };
    VAL_MEM_CODEC_T eMemCodec;
    VAL_UINT32_T i4IonShareFd;
    union { void *pIonBufhandle; uint64_t x6; };
    union { VAL_VOID_T *pvReserved; uint64_t x7; };
    union { VAL_ULONG_T u4ReservedSize; uint64_t x8; };
} VAL_MEMORY_T;

typedef enum {
    YUV_NONE=0, YUV_GRAY=1, YUV_422=2, YUV_420=3, YUV_411=4, YUV_YV12=5,
    YUV_NV12=6, YUV_NV21=7, YUV_BLK16X32=8, YUV_BLK64X32=9, YUV_YV12_1688=10
} YUVFMT;
typedef enum {
    OPT_NONE=0, OPT_SEQ_HEADER=1, OPT_SPS=2, OPT_PPS=3, OPT_FRAME=4,
    OPT_KEY_FRAME=5, OPT_FINAL=6, OPT_DUMMY_NAL=7
} STARTOPT;
typedef enum {
    SET_RST=1, SET_CB=2, SET_PARAM_RC=3, SET_PARAM_ME=4, SET_PARAM_EIS=5,
    SET_PARAM_ENC=6, SET_STATISTIC_ON=7, SET_STATISTIC_OFF=8, SET_OMX_TIDS=9,
    SET_MPEG4_SHORT=10, SET_FORCE_INTRA_ON=11, SET_FORCE_INTRA_OFF=12,
    SET_TIME_LAPSE=13, SET_ALLOC_WORK_BUF=14, SET_DUMP_WORK_BUF=15,
    SET_FREE_WORK_BUF=16, SET_ADJUST_BITRATE=17, SET_I_FRAME_INTERVAL=18,
    SET_WFD_MODE=19, SET_RECORD_SIZE=20, SET_USE_MCI_BUF=21,
    SET_ADJUST_FRAMERATE=22, SET_INIT_QP=23, SET_SKIP_FRAME=24,
    SET_SCENARIO=25, SET_PREPEND_HEADER=26
} SETTYPE;

typedef struct {
    int32_t eVEncFormat; uint32_t u4Profile, u4Level, u4Width, u4Height;
    uint32_t u4BufWidth, u4BufHeight, u4NumPFrm, u4NumBFrm;
    int32_t eFrameRate; VAL_BOOL_T fgInterlace;
    union { VAL_VOID_T *pvExtraEnc; uint64_t x9; };
    VAL_MEMORY_T rExtraEncMem;
    VAL_BOOL_T fgUseMCI, fgMultiSlice, fgMBAFF;
} PARAM_ENC_T;

typedef struct {
    uint32_t u4IntraFrameRate, u4BitRate, u4FrameRateQ16, u4UseMBAFF;
} PARAM_ENC_EXTRA_T;

typedef struct { uint32_t u4TimeStamp[2]; } TIMESTAMP_T;
typedef struct { uint32_t u4X, u4Y; } EIS_INPUT_T;

typedef struct {
    VAL_MEM_ADDR_T rFrmBufAddr;
    VAL_MEM_ADDR_T rCoarseAddr;
    TIMESTAMP_T rTimeStamp;
    EIS_INPUT_T rEISInput;
    uint32_t rSecMemHandle;
} PARAM_FRM_BUF_T;

typedef struct {
    VAL_MEM_ADDR_T rBSAddr;
    union { VAL_ULONG_T u4BSStartVA; uint64_t x10; };
    union { VAL_ULONG_T u4BSSize; uint64_t x11; };
    TIMESTAMP_T rTimeStamp;
    uint32_t rSecMemHandle;
} PARAM_BS_BUF_T;

typedef struct {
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
extern int eVEncDrvEncode(VAL_HANDLE_T h, int opt, PARAM_FRM_BUF_T *frm,
                          PARAM_BS_BUF_T *bs, DONE_RESULT_T *res);
extern int eVideoMemAlloc(VAL_MEMORY_T *p, uint32_t sz);
extern int eVideoMemFree(VAL_MEMORY_T *p, uint32_t sz);

/* Present only when this harness is linked against the open driver
 * (components/venc/src); the stock libraries do not provide it, so the
 * weak reference stays NULL there.  V_CONF points at the device
 * configuration the open driver loads its RCPU image description from. */
extern void venc_drv_set_config_path(const char *path) __attribute__((weak));

static int env_int(const char *name, int def)
{
    const char *e = getenv(name);
    return e ? atoi(e) : def;
}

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

static void dump_bs(const char *tag, int n)
{
    uint8_t *b = bs_mem.pvMemVa;
    int i;
    printf("  %s bs[0..%d]:", tag, n - 1);
    for (i = 0; i < n; i++)
        printf(" %02x", b[i]);
    printf("\n");
}

/* one encode call with the given start option; returns the driver's ret */
static int do_encode(VAL_HANDLE_T h, int opt, int idx, int dump)
{
    PARAM_FRM_BUF_T frm; memset(&frm, 0, sizeof frm);
    PARAM_BS_BUF_T bs;  memset(&bs, 0, sizeof bs);
    DONE_RESULT_T res;  memset(&res, 0, sizeof res);
    int w = env_int("V_W", 320), ht = env_int("V_H", 240);
    size_t frm_size = (size_t)w * ht * 3 / 2;
    size_t bs_size = (size_t)env_int("V_BS_SIZE", 256 * 1024);
    int r;

    frm.rFrmBufAddr.u4VA = (VAL_ULONG_T)frm_mem.pvMemVa;
    frm.rFrmBufAddr.u4PA = (VAL_ULONG_T)frm_mem.pvMemPa;
    frm.rFrmBufAddr.u4Size = frm_size;
    frm.rTimeStamp.u4TimeStamp[0] = (uint32_t)idx * 33333;
    frm.rTimeStamp.u4TimeStamp[1] = 0;

    bs.rBSAddr.u4VA = (VAL_ULONG_T)bs_mem.pvMemVa;
    bs.rBSAddr.u4PA = (VAL_ULONG_T)bs_mem.pvMemPa;
    bs.rBSAddr.u4Size = bs_size;
    bs.u4BSStartVA = (VAL_ULONG_T)bs_mem.pvMemVa;
    bs.u4BSSize = bs_size;

    memset(bs_mem.pvMemVa, 0, 256);
    r = eVEncDrvEncode(h, opt, &frm, &bs, &res);
    printf("encode idx=%d opt=%d ret=%d msg=%d key=%d hwtime=%u bsSize=%lu\n",
           idx, opt, r, res.eMessage, res.fgIsKeyFrm, res.u4HWEncodeTime,
           (unsigned long)bs.u4BSSize);
    if (dump > 0)
        dump_bs("after", dump);
    return r;
}

static int parse_list(const char *s, int *out, int max)
{
    int n = 0;
    char *copy = strdup(s), *p = copy, *tok;
    while (n < max && (tok = strsep(&p, ",")) != NULL)
        out[n++] = atoi(tok);
    free(copy);
    return n;
}

int main(void)
{
    int frames = env_int("V_FRAMES", 8);
    int w = env_int("V_W", 320), ht = env_int("V_H", 240);
    int dump = env_int("V_DUMP", 64);
    int opts[64], nopts = 0, pre[8], npre = 0;
    const char *e;
    setvbuf(stdout, NULL, _IONBF, 0);
    VAL_HANDLE_T h = 0;
    int r, i;

    e = getenv("V_OPTS");
    if (e) nopts = parse_list(e, opts, 64);
    e = getenv("V_PREOPTS");
    if (e) npre = parse_list(e, pre, 8);
    if (venc_drv_set_config_path) {
        e = getenv("V_CONF");
        venc_drv_set_config_path(e);
    }

    r = eVEncDrvCreate(&h, 5 /* H264 */);
    printf("create ret=%d handle=%lu\n", r, h);
    if (r || !h) return 1;

    PARAM_ENC_EXTRA_T extra;
    memset(&extra, 0, sizeof extra);
    extra.u4IntraFrameRate = (uint32_t)env_int("V_INTRA", 30);
    extra.u4BitRate = (uint32_t)env_int("V_BITRATE", 384000);
    extra.u4FrameRateQ16 = (uint32_t)env_int("V_FPS", 30) << 16;
    extra.u4UseMBAFF = 0;

    PARAM_ENC_T enc;
    memset(&enc, 0, sizeof enc);
    enc.eVEncFormat = env_int("V_YUV", YUV_YV12);
    enc.u4Profile = (uint32_t)env_int("V_PROFILE", 1);
    enc.u4Level = (uint32_t)env_int("V_LEVEL", 11);
    enc.u4Width = (uint32_t)w; enc.u4Height = (uint32_t)ht;
    enc.u4BufWidth = (uint32_t)w; enc.u4BufHeight = (uint32_t)ht;
    enc.u4NumPFrm = (uint32_t)env_int("V_NUMP", env_int("V_INTRA", 30) - 1);
    enc.u4NumBFrm = 0;
    enc.eFrameRate = env_int("V_FPS", 30);
    enc.fgInterlace = 0;
    enc.pvExtraEnc = &extra;
    enc.fgUseMCI = 0; enc.fgMultiSlice = 0; enc.fgMBAFF = 0;

    r = eVEncDrvInit(h);
    printf("init ret=%d\n", r);
    if (r) return 1;

    r = eVEncDrvSetParam(h, SET_PARAM_ENC, &enc, NULL);
    printf("setParam(PARAM_ENC) ret=%d\n", r);

    /* V_INITQP: call SET_INIT_QP (type 23) with a uint32 after PARAM_ENC */
    {
        const char *iq = getenv("V_INITQP");
        if (iq) {
            uint32_t qp = (uint32_t)strtoul(iq, NULL, 0);
            r = eVEncDrvSetParam(h, 23 /* SET_INIT_QP */, &qp, NULL);
            printf("setParam(INIT_QP=%u) ret=%d\n", qp, r);
        }
    }

    if (alloc_buf(&frm_mem, (size_t)w * ht * 3 / 2, "frame") ||
        alloc_buf(&bs_mem, (size_t)env_int("V_BS_SIZE", 256 * 1024), "bitstream"))
        return 1;

    {
        uint8_t *p = frm_mem.pvMemVa;
        size_t n = (size_t)w * ht * 3 / 2;
        for (size_t k = 0; k < n; k++)
            p[k] = (uint8_t)(k * 7 + (k >> 8));
    }

    for (i = 0; i < npre; i++) {
        printf("preopt %d\n", pre[i]);
        do_encode(h, pre[i], -1, dump);
    }

    for (i = 0; i < frames; i++) {
        int opt = nopts ? (i < nopts ? opts[i] : opts[nopts - 1]) : OPT_FRAME;
        do_encode(h, opt, i, dump);
    }

    r = eVEncDrvDeInit(h);
    printf("deinit ret=%d\n", r);
    r = eVEncDrvRelease(h, 5);
    printf("release ret=%d\n", r);
    return 0;
}
