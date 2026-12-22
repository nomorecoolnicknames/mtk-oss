// SPDX-License-Identifier: Apache-2.0
/*
 * M4U kernel ABI for the MediaTek MT6735/MT6737 family on the 4.9 kernel.
 * Line references are to the kernel tree:
 *   drivers/misc/mediatek/m4u/2.0/m4u.c
 *   drivers/misc/mediatek/m4u/2.0/m4u_v2.h
 *   drivers/misc/mediatek/m4u/2.0/m4u_v2_ext.h
 *   drivers/misc/mediatek/m4u/mt6735/m4u_priv.h
 *   drivers/misc/mediatek/m4u/mt6735/m4u_port.h
 *   drivers/misc/mediatek/m4u/mt6735/mt6735m/m4u_port.h
 *
 * Porting notes (3.18 -> 4.9):
 * - The driver is still the "2.0" pipeline (m4u/Makefile:
 *   obj-$(CONFIG_MACH_MT6735M) += 2.0/) plus the mt6735 platform files; the
 *   2.4 pipeline is only built for CONFIG_MACH_MT6758.
 * - The port id list changed completely: 3.18 cited the D1 list
 *   (mt6735/mt6735/m4u_port.h, 48 ports); this platform is
 *   CONFIG_MACH_MT6735M, and mt6735/m4u_port.h:21-23 dispatches to the D2
 *   list mt6735/mt6735m/m4u_port.h (29 entries, M4U_PORT_NR = 28). Most
 *   MEDIA_M4U_PORT_* values therefore differ from 3.18; each entry notes its
 *   3.18 value. Ports absent from the D2 list keep their name with value -1
 *   and an "unknown on k4.9" comment, following the 3.18 convention.
 * - Many ioctls are defined in m4u_priv.h but NOT dispatched by
 *   MTK_M4U_ioctl (2.0/m4u.c:2325-2536): unhandled commands fall to the
 *   default case and return -EINVAL (m4u.c:2531-2534). See the per-command
 *   comments below.
 */
#ifndef MTKOSS_MEDIA_M4U_H
#define MTKOSS_MEDIA_M4U_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/ioctl.h>

/* proc_create("m4u", 0, NULL, &m4u_fops) at 2.0/m4u.c:2974. The misc-device
 * registration that would create /dev/m4u is compiled out on this kernel
 * (#define __M4U_USE_PROC_NODE at m4u.c:2951 selects the proc branch of
 * MTK_M4U_Init, m4u.c:2953-2977), so /proc/m4u is the only node. */
#define MEDIA_M4U_DEVICE "/proc/m4u"

/* The stock libm4u.so of this family exports the M4U_PORT_* constants as
 * dynamic OBJECT symbols; the M5c values are the D2 list below. */
#define MEDIA_M4U_EXPORT_PORT_CONSTANTS 1

/* Kernel answers that differ from 3.18, for the emulated kernel of the tests:
 * a port outside 0..M4U_PORT_UNKNOWN-1 is -EFAULT (m4u.c:2345, :2371, :2396,
 * :2425, :2441, :2458); MONITOR_START/STOP pass the compat switch but have no
 * native case, and CONFIG_PORT_ARRAY is disabled: -EINVAL. */
#define MEDIA_M4U_KERNEL_CHECKS_PORT 1
#define MEDIA_M4U_KERNEL_NO_MONITOR 1
#define MEDIA_M4U_KERNEL_NO_PORT_ARRAY 1

/* Ioctl commands, mt6735/m4u_priv.h:326-356 (magic 'g' at :326). The command
 * numbering is identical to 3.18; what changed is which commands the driver
 * actually dispatches (2.0/m4u.c:2338-2524). */
