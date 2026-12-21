/* Probe: ask the stock libvcodecdrv.so what its H.264 encoder can do.
 * Builds against the kernel tree's userspace ABI headers. */
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>

typedef int32_t  VAL_INT32_T;
typedef uint32_t VAL_UINT32_T;
typedef unsigned long VAL_HANDLE_T;
typedef char     VAL_BOOL_T;

/* venc_drv_if_public.h */
typedef enum { /* VENC_DRV_QUERY_TYPE_T */
    Q_NONE=0, Q_VIDEO_FORMAT=1, Q_VIDEO_PROPERTY=2, Q_VIDEO_PROPERTY_LIST=3,
    Q_PROPERTY=4, Q_MCI_SUPPORTED=5, Q_CHIP_NAME=6, Q_INPUT_BUF_LIMIT=7,
    Q_NORMAL_PRIO=8, Q_VIDEO_CAMCORDER_CAP=9, Q_CHIP_VARIANT=10
} QTYPE;
typedef enum { /* VENC_DRV_VIDEO_FORMAT_T */
    F_NONE=0, F_MPEG4=1, F_MPEG4_1080P=2, F_MPEG4_SHORT=3, F_H263=4, F_H264=5,
    F_H264_VGA=6, F_WMV9=7, F_VC1=8, F_VP8=9, F_JPEG=10, F_HEVC=11, F_H264SEC=12
} VFMT;

typedef struct { /* VENC_DRV_QUERY_VIDEO_FORMAT_T */
    int32_t eVideoFormat; uint32_t u4Profile; int32_t eLevel; int32_t eResolution;
    uint32_t u4Width, u4Height, u4Bitrate, u4FrameRate;
} QVF;
typedef struct { /* VENC_DRV_VIDEO_PROPERTY_T */
    int32_t eVideoFormat; uint32_t u4Width, u4Height, u4FrameRate, u4BitRate;
    VAL_BOOL_T fgPropIsValid;
} VPROP;
typedef struct { /* VENC_DRV_PROPERTY_T */
    uint32_t u4BufAlign, u4BufUnitSize, u4ExtraBufSize;
    VAL_BOOL_T fgOutputRingBuf, fgCoarseMESupport, fgEISSupport;
} DRVPROP;
typedef struct { /* VENC_DRV_QUERY_INPUT_BUF_LIMIT */
    int32_t eVideoFormat; uint32_t u4Width, u4Height, u4Stride, u4SliceHeight;
    int32_t eScenario;
} BUFLIM;

typedef int (*qcap_fn)(int type, void *in, void *out);
typedef int (*create_fn)(VAL_HANDLE_T *h, int fmt);
typedef int (*init_fn)(VAL_HANDLE_T h);

static void dump(const char *tag, void *p, int n) {
    uint32_t *w = p;
    printf("%s", tag);
    for (int i = 0; i < n; i++) printf(" %08x", w[i]);
    printf("\n");
}

/* Linked directly against the stock libvcodecdrv.so so that its dependencies
 * (libvcodec_utility, libvcodec_oal, ...) are in the global search scope and
 * the LD_PRELOAD emulation's RTLD_NEXT lookups find them. */
extern int eVEncDrvQueryCapability(int type, void *in, void *out);
extern int eVEncDrvCreate(VAL_HANDLE_T *h, int fmt);
extern int eVEncDrvInit(VAL_HANDLE_T h);

int main(void) {
    qcap_fn qcap = eVEncDrvQueryCapability;
    create_fn create = eVEncDrvCreate;
    init_fn init = eVEncDrvInit;
    printf("got symbols qcap=%p create=%p init=%p\n", qcap, create, init);

    /* chip name */
    { uint32_t out[8]; memset(out,0xAA,sizeof out);
      int r = qcap(Q_CHIP_NAME, NULL, out);
      printf("Q_CHIP_NAME ret=%d out=", r); dump("", out, 4); }

    /* property */
    { DRVPROP out; memset(&out,0xAA,sizeof out);
      int r = qcap(Q_PROPERTY, NULL, &out);
      printf("Q_PROPERTY ret=%d align=%u unit=%u extra=%u ring=%d coarseME=%d eis=%d\n",
             r, out.u4BufAlign, out.u4BufUnitSize, out.u4ExtraBufSize,
             out.fgOutputRingBuf, out.fgCoarseMESupport, out.fgEISSupport); }

    /* video format capability for each format */
    for (int f = 1; f <= 12; f++) {
        QVF in; memset(&in, 0, sizeof in); in.eVideoFormat = f;
        QVF out; memset(&out, 0xAA, sizeof out);
        int r = qcap(Q_VIDEO_FORMAT, &in, &out);
        printf("Q_VIDEO_FORMAT fmt=%d ret=%d -> fmt=%d prof=%08x lvl=%d res=%d %ux%u br=%u fps=%u\n",
               f, r, out.eVideoFormat, out.u4Profile, out.eLevel, out.eResolution,
               out.u4Width, out.u4Height, out.u4Bitrate, out.u4FrameRate);
    }

    /* video property (target bitrate table) for H264 at several sizes */
    int sizes[][3] = {{176,144,15},{320,240,15},{640,480,30},{1280,720,30},{1920,1080,30}};
    for (unsigned i = 0; i < sizeof sizes/sizeof sizes[0]; i++) {
        VPROP p; memset(&p, 0, sizeof p);
        p.eVideoFormat = F_H264; p.u4Width = sizes[i][0]; p.u4Height = sizes[i][1];
        p.u4FrameRate = sizes[i][2];
        int r = qcap(Q_VIDEO_PROPERTY, &p, &p);
        printf("Q_VIDEO_PROPERTY h264 %ux%u@%u ret=%d -> br=%u valid=%d\n",
               sizes[i][0], sizes[i][1], sizes[i][2], r, p.u4BitRate, p.fgPropIsValid);
    }

    /* input buffer limit */
    { BUFLIM b; memset(&b,0,sizeof b); b.eVideoFormat=F_H264; b.u4Width=640; b.u4Height=480;
      int r = qcap(Q_INPUT_BUF_LIMIT, &b, &b);
      printf("Q_INPUT_BUF_LIMIT h264 640x480 ret=%d -> stride=%u slice=%u\n", r, b.u4Stride, b.u4SliceHeight); }

    /* MCI supported */
    { uint32_t out[4]; memset(out,0xAA,sizeof out);
      int r = qcap(Q_MCI_SUPPORTED, NULL, out);
      printf("Q_MCI_SUPPORTED ret=%d out=", r); dump("", out, 2); }

    /* create + init an H264 encoder and see how far it gets */
    if (create && init) {
        VAL_HANDLE_T hdl = 0;
        int r = create(&hdl, F_H264);
        printf("eVEncDrvCreate(h264) ret=%d handle=%lu\n", r, hdl);
        if (r == 0 && hdl) {
            r = init(hdl);
            printf("eVEncDrvInit ret=%d\n", r);
        }
    }
    return 0;
}
