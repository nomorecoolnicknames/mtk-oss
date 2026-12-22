// SPDX-License-Identifier: Apache-2.0
/*
 * M4U kernel ABI for the MediaTek MT6735/MT6737 family on the 3.18 kernel.
 * Line references are to the kernel tree:
 *   drivers/misc/mediatek/m4u/2.0/m4u.c
 *   drivers/misc/mediatek/m4u/2.0/m4u_v2.h
 *   drivers/misc/mediatek/m4u/mt6735/m4u_priv.h
 *   drivers/misc/mediatek/m4u/mt6735/mt6735/m4u_port.h
 */
#ifndef MTKOSS_MEDIA_M4U_H
#define MTKOSS_MEDIA_M4U_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/ioctl.h>

/* proc_create("m4u", 0, NULL, &m4u_fops) at 2.0/m4u.c:2609. */
#define MEDIA_M4U_DEVICE "/proc/m4u"

/* The MT6735 stock libm4u.so exports the M4U_PORT_* constants as dynamic
 * OBJECT symbols (61 of them, SPEC.md part 1); the MT6757 stock library
 * exports none. The replacement follows the platform. */
#define MEDIA_M4U_EXPORT_PORT_CONSTANTS 1

/* Ioctl commands, mt6735/m4u_priv.h:306-336. */
#define MEDIA_M4U_IOCTL_MAGIC 'g'
#define MEDIA_M4U_T_POWER_ON _IOW(MEDIA_M4U_IOCTL_MAGIC, 0, int)               /* m4u_priv.h:307 */
#define MEDIA_M4U_T_POWER_OFF _IOW(MEDIA_M4U_IOCTL_MAGIC, 1, int)              /* m4u_priv.h:308 */
#define MEDIA_M4U_T_DUMP_REG _IOW(MEDIA_M4U_IOCTL_MAGIC, 2, int)               /* m4u_priv.h:309 */
#define MEDIA_M4U_T_DUMP_INFO _IOW(MEDIA_M4U_IOCTL_MAGIC, 3, int)              /* m4u_priv.h:310 */
#define MEDIA_M4U_T_ALLOC_MVA _IOWR(MEDIA_M4U_IOCTL_MAGIC, 4, int)             /* m4u_priv.h:311 */
#define MEDIA_M4U_T_DEALLOC_MVA _IOW(MEDIA_M4U_IOCTL_MAGIC, 5, int)            /* m4u_priv.h:312 */
#define MEDIA_M4U_T_INSERT_TLB_RANGE _IOW(MEDIA_M4U_IOCTL_MAGIC, 6, int)       /* m4u_priv.h:313 */
#define MEDIA_M4U_T_INVALID_TLB_RANGE _IOW(MEDIA_M4U_IOCTL_MAGIC, 7, int)      /* m4u_priv.h:314 */
#define MEDIA_M4U_T_INVALID_TLB_ALL _IOW(MEDIA_M4U_IOCTL_MAGIC, 8, int)        /* m4u_priv.h:315 */
#define MEDIA_M4U_T_MANUAL_INSERT_ENTRY _IOW(MEDIA_M4U_IOCTL_MAGIC, 9, int)    /* m4u_priv.h:316 */
#define MEDIA_M4U_T_CACHE_SYNC _IOW(MEDIA_M4U_IOCTL_MAGIC, 10, int)            /* m4u_priv.h:317 */
#define MEDIA_M4U_T_CONFIG_PORT _IOW(MEDIA_M4U_IOCTL_MAGIC, 11, int)           /* m4u_priv.h:318 */
#define MEDIA_M4U_T_CONFIG_ASSERT _IOW(MEDIA_M4U_IOCTL_MAGIC, 12, int)         /* m4u_priv.h:319 */
#define MEDIA_M4U_T_INSERT_WRAP_RANGE _IOW(MEDIA_M4U_IOCTL_MAGIC, 13, int)     /* m4u_priv.h:320 */
#define MEDIA_M4U_T_MONITOR_START _IOW(MEDIA_M4U_IOCTL_MAGIC, 14, int)         /* m4u_priv.h:321 */
#define MEDIA_M4U_T_MONITOR_STOP _IOW(MEDIA_M4U_IOCTL_MAGIC, 15, int)          /* m4u_priv.h:322 */
#define MEDIA_M4U_T_RESET_MVA_RELEASE_TLB _IOW(MEDIA_M4U_IOCTL_MAGIC, 16, int) /* m4u_priv.h:323 \
                                                                                */