#define MEDIA_M4U_IOCTL_MAGIC 'g' /* m4u_priv.h:326 */
#define MEDIA_M4U_T_POWER_ON _IOW(MEDIA_M4U_IOCTL_MAGIC, 0, int)               /* m4u_priv.h:327; dispatched m4u.c:2338 */
#define MEDIA_M4U_T_POWER_OFF _IOW(MEDIA_M4U_IOCTL_MAGIC, 1, int)              /* m4u_priv.h:328; dispatched m4u.c:2351 */
#define MEDIA_M4U_T_DUMP_REG _IOW(MEDIA_M4U_IOCTL_MAGIC, 2, int)               /* m4u_priv.h:329; NOT dispatched on k4.9 (default -EINVAL, m4u.c:2531-2534) */
#define MEDIA_M4U_T_DUMP_INFO _IOW(MEDIA_M4U_IOCTL_MAGIC, 3, int)              /* m4u_priv.h:330; dispatched m4u.c:2406 */
#define MEDIA_M4U_T_ALLOC_MVA _IOWR(MEDIA_M4U_IOCTL_MAGIC, 4, int)             /* m4u_priv.h:331; dispatched m4u.c:2364 */
#define MEDIA_M4U_T_DEALLOC_MVA _IOW(MEDIA_M4U_IOCTL_MAGIC, 5, int)            /* m4u_priv.h:332; dispatched m4u.c:2389 */
#define MEDIA_M4U_T_INSERT_TLB_RANGE _IOW(MEDIA_M4U_IOCTL_MAGIC, 6, int)       /* m4u_priv.h:333; NOT dispatched on k4.9 */
#define MEDIA_M4U_T_INVALID_TLB_RANGE _IOW(MEDIA_M4U_IOCTL_MAGIC, 7, int)      /* m4u_priv.h:334; NOT dispatched on k4.9 */
#define MEDIA_M4U_T_INVALID_TLB_ALL _IOW(MEDIA_M4U_IOCTL_MAGIC, 8, int)        /* m4u_priv.h:335; NOT dispatched on k4.9 */
#define MEDIA_M4U_T_MANUAL_INSERT_ENTRY _IOW(MEDIA_M4U_IOCTL_MAGIC, 9, int)    /* m4u_priv.h:336; NOT dispatched on k4.9 */
#define MEDIA_M4U_T_CACHE_SYNC _IOW(MEDIA_M4U_IOCTL_MAGIC, 10, int)            /* m4u_priv.h:337; dispatched m4u.c:2418 */
#define MEDIA_M4U_T_CONFIG_PORT _IOW(MEDIA_M4U_IOCTL_MAGIC, 11, int)           /* m4u_priv.h:338; dispatched m4u.c:2451 (under M4U_FPGAPORTING, defined at m4u_priv.h:36) */
#define MEDIA_M4U_T_CONFIG_ASSERT _IOW(MEDIA_M4U_IOCTL_MAGIC, 12, int)         /* m4u_priv.h:339; NOT dispatched on k4.9 */
#define MEDIA_M4U_T_INSERT_WRAP_RANGE _IOW(MEDIA_M4U_IOCTL_MAGIC, 13, int)     /* m4u_priv.h:340; NOT dispatched on k4.9 */
#define MEDIA_M4U_T_MONITOR_START _IOW(MEDIA_M4U_IOCTL_MAGIC, 14, int)         /* m4u_priv.h:341; NOT dispatched on k4.9 */
#define MEDIA_M4U_T_MONITOR_STOP _IOW(MEDIA_M4U_IOCTL_MAGIC, 15, int)          /* m4u_priv.h:342; NOT dispatched on k4.9 */
#define MEDIA_M4U_T_RESET_MVA_RELEASE_TLB _IOW(MEDIA_M4U_IOCTL_MAGIC, 16, int) /* m4u_priv.h:343; NOT dispatched on k4.9 */
#define MEDIA_M4U_T_CONFIG_PORT_ROTATOR _IOW(MEDIA_M4U_IOCTL_MAGIC, 17, int)   /* m4u_priv.h:344; NOT dispatched on k4.9 */
#define MEDIA_M4U_T_QUERY_MVA _IOW(MEDIA_M4U_IOCTL_MAGIC, 18, int)             /* m4u_priv.h:345; NOT dispatched on k4.9 */
#define MEDIA_M4U_T_M4UDRV_CONSTRUCT _IOW(MEDIA_M4U_IOCTL_MAGIC, 19, int)      /* m4u_priv.h:346; NOT dispatched on k4.9 */
#define MEDIA_M4U_T_M4UDRV_DECONSTRUCT _IOW(MEDIA_M4U_IOCTL_MAGIC, 20, int)    /* m4u_priv.h:347; NOT dispatched on k4.9 */
#define MEDIA_M4U_T_DUMP_PAGETABLE _IOW(MEDIA_M4U_IOCTL_MAGIC, 21, int)        /* m4u_priv.h:348; NOT dispatched on k4.9 */
#define MEDIA_M4U_T_REGISTER_BUFFER _IOW(MEDIA_M4U_IOCTL_MAGIC, 22, int)       /* m4u_priv.h:349; NOT dispatched on k4.9 */
#define MEDIA_M4U_T_CACHE_FLUSH_ALL _IOW(MEDIA_M4U_IOCTL_MAGIC, 23, int)       /* m4u_priv.h:350; dispatched m4u.c:2470 */
#define MEDIA_M4U_T_CONFIG_PORT_ARRAY _IOW(MEDIA_M4U_IOCTL_MAGIC, 26, int)     /* m4u_priv.h:351; DISABLED on k4.9: case body is #if 0'd and returns -EINVAL (m4u.c:2474-2496) */
#define MEDIA_M4U_T_CONFIG_MAU _IOW(MEDIA_M4U_IOCTL_MAGIC, 27, int)            /* m4u_priv.h:352; NOT dispatched on k4.9 (config_mau exists at mt6735/m4u_hw.c:255 but is unreachable via ioctl) */
#define MEDIA_M4U_T_CONFIG_TF _IOW(MEDIA_M4U_IOCTL_MAGIC, 28, int)             /* m4u_priv.h:353; dispatched m4u.c:2498 */
#define MEDIA_M4U_T_DMA_OP _IOW(MEDIA_M4U_IOCTL_MAGIC, 29, int)                /* m4u_priv.h:354; dispatched m4u.c:2434 */
#define MEDIA_M4U_T_SEC_INIT _IOW(MEDIA_M4U_IOCTL_MAGIC, 50, int)               /* m4u_priv.h:356; compiled out on k4.9: case is under M4U_TEE_SERVICE_ENABLE (m4u_priv.h:23-25) and CONFIG_TRUSTONIC_TEE_SUPPORT is not set */

