// SPDX-License-Identifier: Apache-2.0
/*
 * M4U kernel ABI for the MediaTek MT6757 family on the 4.4 kernel.
 * Line references are to the pristine kernel drop (pro7s-kernel-4.4-base):
 *   drivers/misc/mediatek/m4u/2.0/m4u.c
 *   drivers/misc/mediatek/m4u/2.0/m4u_v2.h
 *   drivers/misc/mediatek/m4u/mt6757/m4u_priv.h
 *   drivers/misc/mediatek/m4u/mt6757/m4u_port.h
 *
 * Differences from the MT6735 3.18 ABI (platform/mt6735-k3.18/media_m4u.h):
 *  - The port id values are the MT6757 ones (71 ports, M4U_PORT_NR=71), not
 *    the MT6735 ones (48 ports). The macro names are the same so components
 *    compile unchanged; ports that exist on only one platform get -1 on the
 *    other (matching how the MT6735 stock library exports unknown MT6753/95
 *    names as -1).
 *  - The ioctl numbers, magic and structure layouts are unchanged.
 *  - The stock MT6757 libm4u.so does not export the M4U_PORT_* constants as
 *    dynamic symbols (the MT6735 stock library exports 61 of them);
 *    MEDIA_M4U_EXPORT_PORT_CONSTANTS is undefined here so the replacement
 *    matches.
 */
#ifndef MTKOSS_MEDIA_M4U_H
#define MTKOSS_MEDIA_M4U_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/ioctl.h>

/* proc_create("m4u", 0, NULL, &m4u_fops) at 2.0/m4u.c:2670. */
#define MEDIA_M4U_DEVICE "/proc/m4u"

/* The MT6757 stock libm4u.so exports no M4U_PORT_* dynamic symbols (readelf
 * --dyn-syms shows only the 38 MTKM4UDrv method symbols); the MT6735 stock
 * library exports 61 of them. The replacement follows the platform, so this
 * header does not define MEDIA_M4U_EXPORT_PORT_CONSTANTS. */

/* Ioctl commands, mt6757/m4u_priv.h:351-381 (magic 'g', size int).
 * Same numbers as the MT6735 3.18 header. */