#define MEDIA_M4U_T_CONFIG_PORT_ROTATOR _IOW(MEDIA_M4U_IOCTL_MAGIC, 17, int)   /* m4u_priv.h:324 */
#define MEDIA_M4U_T_QUERY_MVA _IOW(MEDIA_M4U_IOCTL_MAGIC, 18, int)             /* m4u_priv.h:325 */
#define MEDIA_M4U_T_M4UDRV_CONSTRUCT _IOW(MEDIA_M4U_IOCTL_MAGIC, 19, int)      /* m4u_priv.h:326 */
#define MEDIA_M4U_T_M4UDRV_DECONSTRUCT _IOW(MEDIA_M4U_IOCTL_MAGIC, 20, int)    /* m4u_priv.h:327 */
#define MEDIA_M4U_T_DUMP_PAGETABLE _IOW(MEDIA_M4U_IOCTL_MAGIC, 21, int)        /* m4u_priv.h:328 */
#define MEDIA_M4U_T_REGISTER_BUFFER _IOW(MEDIA_M4U_IOCTL_MAGIC, 22, int)       /* m4u_priv.h:329 */
#define MEDIA_M4U_T_CACHE_FLUSH_ALL _IOW(MEDIA_M4U_IOCTL_MAGIC, 23, int)       /* m4u_priv.h:330 */
#define MEDIA_M4U_T_CONFIG_PORT_ARRAY _IOW(MEDIA_M4U_IOCTL_MAGIC, 26, int)     /* m4u_priv.h:331 */
#define MEDIA_M4U_T_CONFIG_MAU _IOW(MEDIA_M4U_IOCTL_MAGIC, 27, int)            /* m4u_priv.h:332 */
#define MEDIA_M4U_T_CONFIG_TF _IOW(MEDIA_M4U_IOCTL_MAGIC, 28, int)             /* m4u_priv.h:333 */
#define MEDIA_M4U_T_DMA_OP _IOW(MEDIA_M4U_IOCTL_MAGIC, 29, int)                /* m4u_priv.h:334 */
#define MEDIA_M4U_T_SEC_INIT _IOW(MEDIA_M4U_IOCTL_MAGIC, 50, int)              /* m4u_priv.h:336 */

/* Protection and flag bits, m4u_v2.h:10-20. */
#define M4U_PROT_READ (1 << 0)
#define M4U_PROT_WRITE (1 << 1)
#define M4U_PROT_CACHE (1 << 2)
#define M4U_PROT_SHARE (1 << 3)
#define M4U_PROT_SEC (1 << 4)
#define M4U_FLAGS_SEQ_ACCESS (1 << 0)
#define M4U_FLAGS_FIX_MVA (1 << 1)
#define M4U_FLAGS_SEC_SHAREABLE (1 << 2)

/* Framework property checked by m4u_config_mau (SPEC.md part 1). */
#define MEDIA_M4U_MAU_ENABLE_PROPERTY "mtk.m4u.mau.enable"

typedef enum {
    RT_RANGE_HIGH_PRIORITY = 0,
    SEQ_RANGE_LOW_PRIORITY = 1
} M4U_RANGE_PRIORITY_ENUM; /* m4u_v2.h:26-29 */

typedef enum {
    M4U_CACHE_CLEAN_BY_RANGE,
    M4U_CACHE_INVALID_BY_RANGE,
    M4U_CACHE_FLUSH_BY_RANGE,
    M4U_CACHE_CLEAN_ALL,
    M4U_CACHE_INVALID_ALL,
    M4U_CACHE_FLUSH_ALL
} M4U_CACHE_SYNC_ENUM; /* m4u_v2.h:50-58 */

typedef enum { M4U_DMA_MAP_AREA, M4U_DMA_UNMAP_AREA } M4U_DMA_TYPE; /* m4u_v2.h:60-63 */

typedef enum {
    M4U_DMA_FROM_DEVICE,
    M4U_DMA_TO_DEVICE,
    M4U_DMA_BIDIRECTIONAL
} M4U_DMA_DIR; /* m4u_v2.h:65-69 */