/* Protection and flag bits, 2.0/m4u_v2_ext.h:19-31 (on 3.18 these lived in
 * m4u_v2.h; on 4.9 m4u_v2.h:21-23 includes m4u_v2_ext.h). Values unchanged. */
#define M4U_PROT_READ (1 << 0)  /* m4u_v2_ext.h:19 */
#define M4U_PROT_WRITE (1 << 1) /* m4u_v2_ext.h:20 */
#define M4U_PROT_CACHE (1 << 2) /* m4u_v2_ext.h:21 */
#define M4U_PROT_SHARE (1 << 3) /* m4u_v2_ext.h:22 */
#define M4U_PROT_SEC (1 << 4)   /* m4u_v2_ext.h:24 */
#define M4U_FLAGS_SEQ_ACCESS (1 << 0)     /* m4u_v2_ext.h:27 */
#define M4U_FLAGS_FIX_MVA (1 << 1)        /* m4u_v2_ext.h:28 */
#define M4U_FLAGS_SEC_SHAREABLE (1 << 2)  /* m4u_v2_ext.h:29 */
#define M4U_FLAGS_START_FROM (1 << 3)     /* m4u_v2_ext.h:30; new on k4.9 */
#define M4U_FLAGS_SG_READY (1 << 4)       /* m4u_v2_ext.h:31; new on k4.9 */

/* Framework property checked by m4u_config_mau in the stock libm4u.so (the
 * M5c .text is identical to the CT07 one, SPEC.md part 1). The kernel itself
 * does not dispatch the ioctl behind it. */
#define MEDIA_M4U_MAU_ENABLE_PROPERTY "mtk.m4u.mau.enable"

typedef enum {
    RT_RANGE_HIGH_PRIORITY = 0,
    SEQ_RANGE_LOW_PRIORITY = 1
} M4U_RANGE_PRIORITY_ENUM; /* m4u_v2_ext.h:38-41; unchanged from 3.18 */

typedef enum {
    M4U_CACHE_CLEAN_BY_RANGE,
    M4U_CACHE_INVALID_BY_RANGE,
    M4U_CACHE_FLUSH_BY_RANGE,
    M4U_CACHE_CLEAN_ALL,
    M4U_CACHE_INVALID_ALL,
    M4U_CACHE_FLUSH_ALL
} M4U_CACHE_SYNC_ENUM; /* m4u_v2_ext.h:55-63; unchanged from 3.18 */