#define MEDIA_M4U_IOCTL_MAGIC 'g'
#define MEDIA_M4U_T_POWER_ON _IOW(MEDIA_M4U_IOCTL_MAGIC, 0, int)               /* m4u_priv.h:352 */
#define MEDIA_M4U_T_POWER_OFF _IOW(MEDIA_M4U_IOCTL_MAGIC, 1, int)              /* m4u_priv.h:353 */
#define MEDIA_M4U_T_DUMP_REG _IOW(MEDIA_M4U_IOCTL_MAGIC, 2, int)               /* m4u_priv.h:354 */
#define MEDIA_M4U_T_DUMP_INFO _IOW(MEDIA_M4U_IOCTL_MAGIC, 3, int)              /* m4u_priv.h:355 */
#define MEDIA_M4U_T_ALLOC_MVA _IOWR(MEDIA_M4U_IOCTL_MAGIC, 4, int)             /* m4u_priv.h:356 */
#define MEDIA_M4U_T_DEALLOC_MVA _IOW(MEDIA_M4U_IOCTL_MAGIC, 5, int)            /* m4u_priv.h:357 */
#define MEDIA_M4U_T_INSERT_TLB_RANGE _IOW(MEDIA_M4U_IOCTL_MAGIC, 6, int)       /* m4u_priv.h:358 */
#define MEDIA_M4U_T_INVALID_TLB_RANGE _IOW(MEDIA_M4U_IOCTL_MAGIC, 7, int)      /* m4u_priv.h:359 */
#define MEDIA_M4U_T_INVALID_TLB_ALL _IOW(MEDIA_M4U_IOCTL_MAGIC, 8, int)        /* m4u_priv.h:360 */
#define MEDIA_M4U_T_MANUAL_INSERT_ENTRY _IOW(MEDIA_M4U_IOCTL_MAGIC, 9, int)    /* m4u_priv.h:361 */
#define MEDIA_M4U_T_CACHE_SYNC _IOW(MEDIA_M4U_IOCTL_MAGIC, 10, int)            /* m4u_priv.h:362 */
#define MEDIA_M4U_T_CONFIG_PORT _IOW(MEDIA_M4U_IOCTL_MAGIC, 11, int)           /* m4u_priv.h:363 */
#define MEDIA_M4U_T_CONFIG_ASSERT _IOW(MEDIA_M4U_IOCTL_MAGIC, 12, int)         /* m4u_priv.h:364 */
#define MEDIA_M4U_T_INSERT_WRAP_RANGE _IOW(MEDIA_M4U_IOCTL_MAGIC, 13, int)     /* m4u_priv.h:365 */
#define MEDIA_M4U_T_MONITOR_START _IOW(MEDIA_M4U_IOCTL_MAGIC, 14, int)         /* m4u_priv.h:366 */
#define MEDIA_M4U_T_MONITOR_STOP _IOW(MEDIA_M4U_IOCTL_MAGIC, 15, int)          /* m4u_priv.h:367 */
#define MEDIA_M4U_T_RESET_MVA_RELEASE_TLB _IOW(MEDIA_M4U_IOCTL_MAGIC, 16, int) /* m4u_priv.h:368 */
#define MEDIA_M4U_T_CONFIG_PORT_ROTATOR _IOW(MEDIA_M4U_IOCTL_MAGIC, 17, int)   /* m4u_priv.h:369 */
#define MEDIA_M4U_T_QUERY_MVA _IOW(MEDIA_M4U_IOCTL_MAGIC, 18, int)             /* m4u_priv.h:370 */
#define MEDIA_M4U_T_M4UDRV_CONSTRUCT _IOW(MEDIA_M4U_IOCTL_MAGIC, 19, int)      /* m4u_priv.h:371 */
#define MEDIA_M4U_T_M4UDRV_DECONSTRUCT _IOW(MEDIA_M4U_IOCTL_MAGIC, 20, int)    /* m4u_priv.h:372 */
#define MEDIA_M4U_T_DUMP_PAGETABLE _IOW(MEDIA_M4U_IOCTL_MAGIC, 21, int)        /* m4u_priv.h:373 */
#define MEDIA_M4U_T_REGISTER_BUFFER _IOW(MEDIA_M4U_IOCTL_MAGIC, 22, int)       /* m4u_priv.h:374 */
#define MEDIA_M4U_T_CACHE_FLUSH_ALL _IOW(MEDIA_M4U_IOCTL_MAGIC, 23, int)       /* m4u_priv.h:375 */
#define MEDIA_M4U_T_CONFIG_PORT_ARRAY _IOW(MEDIA_M4U_IOCTL_MAGIC, 26, int)     /* m4u_priv.h:376 */
#define MEDIA_M4U_T_CONFIG_MAU _IOW(MEDIA_M4U_IOCTL_MAGIC, 27, int)            /* m4u_priv.h:377 */
#define MEDIA_M4U_T_CONFIG_TF _IOW(MEDIA_M4U_IOCTL_MAGIC, 28, int)             /* m4u_priv.h:378 */
#define MEDIA_M4U_T_DMA_OP _IOW(MEDIA_M4U_IOCTL_MAGIC, 29, int)                /* m4u_priv.h:379 */
#define MEDIA_M4U_T_SEC_INIT _IOW(MEDIA_M4U_IOCTL_MAGIC, 50, int)              /* m4u_priv.h:381 */

/* Protection and flag bits, 2.0/m4u_v2.h:23-36. Same as MT6735. */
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
} M4U_RANGE_PRIORITY_ENUM; /* m4u_v2.h:41-44 */