/* Port ids of the MT6735 D1 build, mt6735/mt6735/m4u_port.h:8-63. */
enum {
    MEDIA_M4U_PORT_DISP_OVL0 = 0,            /* m4u_port.h:9 */
    MEDIA_M4U_PORT_DISP_RDMA0 = 1,           /* m4u_port.h:10 */
    MEDIA_M4U_PORT_DISP_WDMA0 = 2,           /* m4u_port.h:11 */
    MEDIA_M4U_PORT_DISP_RDMA1 = 3,           /* m4u_port.h:12 */
    MEDIA_M4U_PORT_MDP_RDMA = 4,             /* m4u_port.h:13 */
    MEDIA_M4U_PORT_MDP_WDMA = 5,             /* m4u_port.h:14 */
    MEDIA_M4U_PORT_MDP_WROT = 6,             /* m4u_port.h:15 */
    MEDIA_M4U_PORT_HW_VDEC_MC_EXT = 7,       /* m4u_port.h:17 */
    MEDIA_M4U_PORT_HW_VDEC_PP_EXT = 8,       /* m4u_port.h:18 */
    MEDIA_M4U_PORT_HW_VDEC_AVC_MV_EXT = 9,   /* m4u_port.h:19 */
    MEDIA_M4U_PORT_HW_VDEC_PRED_RD_EXT = 10, /* m4u_port.h:20 */
    MEDIA_M4U_PORT_HW_VDEC_PRED_WR_EXT = 11, /* m4u_port.h:21 */
    MEDIA_M4U_PORT_HW_VDEC_VLD_EXT = 12,     /* m4u_port.h:22 */
    MEDIA_M4U_PORT_HW_VDEC_PPWRAP_EXT = 13,  /* m4u_port.h:23 */
    MEDIA_M4U_PORT_IMGO = 14,                /* m4u_port.h:25 */
    MEDIA_M4U_PORT_RRZO = 15,                /* m4u_port.h:26 */
    MEDIA_M4U_PORT_AAO = 16,                 /* m4u_port.h:27 */
    MEDIA_M4U_PORT_LCSO = 17,                /* m4u_port.h:28 */
    MEDIA_M4U_PORT_ESFKO = 18,               /* m4u_port.h:29 */
    MEDIA_M4U_PORT_IMGO_S = 19,              /* m4u_port.h:30 */
    MEDIA_M4U_PORT_LSCI = 20,                /* m4u_port.h:31 */
    MEDIA_M4U_PORT_LSCI_D = 21,              /* m4u_port.h:32 */
    MEDIA_M4U_PORT_BPCI = 22,                /* m4u_port.h:33 */
    MEDIA_M4U_PORT_BPCI_D = 23,              /* m4u_port.h:34 */
    MEDIA_M4U_PORT_UFDI = 24,                /* m4u_port.h:35 */
    MEDIA_M4U_PORT_IMGI = 25,                /* m4u_port.h:36 */
    MEDIA_M4U_PORT_IMG2O = 26,               /* m4u_port.h:37 */
    MEDIA_M4U_PORT_IMG3O = 27,               /* m4u_port.h:38 */
    MEDIA_M4U_PORT_VIPI = 28,                /* m4u_port.h:39 */
    MEDIA_M4U_PORT_VIP2I = 29,               /* m4u_port.h:40 */
    MEDIA_M4U_PORT_VIP3I = 30,               /* m4u_port.h:41 */
    MEDIA_M4U_PORT_LCEI = 31,                /* m4u_port.h:42 */
    MEDIA_M4U_PORT_RB = 32,                  /* m4u_port.h:43 */
    MEDIA_M4U_PORT_RP = 33,                  /* m4u_port.h:44 */
    MEDIA_M4U_PORT_WR = 34,                  /* m4u_port.h:45 */
    MEDIA_M4U_PORT_VENC_RCPU = 35,           /* m4u_port.h:47 */
    MEDIA_M4U_PORT_VENC_REC = 36,            /* m4u_port.h:48 */
    MEDIA_M4U_PORT_VENC_BSDMA = 37,          /* m4u_port.h:49 */
    MEDIA_M4U_PORT_VENC_SV_COMV = 38,        /* m4u_port.h:50 */
    MEDIA_M4U_PORT_VENC_RD_COMV = 39,        /* m4u_port.h:51 */
    MEDIA_M4U_PORT_JPGENC_RDMA = 40,         /* m4u_port.h:52 */
    MEDIA_M4U_PORT_JPGENC_BSDMA = 41,        /* m4u_port.h:53 */
    MEDIA_M4U_PORT_JPGDEC_WDMA = 42,         /* m4u_port.h:54 */
    MEDIA_M4U_PORT_JPGDEC_BSDMA = 43,        /* m4u_port.h:55 */
    MEDIA_M4U_PORT_VENC_CUR_LUMA = 44,       /* m4u_port.h:56 */
    MEDIA_M4U_PORT_VENC_CUR_CHROMA = 45,     /* m4u_port.h:57 */
    MEDIA_M4U_PORT_VENC_REF_LUMA = 46,       /* m4u_port.h:58 */
    MEDIA_M4U_PORT_VENC_REF_CHROMA = 47,     /* m4u_port.h:59 */
    MEDIA_M4U_PORT_UNKNOWN = 48,             /* m4u_port.h:61 */
    MEDIA_M4U_PORT_NR = 48,                  /* m4u_port.h:63 */