typedef enum {
    M4U_DMA_MAP_AREA,
    M4U_DMA_UNMAP_AREA,
    M4U_DMA_FLUSH_BY_RANGE /* new on k4.9, m4u_v2_ext.h:68 */
} M4U_DMA_TYPE; /* m4u_v2_ext.h:65-69; 3.18 had only the first two entries */

typedef enum {
    M4U_DMA_FROM_DEVICE,
    M4U_DMA_TO_DEVICE,
    M4U_DMA_BIDIRECTIONAL
} M4U_DMA_DIR; /* m4u_v2_ext.h:71-75; unchanged from 3.18 */

/* Port ids of the MT6735M (D2) build, mt6735/mt6735m/m4u_port.h:21-55,
 * selected by mt6735/m4u_port.h:21-23 under CONFIG_MACH_MT6735M. The 3.18
 * header listed the D1 build (mt6735/mt6735/m4u_port.h, which still exists
 * in the 4.9 tree for CONFIG_MACH_MT6735 but is not built here). Each entry
 * notes its 3.18 value; entries with no D2 counterpart keep value -1 with an
 * "unknown on k4.9" comment (3.18 convention for absent ports). */
enum {
    MEDIA_M4U_PORT_DISP_OVL0 = 0,            /* m4u_port.h:22; 3.18: 0 (unchanged) */
    MEDIA_M4U_PORT_DISP_OVL1 = 1,            /* m4u_port.h:23; 3.18: -1 (absent) -> now present */
    MEDIA_M4U_PORT_DISP_RDMA0 = 2,           /* m4u_port.h:24; 3.18: 1 */
    MEDIA_M4U_PORT_DISP_WDMA0 = 3,           /* m4u_port.h:25; 3.18: 2 */
    MEDIA_M4U_PORT_MDP_RDMA = 4,             /* m4u_port.h:26; 3.18: 4 (unchanged) */
    MEDIA_M4U_PORT_MDP_WDMA = 5,             /* m4u_port.h:27; 3.18: 5 (unchanged) */
    MEDIA_M4U_PORT_MDP_WROT = 6,             /* m4u_port.h:28; 3.18: 6 (unchanged) */
    MEDIA_M4U_PORT_DISP_FAKE = 7,            /* m4u_port.h:29 (kernel spells it M4u_PORT_DISP_FAKE); 3.18: -1 (absent) -> now present */
    MEDIA_M4U_PORT_HW_VDEC_MC_EXT = 8,       /* m4u_port.h:31; 3.18: 7 */
    MEDIA_M4U_PORT_HW_VDEC_PP_EXT = 9,       /* m4u_port.h:32; 3.18: 8 */
    MEDIA_M4U_PORT_HW_VDEC_AVC_MV_EXT = 10,  /* m4u_port.h:33; 3.18: 9 */
    MEDIA_M4U_PORT_HW_VDEC_PRED_RD_EXT = 11, /* m4u_port.h:34; 3.18: 10 */
    MEDIA_M4U_PORT_HW_VDEC_PRED_WR_EXT = 12, /* m4u_port.h:35; 3.18: 11 */
    MEDIA_M4U_PORT_HW_VDEC_VLD_EXT = 13,     /* m4u_port.h:36; 3.18: 12 */
    MEDIA_M4U_PORT_HW_VDEC_PPWRAP_EXT = 14,  /* m4u_port.h:37; 3.18: 13 */
    MEDIA_M4U_PORT_IMGO = 15,                /* m4u_port.h:39; 3.18: 14 */
    MEDIA_M4U_PORT_IMGO2O = 16,              /* m4u_port.h:40; new on k4.9 (no 3.18 name) */
    MEDIA_M4U_PORT_IMG2O = 16,               /* the same port: the kernel spells it IMGO2O, the M5c stock libm4u.so exports M4U_PORT_IMG2O = 16; 3.18: 26 */
    MEDIA_M4U_PORT_LSCI = 17,                /* m4u_port.h:41; 3.18: 20 */
    MEDIA_M4U_PORT_VENC_BSDMA_VDEC_POST0 = 18, /* m4u_port.h:42; 3.18: -1 (absent) -> now present */
    MEDIA_M4U_PORT_JPGENC_RDMA = 19,         /* m4u_port.h:43; 3.18: 40 */
    MEDIA_M4U_PORT_CAM_IMGI = 20,            /* m4u_port.h:44; 3.18: -1 (absent) -> now present */
    MEDIA_M4U_PORT_CAM_ESFKO = 21,           /* m4u_port.h:45; 3.18: -1 (absent) -> now present */
    MEDIA_M4U_PORT_CAM_AAO = 22,             /* m4u_port.h:46; 3.18: -1 (absent) -> now present */
    MEDIA_M4U_PORT_JPGENC_BSDMA = 23,        /* m4u_port.h:47; 3.18: 41 */
    MEDIA_M4U_PORT_VENC_MVQP = 24,           /* m4u_port.h:48; 3.18: -1 (absent) -> now present */
    MEDIA_M4U_PORT_VENC_MC = 25,             /* m4u_port.h:49; 3.18: -1 (absent) -> now present */
    MEDIA_M4U_PORT_VENC_CDMA_VDEC_CDMA = 26, /* m4u_port.h:50; 3.18: -1 (absent) -> now present */
    MEDIA_M4U_PORT_VENC_REC_VDEC_WDMA = 27,  /* m4u_port.h:51; 3.18: -1 (absent) -> now present */
    MEDIA_M4U_PORT_UNKNOWN = 28,             /* m4u_port.h:53; 3.18: 48 */
    MEDIA_M4U_PORT_NR = 28,                  /* m4u_port.h:55; 3.18: 48 */