typedef enum {
    M4U_CACHE_CLEAN_BY_RANGE,
    M4U_CACHE_INVALID_BY_RANGE,
    M4U_CACHE_FLUSH_BY_RANGE,
    M4U_CACHE_CLEAN_ALL,
    M4U_CACHE_INVALID_ALL,
    M4U_CACHE_FLUSH_ALL
} M4U_CACHE_SYNC_ENUM; /* m4u_v2.h:65-73 */

typedef enum { M4U_DMA_MAP_AREA, M4U_DMA_UNMAP_AREA, M4U_DMA_FLUSH_BY_RANGE } M4U_DMA_TYPE; /* m4u_v2.h:75-79 */

/* M4U_DMA_FLUSH_BY_RANGE as a preprocessor-visible value: enum constants
 * are not visible to #ifdef, and the MT6735 header enum
 * (platform/mt6735-k3.18/media_m4u.h) stops at M4U_DMA_UNMAP_AREA. Guards
 * the m4u_cache_flush_by_range ABI (MT6757 stock libm4u.so export
 * _ZN9MTKM4UDrv24m4u_cache_flush_by_rangeEimjj) in the component and the
 * test harness. */
#define MEDIA_M4U_DMA_TYPE_FLUSH_BY_RANGE 2

typedef enum {
    M4U_DMA_FROM_DEVICE,
    M4U_DMA_TO_DEVICE,
    M4U_DMA_BIDIRECTIONAL
} M4U_DMA_DIR; /* m4u_v2.h:81-85 */

/* Port ids. The macro names match platform/mt6735-k3.18/media_m4u.h so the
 * component compiles unchanged; the values are the MT6757 kernel enum
 * (mt6757/m4u_port.h:21-101, 71 ports, M4U_PORT_NR=71 at m4u_port.h:102).
 * Ports that exist on only one platform are -1 on the other, matching how
 * the MT6735 stock library exports the MT6753/MT6795-only names as -1.
 * The MT6757-only ports (DISP_2L_OVL0_LARB0, CAM_AFO, CAM_LSC3I, CAM_RSSO,
 * CAM_SV0/1/2, CAM_UFEO, CAM_PDO, CAM_RAWI, CAM_CCUI/CCUO/CCUG, DISP_RDMA2,
 * DISP_WDMA1, DISP_2L_OVL1, DISP_2L_OVL0_LARB4, MDP_RDMA1, MDP_WROT1,
 * DISP_FAKE_LARB4, ICEI, DPE_RDMA/WDMA, RSC_RDMA/WDMA, GEPFI, GEPFO) have no
 * MT6735 name and are not needed by the component. */