    /* Names exported by the stock library with value -1; they are not in the
     * MT6735 port enum (SPEC.md part 1). */
    MEDIA_M4U_PORT_VENC_MVQP = -1,
    MEDIA_M4U_PORT_VENC_MC = -1,
    MEDIA_M4U_PORT_VENC_CDMA_VDEC_CDMA = -1,
    MEDIA_M4U_PORT_VENC_BSDMA_VDEC_POST0 = -1,
    MEDIA_M4U_PORT_VENC_REC_VDEC_WDMA = -1,
    MEDIA_M4U_PORT_CAM_AAO = -1,
    MEDIA_M4U_PORT_CAM_ESFKO = -1,
    MEDIA_M4U_PORT_CAM_IMGI = -1,
    MEDIA_M4U_PORT_DISP_OD_R = -1,
    MEDIA_M4U_PORT_DISP_OD_W = -1,
    MEDIA_M4U_PORT_DISP_FAKE = -1,
    MEDIA_M4U_PORT_DISP_OVL1 = -1
};

typedef struct _M4U_PORT {
    int ePortID;
    unsigned int Virtuality;
    unsigned int Security;
    unsigned int domain;
    unsigned int Distance;
    unsigned int Direction;
} M4U_PORT_STRUCT; /* m4u_v2.h:33-40 */

typedef struct _M4U_PORT_ROTATOR {
    int ePortID;
} M4U_PORT_ROTATOR;

/* The stock userspace ABI zeroes and accepts 51 attribute bytes (port 50)
 * while this kernel's struct is M4U_PORT_NR = 48 bytes (m4u_v2.h:42-47,
 * m4u_port.h:63); the kernel copies the first 48 bytes at m4u.c:2113. */
#define MEDIA_M4U_PORT_ARRAY_LEN 51
struct m4u_port_array {
    unsigned char ports[MEDIA_M4U_PORT_ARRAY_LEN];
};

typedef struct {
    int port;
    unsigned long BufAddr;
    unsigned int BufSize;
    unsigned int prot;
    unsigned int MVAStart;
    unsigned int MVAEnd;
    unsigned int flags;
} M4U_MOUDLE_STRUCT; /* m4u_priv.h:278-286 */

typedef struct {
    int port;
    M4U_CACHE_SYNC_ENUM eCacheSync;
    unsigned long va;
    unsigned int size;
    unsigned int mva;
} M4U_CACHE_STRUCT; /* m4u_priv.h:288-294 */

typedef struct _M4U_DMA {
    int port;
    M4U_DMA_TYPE eDMAType;
    M4U_DMA_DIR eDMADir;
    unsigned long va;
    unsigned int size;
    unsigned int mva;
} M4U_DMA_STRUCT; /* m4u_priv.h:296-303 */

typedef struct _M4U_MAU {
    int port;
    bool write;
    unsigned int mva;
    unsigned int size;
    bool enable;
    bool force;
} M4U_MAU_STRUCT; /* m4u_priv.h:128-135 */

typedef struct _M4U_TF {
    int port;
    bool fgEnable;
} M4U_TF_STRUCT; /* m4u_priv.h:137-140 */

#ifndef MEDIA_STATIC_ASSERT
#if defined(__cplusplus)
#define MEDIA_STATIC_ASSERT(cond, msg) static_assert(cond, msg)
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
#define MEDIA_STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)
#else
#define MEDIA_STATIC_ASSERT(cond, msg)
#endif
#endif

/* The three structures with a user address differ between a 32-bit caller (the
 * kernel's compat path) and a 64-bit one (its native structures). */
#ifdef __LP64__
MEDIA_STATIC_ASSERT(sizeof(M4U_MOUDLE_STRUCT) == 40, "M4U_MOUDLE_STRUCT layout");
MEDIA_STATIC_ASSERT(sizeof(M4U_CACHE_STRUCT) == 24, "M4U_CACHE_STRUCT layout");
MEDIA_STATIC_ASSERT(sizeof(M4U_DMA_STRUCT) == 32, "M4U_DMA_STRUCT layout");
#else
MEDIA_STATIC_ASSERT(sizeof(M4U_MOUDLE_STRUCT) == 28, "M4U_MOUDLE_STRUCT layout");
MEDIA_STATIC_ASSERT(sizeof(M4U_CACHE_STRUCT) == 20, "M4U_CACHE_STRUCT layout");
MEDIA_STATIC_ASSERT(sizeof(M4U_DMA_STRUCT) == 24, "M4U_DMA_STRUCT layout");
#endif
MEDIA_STATIC_ASSERT(sizeof(M4U_PORT_STRUCT) == 24, "M4U_PORT_STRUCT layout");
MEDIA_STATIC_ASSERT(sizeof(M4U_MAU_STRUCT) == 20, "M4U_MAU_STRUCT layout");
MEDIA_STATIC_ASSERT(sizeof(M4U_TF_STRUCT) == 8, "M4U_TF_STRUCT layout");

#endif /* MTKOSS_MEDIA_M4U_H */