    /* The remaining 3.18 names have no counterpart in the D2 port list
     * (mt6735/mt6735m/m4u_port.h:21-54). unknown on k4.9: the D2 list simply
     * does not define these ports; would be settled by the D1 list
     * (mt6735/mt6735/m4u_port.h) if a CONFIG_MACH_MT6735 build is ever
     * targeted. Value -1 retained per the 3.18 convention for absent ports. */
    MEDIA_M4U_PORT_DISP_RDMA1 = -1,       /* 3.18: 3;  unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_RRZO = -1,             /* 3.18: 15; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_AAO = -1,              /* 3.18: 16; unknown on k4.9: D2 names this port CAM_AAO (22), no M4U_PORT_AAO */
    MEDIA_M4U_PORT_LCSO = -1,             /* 3.18: 17; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_ESFKO = -1,            /* 3.18: 18; unknown on k4.9: D2 names this port CAM_ESFKO (21), no M4U_PORT_ESFKO */
    MEDIA_M4U_PORT_IMGO_S = -1,           /* 3.18: 19; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_LSCI_D = -1,           /* 3.18: 21; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_BPCI = -1,             /* 3.18: 22; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_BPCI_D = -1,           /* 3.18: 23; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_UFDI = -1,             /* 3.18: 24; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_IMGI = -1,             /* 3.18: 25; unknown on k4.9: D2 names this port CAM_IMGI (20), no M4U_PORT_IMGI */
    MEDIA_M4U_PORT_IMG3O = -1,            /* 3.18: 27; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_VIPI = -1,             /* 3.18: 28; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_VIP2I = -1,            /* 3.18: 29; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_VIP3I = -1,            /* 3.18: 30; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_LCEI = -1,             /* 3.18: 31; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_RB = -1,               /* 3.18: 32; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_RP = -1,               /* 3.18: 33; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_WR = -1,               /* 3.18: 34; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_VENC_RCPU = -1,        /* 3.18: 35; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_VENC_REC = -1,         /* 3.18: 36; unknown on k4.9: not in D2 list (D2 has VENC_REC_VDEC_WDMA=27, a different name) */
    MEDIA_M4U_PORT_VENC_BSDMA = -1,       /* 3.18: 37; unknown on k4.9: not in D2 list (D2 has VENC_BSDMA_VDEC_POST0=18, a different name) */
    MEDIA_M4U_PORT_VENC_SV_COMV = -1,     /* 3.18: 38; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_VENC_RD_COMV = -1,     /* 3.18: 39; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_JPGDEC_WDMA = -1,      /* 3.18: 42; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_JPGDEC_BSDMA = -1,     /* 3.18: 43; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_VENC_CUR_LUMA = -1,    /* 3.18: 44; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_VENC_CUR_CHROMA = -1,  /* 3.18: 45; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_VENC_REF_LUMA = -1,    /* 3.18: 46; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_VENC_REF_CHROMA = -1,  /* 3.18: 47; unknown on k4.9: not in D2 list */
    MEDIA_M4U_PORT_DISP_OD_R = -1,        /* 3.18: -1; unknown on k4.9: still not in D2 list */
    MEDIA_M4U_PORT_DISP_OD_W = -1         /* 3.18: -1; unknown on k4.9: still not in D2 list */
};