enum {
    MEDIA_M4U_PORT_DISP_OVL0 = 0,            /* m4u_port.h:22 M4U_PORT_DISP_OVL0 */
    MEDIA_M4U_PORT_DISP_RDMA0 = 2,           /* m4u_port.h:24 M4U_PORT_DISP_RDMA0 */
    MEDIA_M4U_PORT_DISP_WDMA0 = 3,           /* m4u_port.h:25 M4U_PORT_DISP_WDMA0 */
    MEDIA_M4U_PORT_DISP_RDMA1 = 48,          /* m4u_port.h:74 M4U_PORT_DISP_RDMA1 */
    MEDIA_M4U_PORT_MDP_RDMA = 4,             /* m4u_port.h:26 M4U_PORT_MDP_RDMA0 */
    MEDIA_M4U_PORT_MDP_WDMA = 5,             /* m4u_port.h:27 M4U_PORT_MDP_WDMA0 */
    MEDIA_M4U_PORT_MDP_WROT = 6,             /* m4u_port.h:28 M4U_PORT_MDP_WROT0 */
    MEDIA_M4U_PORT_HW_VDEC_MC_EXT = 8,       /* m4u_port.h:31 */
    MEDIA_M4U_PORT_HW_VDEC_PP_EXT = 9,       /* m4u_port.h:32 */
    MEDIA_M4U_PORT_HW_VDEC_AVC_MV_EXT = 11,  /* m4u_port.h:34 */
    MEDIA_M4U_PORT_HW_VDEC_PRED_RD_EXT = 12, /* m4u_port.h:35 */
    MEDIA_M4U_PORT_HW_VDEC_PRED_WR_EXT = 13, /* m4u_port.h:36 */
    MEDIA_M4U_PORT_HW_VDEC_VLD_EXT = 10,     /* m4u_port.h:33 */
    MEDIA_M4U_PORT_HW_VDEC_PPWRAP_EXT = 14,  /* m4u_port.h:37 */
    MEDIA_M4U_PORT_IMGO = 15,                /* m4u_port.h:39 M4U_PORT_CAM_IMGO */
    MEDIA_M4U_PORT_RRZO = 16,                /* m4u_port.h:40 M4U_PORT_CAM_RRZO */
    MEDIA_M4U_PORT_AAO = 17,                 /* m4u_port.h:41 M4U_PORT_CAM_AAO */
    MEDIA_M4U_PORT_LCSO = 25,                /* m4u_port.h:49 M4U_PORT_CAM_LCSO */
    MEDIA_M4U_PORT_ESFKO = -1,               /* not in the MT6757 enum */
    MEDIA_M4U_PORT_IMGO_S = -1,              /* not in the MT6757 enum */
    MEDIA_M4U_PORT_LSCI = 19,                /* m4u_port.h:43 M4U_PORT_CAM_LSCI_0 */
    MEDIA_M4U_PORT_LSCI_D = -1,              /* not in the MT6757 enum */
    MEDIA_M4U_PORT_BPCI = 27,                /* m4u_port.h:51 M4U_PORT_CAM_BPCI */
    MEDIA_M4U_PORT_BPCI_D = -1,              /* not in the MT6757 enum */
    MEDIA_M4U_PORT_UFDI = -1,                /* not in the MT6757 enum */
    MEDIA_M4U_PORT_IMGI = 57,                /* m4u_port.h:84 M4U_PORT_IMGI */
    MEDIA_M4U_PORT_IMG2O = 58,               /* m4u_port.h:85 */
    MEDIA_M4U_PORT_IMG3O = 59,               /* m4u_port.h:86 */
    MEDIA_M4U_PORT_VIPI = 60,                /* m4u_port.h:87 */
    MEDIA_M4U_PORT_VIP2I = -1,               /* not in the MT6757 enum */
    MEDIA_M4U_PORT_VIP3I = -1,               /* not in the MT6757 enum */
    MEDIA_M4U_PORT_LCEI = -1,                /* not in the MT6757 enum (ICEI=61 is different) */
    MEDIA_M4U_PORT_RB = 64,                  /* m4u_port.h:91 */
    MEDIA_M4U_PORT_RP = 62,                  /* m4u_port.h:89 */
    MEDIA_M4U_PORT_WR = 63,                  /* m4u_port.h:90 */
    MEDIA_M4U_PORT_VENC_RCPU = 33,           /* m4u_port.h:58 */
    MEDIA_M4U_PORT_VENC_REC = 34,            /* m4u_port.h:59 */
    MEDIA_M4U_PORT_VENC_BSDMA = 35,          /* m4u_port.h:60 */
    MEDIA_M4U_PORT_VENC_SV_COMV = 36,        /* m4u_port.h:61 */
    MEDIA_M4U_PORT_VENC_RD_COMV = 37,        /* m4u_port.h:62 */
    MEDIA_M4U_PORT_JPGENC_RDMA = 38,         /* m4u_port.h:63 */
    MEDIA_M4U_PORT_JPGENC_BSDMA = 39,        /* m4u_port.h:64 */
    MEDIA_M4U_PORT_JPGDEC_WDMA = 40,         /* m4u_port.h:65 */
    MEDIA_M4U_PORT_JPGDEC_BSDMA = 41,        /* m4u_port.h:66 */
    MEDIA_M4U_PORT_VENC_CUR_LUMA = 42,       /* m4u_port.h:67 */
    MEDIA_M4U_PORT_VENC_CUR_CHROMA = 43,     /* m4u_port.h:68 */
    MEDIA_M4U_PORT_VENC_REF_LUMA = 44,       /* m4u_port.h:69 */
    MEDIA_M4U_PORT_VENC_REF_CHROMA = 45,     /* m4u_port.h:70 */
    MEDIA_M4U_PORT_UNKNOWN = 71,             /* m4u_port.h:100 M4U_PORT_UNKNOWN */
    MEDIA_M4U_PORT_NR = 71,                  /* m4u_port.h:102 */

    /* Names the MT6735 stock library exports as -1 (not in the MT6735
     * kernel enum). On MT6757 some of these have real values; the macro
     * keeps the MT6735 stock value so the component behaviour is unchanged.
     * The MT6757 stock library exports no port constants at all. */
    MEDIA_M4U_PORT_VENC_MVQP = -1,
    MEDIA_M4U_PORT_VENC_MC = -1,
    MEDIA_M4U_PORT_VENC_CDMA_VDEC_CDMA = -1,
    MEDIA_M4U_PORT_VENC_BSDMA_VDEC_POST0 = -1,
    MEDIA_M4U_PORT_VENC_REC_VDEC_WDMA = -1,
    MEDIA_M4U_PORT_CAM_AAO = 17,             /* m4u_port.h:40 M4U_PORT_CAM_AAO */
    MEDIA_M4U_PORT_CAM_ESFKO = -1,           /* not in the MT6757 enum */
    MEDIA_M4U_PORT_CAM_IMGI = -1,            /* not in the MT6757 enum */
    MEDIA_M4U_PORT_DISP_OD_R = 51,           /* m4u_port.h:76 M4U_PORT_DISP_OD_R */
    MEDIA_M4U_PORT_DISP_OD_W = 52,           /* m4u_port.h:77 M4U_PORT_DISP_OD_W */
    MEDIA_M4U_PORT_DISP_FAKE = 7,            /* m4u_port.h:28 M4U_PORT_DISP_FAKE_LARB0 */
    MEDIA_M4U_PORT_DISP_OVL1 = 46            /* m4u_port.h:71 M4U_PORT_DISP_OVL1 */
};

typedef struct _M4U_PORT {
    int ePortID;
    unsigned int Virtuality;
    unsigned int Security;
    unsigned int domain;
    unsigned int Distance;
    unsigned int Direction;
} M4U_PORT_STRUCT; /* m4u_v2.h:48-55 */

typedef struct _M4U_PORT_ROTATOR {
    int ePortID;
} M4U_PORT_ROTATOR;

/* The kernel struct is M4U_PORT_NR = 71 bytes (m4u_v2.h:57-63, m4u_port.h:102).
 * The MT6735 header uses 51 (the MT6735 stock userspace ABI zeroes and
 * accepts 51 attribute bytes while its kernel copies 48); the MT6757 kernel
 * struct is exactly M4U_PORT_NR bytes. */
#define MEDIA_M4U_PORT_ARRAY_LEN 71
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
} M4U_MOUDLE_STRUCT; /* m4u_priv.h:323-331 */

typedef struct {
    int port;
    M4U_CACHE_SYNC_ENUM eCacheSync;
    unsigned long va;
    unsigned int size;
    unsigned int mva;
} M4U_CACHE_STRUCT; /* m4u_priv.h:333-339 */

typedef struct _M4U_DMA {
    int port;
    M4U_DMA_TYPE eDMAType;
    M4U_DMA_DIR eDMADir;
    unsigned long va;
    unsigned int size;
    unsigned int mva;
} M4U_DMA_STRUCT; /* m4u_priv.h:341-348 */

typedef struct _M4U_MAU {
    int port;
    bool write;
    unsigned int mva;
    unsigned int size;
    bool enable;
    bool force;
} M4U_MAU_STRUCT; /* m4u_priv.h:168-175 */

typedef struct _M4U_TF {
    int port;
    bool fgEnable;
} M4U_TF_STRUCT; /* m4u_priv.h:177-180 */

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