typedef struct _M4U_PORT {
    int ePortID; /* M4U_PORT_ID (typedef int, m4u_v2_ext.h:17) */
    unsigned int Virtuality;
    unsigned int Security;
    unsigned int domain;
    unsigned int Distance;
    unsigned int Direction;
} M4U_PORT_STRUCT; /* m4u_v2_ext.h:45-52; layout unchanged from 3.18 */

/* unknown on k4.9: M4U_PORT_ROTATOR no longer exists anywhere in the 4.9 m4u
 * driver (no definition under drivers/misc/mediatek/m4u/); the
 * CONFIG_PORT_ROTATOR ioctl (17) is in any case not dispatched
 * (m4u.c:2531-2534). Would be settled by the 4.9 stock libm4u userspace.
 * Name kept with the 3.18 layout for compile compatibility. */
typedef struct _M4U_PORT_ROTATOR {
    int ePortID;
} M4U_PORT_ROTATOR; /* 3.18 layout; unknown on k4.9 (see above) */

/* struct m4u_port_array as the callers of the stock library allocate it: 51
 * bytes, the userspace ABI (the .text of the M5c stock libm4u.so is identical
 * to the CT07 one). The kernel struct is 28 bytes (2.0/m4u_v2.h:25-30,
 * M4U_PORT_NR at mt6735m/m4u_port.h:55), but the ioctl that would read it is
 * disabled and returns -EINVAL (#if 0 at m4u.c:2475-2496). */
#define MEDIA_M4U_PORT_ARRAY_LEN 51
struct m4u_port_array {
    unsigned char ports[MEDIA_M4U_PORT_ARRAY_LEN];
};

/* 32-bit (compat) layouts, mirroring COMPAT_M4U_*_STRUCT at
 * 2.0/m4u.c:2536-2561; the native kernel structs are at
 * mt6735/m4u_priv.h:298-323 (MOUDLE), :308-314 (CACHE), :316-323 (DMA),
 * :148-155 (MAU), :157-160 (TF). Field layouts are unchanged from 3.18; the
 * port member changed type from int to M4U_PORT_ID (typedef int,
 * m4u_v2_ext.h:17), which does not affect the layout. */
typedef struct {
    int port;
    unsigned long BufAddr;
    unsigned int BufSize;
    unsigned int prot;
    unsigned int MVAStart;
    unsigned int MVAEnd;
    unsigned int flags;
} M4U_MOUDLE_STRUCT; /* m4u_priv.h:298-306; compat mirror m4u.c:2536-2544 */

typedef struct {
    int port;
    M4U_CACHE_SYNC_ENUM eCacheSync;
    unsigned long va;
    unsigned int size;
    unsigned int mva;
} M4U_CACHE_STRUCT; /* m4u_priv.h:308-314; compat mirror m4u.c:2546-2552 */

typedef struct _M4U_DMA {
    int port;
    M4U_DMA_TYPE eDMAType;
    M4U_DMA_DIR eDMADir;
    unsigned long va;
    unsigned int size;
    unsigned int mva;
} M4U_DMA_STRUCT; /* m4u_priv.h:316-323; compat mirror m4u.c:2554-2561 */

typedef struct _M4U_MAU {
    int port;
    bool write;
    unsigned int mva;
    unsigned int size;
    bool enable;
    bool force;
} M4U_MAU_STRUCT; /* m4u_priv.h:148-155; layout unchanged from 3.18 */

typedef struct _M4U_TF {
    int port;
    bool fgEnable;
} M4U_TF_STRUCT; /* m4u_priv.h:157-160; layout unchanged from 3.18 */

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
