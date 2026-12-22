// SPDX-License-Identifier: Apache-2.0
/*
 * Compile-time and run-time check of the media platform ABI and the emulated
 * kernel's answers. tests/run.sh compares the printed values with the kernel
 * ABI cited in platform/mt6735-k3.18/media*.h and the shell checks the trace.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "media_bwc.h"
#include "media_m4u.h"

MEDIA_STATIC_ASSERT(MEDIA_M4U_T_POWER_ON == 0x40046700, "POWER_ON");
MEDIA_STATIC_ASSERT(MEDIA_M4U_T_POWER_OFF == 0x40046701, "POWER_OFF");
MEDIA_STATIC_ASSERT(MEDIA_M4U_T_DUMP_INFO == 0x40046703, "DUMP_INFO");
MEDIA_STATIC_ASSERT(MEDIA_M4U_T_ALLOC_MVA == 0xc0046704, "ALLOC_MVA");
MEDIA_STATIC_ASSERT(MEDIA_M4U_T_DEALLOC_MVA == 0x40046705, "DEALLOC_MVA");
MEDIA_STATIC_ASSERT(MEDIA_M4U_T_CACHE_SYNC == 0x4004670a, "CACHE_SYNC");
MEDIA_STATIC_ASSERT(MEDIA_M4U_T_CONFIG_PORT == 0x4004670b, "CONFIG_PORT");
MEDIA_STATIC_ASSERT(MEDIA_M4U_T_MONITOR_START == 0x4004670e, "MONITOR_START");
MEDIA_STATIC_ASSERT(MEDIA_M4U_T_MONITOR_STOP == 0x4004670f, "MONITOR_STOP");
MEDIA_STATIC_ASSERT(MEDIA_M4U_T_DUMP_PAGETABLE == 0x40046715, "DUMP_PAGETABLE");
MEDIA_STATIC_ASSERT(MEDIA_M4U_T_CACHE_FLUSH_ALL == 0x40046717, "CACHE_FLUSH_ALL");
MEDIA_STATIC_ASSERT(MEDIA_M4U_T_CONFIG_PORT_ARRAY == 0x4004671a, "CONFIG_PORT_ARRAY");
MEDIA_STATIC_ASSERT(MEDIA_M4U_T_CONFIG_MAU == 0x4004671b, "CONFIG_MAU");
MEDIA_STATIC_ASSERT(MEDIA_M4U_T_CONFIG_TF == 0x4004671c, "CONFIG_TF");
MEDIA_STATIC_ASSERT(MEDIA_M4U_T_DMA_OP == 0x4004671d, "DMA_OP");
MEDIA_STATIC_ASSERT(MEDIA_M4U_T_SEC_INIT == 0x40046732, "SEC_INIT");
#ifdef __LP64__
MEDIA_STATIC_ASSERT(sizeof(M4U_MOUDLE_STRUCT) == 40, "M4U_MOUDLE_STRUCT");
MEDIA_STATIC_ASSERT(sizeof(M4U_CACHE_STRUCT) == 24, "M4U_CACHE_STRUCT");
MEDIA_STATIC_ASSERT(sizeof(M4U_DMA_STRUCT) == 32, "M4U_DMA_STRUCT");
#else
MEDIA_STATIC_ASSERT(sizeof(M4U_MOUDLE_STRUCT) == 28, "M4U_MOUDLE_STRUCT");
MEDIA_STATIC_ASSERT(sizeof(M4U_CACHE_STRUCT) == 20, "M4U_CACHE_STRUCT");
MEDIA_STATIC_ASSERT(sizeof(M4U_DMA_STRUCT) == 24, "M4U_DMA_STRUCT");
#endif
MEDIA_STATIC_ASSERT(sizeof(M4U_PORT_STRUCT) == 24, "M4U_PORT_STRUCT");
MEDIA_STATIC_ASSERT(sizeof(M4U_MAU_STRUCT) == 20, "M4U_MAU_STRUCT");
MEDIA_STATIC_ASSERT(sizeof(M4U_TF_STRUCT) == 8, "M4U_TF_STRUCT");
#ifdef MEDIA_M4U_EXPORT_PORT_CONSTANTS
MEDIA_STATIC_ASSERT(sizeof(struct m4u_port_array) == 51, "m4u_port_array");
MEDIA_STATIC_ASSERT(MEDIA_M4U_PORT_DISP_OVL0 == 0, "port ovl0");
#ifdef MEDIA_MMDVFS_D2_MODEL
MEDIA_STATIC_ASSERT(MEDIA_M4U_PORT_UNKNOWN == 28, "port unknown");
MEDIA_STATIC_ASSERT(MEDIA_M4U_PORT_DISP_OVL1 == 1, "D2 ovl1 port");
#else
MEDIA_STATIC_ASSERT(MEDIA_M4U_PORT_UNKNOWN == 48, "port unknown");
MEDIA_STATIC_ASSERT(MEDIA_M4U_PORT_DISP_OVL1 == -1, "stock -1 port");
#endif
#else
MEDIA_STATIC_ASSERT(sizeof(struct m4u_port_array) == 71, "m4u_port_array");
MEDIA_STATIC_ASSERT(MEDIA_M4U_PORT_DISP_OVL0 == 0, "port ovl0");
MEDIA_STATIC_ASSERT(MEDIA_M4U_PORT_UNKNOWN == 71, "port unknown");
MEDIA_STATIC_ASSERT(MEDIA_M4U_PORT_DISP_OVL1 == 46, "mt6757 ovl1 port");
#endif

MEDIA_STATIC_ASSERT(MEDIA_BWC_IOC_SMI_BWC_CONFIG == 0x40084f18, "SMI_BWC_CONFIG");
MEDIA_STATIC_ASSERT(MEDIA_BWC_IOC_SMI_BWC_INFO_SET == 0xc00c4f1c, "SMI_BWC_INFO_SET");
MEDIA_STATIC_ASSERT(MEDIA_BWC_IOC_SMI_BWC_INFO_GET == 0xc0384f1d, "SMI_BWC_INFO_GET");
#ifdef MEDIA_MMDVFS_V2_MODEL
MEDIA_STATIC_ASSERT(MEDIA_BWC_IOC_MMDVFS_CMD == 0x40284f58, "MMDVFS_CMD");
#elif defined(MEDIA_MMDVFS_D2_MODEL)
MEDIA_STATIC_ASSERT(MEDIA_BWC_IOC_MMDVFS_CMD == 0x402c4f58, "MMDVFS_CMD");
#else
MEDIA_STATIC_ASSERT(MEDIA_BWC_IOC_MMDVFS_CMD == 0x401c4f58, "MMDVFS_CMD");
#endif
MEDIA_STATIC_ASSERT(sizeof(MTK_SMI_BWC_CONFIG) == 8, "MTK_SMI_BWC_CONFIG");
MEDIA_STATIC_ASSERT(sizeof(MTK_SMI_BWC_INFO_SET) == 12, "MTK_SMI_BWC_INFO_SET");
MEDIA_STATIC_ASSERT(sizeof(MTK_SMI_BWC_MM_INFO) == 56, "MTK_SMI_BWC_MM_INFO");
MEDIA_STATIC_ASSERT(sizeof(MTK_SMI_BWC_MM_INFO_USER) == 56, "MTK_SMI_BWC_MM_INFO_USER");
#ifdef MEDIA_MMDVFS_V2_MODEL
MEDIA_STATIC_ASSERT(sizeof(MTK_MMDVFS_CMD) == 40, "MTK_MMDVFS_CMD");
MEDIA_STATIC_ASSERT(MEDIA_SMI_BWC_SCEN_CNT == 18, "scenario count");
MEDIA_STATIC_ASSERT(MEDIA_MMDVFS_SCEN_COUNT == 24, "MMDVFS scenario count");
#elif defined(MEDIA_MMDVFS_D2_MODEL)
MEDIA_STATIC_ASSERT(sizeof(MTK_MMDVFS_CMD) == 44, "MTK_MMDVFS_CMD");
MEDIA_STATIC_ASSERT(MEDIA_SMI_BWC_SCEN_CNT == 19, "scenario count");
MEDIA_STATIC_ASSERT(MEDIA_MMDVFS_SCEN_COUNT == 30, "MMDVFS scenario count");
#else
MEDIA_STATIC_ASSERT(sizeof(MTK_MMDVFS_CMD) == 28, "MTK_MMDVFS_CMD");
MEDIA_STATIC_ASSERT(MEDIA_SMI_BWC_SCEN_CNT == 14, "scenario count");
MEDIA_STATIC_ASSERT(MEDIA_MMDVFS_SCEN_COUNT == 20, "MMDVFS scenario count");
#endif
MEDIA_STATIC_ASSERT(MEDIA_BWC_DEFAULT_HW_OVL_LIMIT == 0xdd7c00, "hw_ovl_limit");

extern int property_get(const char* key, char* value, const char* default_value);

static const char* errname(int err) {
    switch (err) {
        case EINVAL:
            return "EINVAL";
        case ENOTTY:
            return "ENOTTY";
        case EFAULT:
            return "EFAULT";
        case EPERM:
            return "EPERM";
        case ENOENT:
            return "ENOENT";
        default:
            return "other";
    }
}

/* Two ports every platform has; the camera ones are absent from the D2 list. */
#define PORT_A (MEDIA_M4U_PORT_IMG2O >= 0 ? MEDIA_M4U_PORT_IMG2O : MEDIA_M4U_PORT_MDP_RDMA)
#define PORT_B (MEDIA_M4U_PORT_IMGI >= 0 ? MEDIA_M4U_PORT_IMGI : MEDIA_M4U_PORT_MDP_WDMA)

int main(void) {
    printf("abi m4u=0x%08lx,0x%08lx,0x%08lx,0x%08lx,0x%08lx,0x%08lx,0x%08lx,0x%08lx\n",
           (unsigned long)MEDIA_M4U_T_POWER_ON, (unsigned long)MEDIA_M4U_T_ALLOC_MVA,
           (unsigned long)MEDIA_M4U_T_DEALLOC_MVA, (unsigned long)MEDIA_M4U_T_CACHE_SYNC,
           (unsigned long)MEDIA_M4U_T_CONFIG_PORT, (unsigned long)MEDIA_M4U_T_CACHE_FLUSH_ALL,
           (unsigned long)MEDIA_M4U_T_CONFIG_PORT_ARRAY, (unsigned long)MEDIA_M4U_T_DMA_OP);
    printf("abi m4u2=0x%08lx,0x%08lx,0x%08lx,0x%08lx,0x%08lx,0x%08lx\n",
           (unsigned long)MEDIA_M4U_T_DUMP_INFO, (unsigned long)MEDIA_M4U_T_MONITOR_START,
           (unsigned long)MEDIA_M4U_T_MONITOR_STOP, (unsigned long)MEDIA_M4U_T_DUMP_PAGETABLE,
           (unsigned long)MEDIA_M4U_T_CONFIG_MAU, (unsigned long)MEDIA_M4U_T_CONFIG_TF);
    printf("abi bwc=0x%08lx,0x%08lx,0x%08lx,0x%08lx\n", (unsigned long)MEDIA_BWC_IOC_SMI_BWC_CONFIG,
           (unsigned long)MEDIA_BWC_IOC_SMI_BWC_INFO_SET,
           (unsigned long)MEDIA_BWC_IOC_SMI_BWC_INFO_GET, (unsigned long)MEDIA_BWC_IOC_MMDVFS_CMD);
    printf("abi sizes m4u=%zu,%zu,%zu,%zu,%zu,%zu,%zu bwc=%zu,%zu,%zu,%zu\n",
           sizeof(M4U_MOUDLE_STRUCT), sizeof(M4U_CACHE_STRUCT), sizeof(M4U_DMA_STRUCT),
           sizeof(M4U_PORT_STRUCT), sizeof(M4U_MAU_STRUCT), sizeof(M4U_TF_STRUCT),
           sizeof(struct m4u_port_array), sizeof(MTK_SMI_BWC_CONFIG), sizeof(MTK_SMI_BWC_INFO_SET),
           sizeof(MTK_SMI_BWC_MM_INFO), sizeof(MTK_MMDVFS_CMD));
    printf("abi paths=%s %s %s %s\n", MEDIA_M4U_DEVICE, MEDIA_BWC_SMI_DEVICE,
           MEDIA_BWC_EMI_SCENARIO_PATH, MEDIA_BWC_DDR_TYPE_PATH);
    printf("abi ports=%d,%d,%d scenarios=%d,%d ovl=0x%x\n", MEDIA_M4U_PORT_DISP_OVL0,
           MEDIA_M4U_PORT_UNKNOWN, MEDIA_M4U_PORT_DISP_OVL1, MEDIA_SMI_BWC_SCEN_CNT,
           MEDIA_MMDVFS_SCEN_COUNT, MEDIA_BWC_DEFAULT_HW_OVL_LIMIT);

    int mfd = open(MEDIA_M4U_DEVICE, O_RDONLY);
    printf("m4u open=%s\n", mfd >= 0 ? "fd" : "fail");

    M4U_MOUDLE_STRUCT mod;
    memset(&mod, 0, sizeof(mod));
    mod.port = PORT_A;
    mod.BufAddr = 0x1000;
    mod.BufSize = 0x1000;
    mod.prot = M4U_PROT_READ | M4U_PROT_WRITE;
    int r = ioctl(mfd, MEDIA_M4U_T_ALLOC_MVA, &mod);
    printf("m4u alloc ret=%d mva_set=%d\n", r, mod.MVAStart != 0 ? 1 : 0);
    unsigned mva = mod.MVAStart;

    M4U_MOUDLE_STRUCT zero;
    memset(&zero, 0, sizeof(zero));
    zero.port = PORT_A;
    errno = 0;
    r = ioctl(mfd, MEDIA_M4U_T_ALLOC_MVA, &zero);
    printf("m4u alloc_zero ret=%d errno=%s\n", r, errname(errno));

    M4U_MOUDLE_STRUCT fixed;
    memset(&fixed, 0, sizeof(fixed));
    fixed.port = PORT_B;
    fixed.BufAddr = 0x2000;
    fixed.BufSize = 0x1000;
    fixed.flags = M4U_FLAGS_FIX_MVA;
    errno = 0;
    r = ioctl(mfd, MEDIA_M4U_T_ALLOC_MVA, &fixed);
    printf("m4u alloc_fix0 ret=%d errno=%s\n", r, errname(errno));
    fixed.MVAStart = 0x80000000u;
    r = ioctl(mfd, MEDIA_M4U_T_ALLOC_MVA, &fixed);
    printf("m4u alloc_fix ret=%d mva=0x%x\n", r, fixed.MVAStart);
    M4U_MOUDLE_STRUCT fixed2 = fixed;
    errno = 0;
    r = ioctl(mfd, MEDIA_M4U_T_ALLOC_MVA, &fixed2);
    printf("m4u alloc_fix_overlap ret=%d errno=%s\n", r, errname(errno));

    M4U_CACHE_STRUCT cache;
    memset(&cache, 0, sizeof(cache));
    cache.port = mod.port;
    cache.eCacheSync = M4U_CACHE_CLEAN_BY_RANGE;
    cache.va = mod.BufAddr;
    cache.size = mod.BufSize;
    cache.mva = mva;
    r = ioctl(mfd, MEDIA_M4U_T_CACHE_SYNC, &cache);
    printf("m4u cache_match ret=%d\n", r);
    cache.size = 0x2000;
    errno = 0;
    r = ioctl(mfd, MEDIA_M4U_T_CACHE_SYNC, &cache);
    printf("m4u cache_mismatch ret=%d errno=%s\n", r, errname(errno));
    cache.eCacheSync = M4U_CACHE_INVALID_ALL;
    errno = 0;
    r = ioctl(mfd, MEDIA_M4U_T_CACHE_SYNC, &cache);
    printf("m4u cache_invalid_all ret=%d errno=%s\n", r, errname(errno));

    M4U_DMA_STRUCT dma;
    memset(&dma, 0, sizeof(dma));
    dma.port = mod.port;
    dma.eDMAType = M4U_DMA_MAP_AREA;
    dma.eDMADir = M4U_DMA_TO_DEVICE;
    dma.va = mod.BufAddr;
    dma.size = mod.BufSize;
    dma.mva = mva;
    r = ioctl(mfd, MEDIA_M4U_T_DMA_OP, &dma);
    printf("m4u dma_match ret=%d\n", r);
    dma.mva = mva + 0x1000u;
    errno = 0;
    r = ioctl(mfd, MEDIA_M4U_T_DMA_OP, &dma);
    printf("m4u dma_mismatch ret=%d errno=%s\n", r, errname(errno));
#ifdef MEDIA_M4U_DMA_TYPE_FLUSH_BY_RANGE
    dma.eDMAType = M4U_DMA_FLUSH_BY_RANGE;
    dma.mva = mva;
    r = ioctl(mfd, MEDIA_M4U_T_DMA_OP, &dma);
    printf("m4u dma_flush_match ret=%d\n", r);
    dma.mva = mva + 0x1000u;
    errno = 0;
    r = ioctl(mfd, MEDIA_M4U_T_DMA_OP, &dma);
    printf("m4u dma_flush_mismatch ret=%d errno=%s\n", r, errname(errno));
#endif

    M4U_PORT_STRUCT port;
    memset(&port, 0, sizeof(port));
    port.ePortID = PORT_A;
    port.Virtuality = 1;
    r = ioctl(mfd, MEDIA_M4U_T_CONFIG_PORT, &port);
    printf("m4u config_port ret=%d\n", r);
#ifdef MEDIA_M4U_KERNEL_CHECKS_PORT
    port.ePortID = MEDIA_M4U_PORT_UNKNOWN;
    errno = 0;
    r = ioctl(mfd, MEDIA_M4U_T_CONFIG_PORT, &port);
    printf("m4u config_port_bad ret=%d errno=%s\n", r, errname(errno));
#endif
#ifdef MEDIA_M4U_KERNEL_NO_PORT_ARRAY
    struct m4u_port_array ports;
    memset(&ports, 0, sizeof(ports));
    errno = 0;
    r = ioctl(mfd, MEDIA_M4U_T_CONFIG_PORT_ARRAY, &ports);
    printf("m4u config_port_array ret=%d errno=%s\n", r, errname(errno));
#endif

    M4U_MAU_STRUCT mau;
    memset(&mau, 0, sizeof(mau));
    errno = 0;
    r = ioctl(mfd, MEDIA_M4U_T_CONFIG_MAU, &mau);
    printf("m4u config_mau ret=%d errno=%s\n", r, errname(errno));
    M4U_TF_STRUCT tf;
    memset(&tf, 0, sizeof(tf));
    errno = 0;
    r = ioctl(mfd, MEDIA_M4U_T_CONFIG_TF, &tf);
    printf("m4u config_tf ret=%d errno=%s\n", r, errname(errno));
    errno = 0;
    r = ioctl(mfd, MEDIA_M4U_T_DUMP_PAGETABLE, &mod);
    printf("m4u dump_pagetable ret=%d errno=%s\n", r, errname(errno));
    errno = 0;
    r = ioctl(mfd, MEDIA_M4U_T_SEC_INIT, &port);
    printf("m4u sec_init ret=%d errno=%s\n", r, errname(errno));
    errno = 0;
    r = ioctl(mfd, 0x40046799, &port);
    printf("m4u unknown ret=%d errno=%s\n", r, errname(errno));

    M4U_MOUDLE_STRUCT del;
    memset(&del, 0, sizeof(del));
    del.port = mod.port;
    del.MVAStart = mva;
    r = ioctl(mfd, MEDIA_M4U_T_DEALLOC_MVA, &del);
    printf("m4u dealloc ret=%d\n", r);
    errno = 0;
    r = ioctl(mfd, MEDIA_M4U_T_DEALLOC_MVA, &del);
    printf("m4u dealloc_again ret=%d errno=%s\n", r, errname(errno));
    close(mfd);

    int sfd = open(MEDIA_BWC_SMI_DEVICE, O_RDONLY);
    printf("smi open=%s\n", sfd >= 0 ? "fd" : "fail");

    MTK_SMI_BWC_CONFIG cfg;
    cfg.scenario = MEDIA_SMI_BWC_SCEN_NORMAL;
    cfg.b_on_off = 1;
    r = ioctl(sfd, MEDIA_BWC_IOC_SMI_BWC_CONFIG, &cfg);
    printf("smi config_ok ret=%d\n", r);
    cfg.scenario = MEDIA_SMI_BWC_SCEN_CNT;
    cfg.b_on_off = 1;
    errno = 0;
    r = ioctl(sfd, MEDIA_BWC_IOC_SMI_BWC_CONFIG, &cfg);
    printf("smi config_bad ret=%d errno=%s\n", r, errname(errno));

    MTK_SMI_BWC_INFO_SET set;
    set.property = MEDIA_SMI_BWC_INFO_SENSOR_SIZE;
    set.value1 = 640;
    set.value2 = 480;
    r = ioctl(sfd, MEDIA_BWC_IOC_SMI_BWC_INFO_SET, &set);
    printf("smi info_set ret=%d\n", r);
    MTK_SMI_BWC_MM_INFO info;
    memset(&info, 0, sizeof(info));
    r = ioctl(sfd, MEDIA_BWC_IOC_SMI_BWC_INFO_GET, &info);
    printf("smi info_get ret=%d sensor=%dx%d ovl=0x%x\n", r, info.sensor_size[0],
           info.sensor_size[1], info.hw_ovl_limit);

#ifdef MEDIA_MMDVFS_V2_MODEL
    /* v2 probe sequence, hand-computed against mmdvfs_mgr_v2.c. State when
     * this runs: the earlier "smi config_ok" probe turned scenario NORMAL
     * on (concurrency bit 0), the emulated ddr_type file answers
     * LPDDR4_2667 (is_lpddr4=1, default step LOW_LOW), all
     * scen_voltage[] = DEFAULT_STEP, current_step = LOW_LOW,
     * mmsys clk = MEDIUM. */
    MTK_MMDVFS_CMD cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_SET;      /* concurrency bit 0 set */
    cmd.scen = MEDIA_SMI_BWC_SCEN_NORMAL;
    cmd.sensor_size = 307200;
    cmd.sensor_fps = 30;
    cmd.camera_mode = MEDIA_MMDVFS_CAMERA_MODE_FLAG_DEFAULT;
    r = ioctl(sfd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd);
    printf("smi mmdvfs_set ret=%d cmd_ret=%d\n", r, (int)cmd.ret);
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_SET;      /* VR not on: concurrency */
    cmd.scen = MEDIA_SMI_BWC_SCEN_VR;
    cmd.camera_mode = MEDIA_MMDVFS_CAMERA_MODE_FLAG_DEFAULT;
    r = ioctl(sfd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd);
    printf("smi mmdvfs_set_noconc ret=%d cmd_ret=%d\n", r, (int)cmd.ret);
    cfg.scenario = MEDIA_SMI_BWC_SCEN_VR;      /* turn VR on */
    cfg.b_on_off = 1;
    r = ioctl(sfd, MEDIA_BWC_IOC_SMI_BWC_CONFIG, &cfg);
    printf("smi config_vr_on ret=%d\n", r);
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_SET;      /* query fills 307200@30 */
    cmd.scen = MEDIA_SMI_BWC_SCEN_VR;
    cmd.camera_mode = MEDIA_MMDVFS_CAMERA_MODE_FLAG_DEFAULT;
    r = ioctl(sfd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd);
    printf("smi mmdvfs_set_vr ret=%d cmd_ret=%d\n", r, (int)cmd.ret);
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_GET;
    cmd.ret = 0x77;                            /* must be overwritten */
    r = ioctl(sfd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd);
    printf("smi mmdvfs_get ret=%d cmd_ret=0x%x\n", r, cmd.ret);
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_QUERY;    /* VR now LOW: LOW2LOW */
    cmd.scen = MEDIA_SMI_BWC_SCEN_VR;
    cmd.camera_mode = MEDIA_MMDVFS_CAMERA_MODE_FLAG_DEFAULT;
    r = ioctl(sfd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd);
    printf("smi mmdvfs_query_vr ret=%d cmd_ret=%d\n", r, (int)cmd.ret);
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_QUERY;    /* ICFP HIGH vs LOW */
    cmd.scen = MEDIA_SMI_BWC_SCEN_ICFP;
    cmd.camera_mode = MEDIA_MMDVFS_CAMERA_MODE_FLAG_DEFAULT;
    r = ioctl(sfd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd);
    printf("smi mmdvfs_query_icfp ret=%d cmd_ret=%d\n", r, (int)cmd.ret);
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_CONFIG;   /* ret untouched */
    cmd.boost_disable = 1;
    cmd.ddr_type = 0;                          /* LPDDR3: is_lpddr4 = 0 */
    cmd.ret = 0x77;
    r = ioctl(sfd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd);
    printf("smi mmdvfs_config ret=%d cmd_ret=0x%x\n", r, cmd.ret);
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_QUERY;    /* default step now LOW */
    cmd.scen = MEDIA_SMI_BWC_SCEN_NORMAL;
    cmd.camera_mode = MEDIA_MMDVFS_CAMERA_MODE_FLAG_DEFAULT;
    r = ioctl(sfd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd);
    printf("smi mmdvfs_query_normal ret=%d cmd_ret=%d\n", r, (int)cmd.ret);
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_STEP_SET; /* VR to HIGH/HIGH */
    cmd.scen = MEDIA_SMI_BWC_SCEN_VR;
    cmd.step = 0x0101;
    r = ioctl(sfd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd);
    printf("smi mmdvfs_step_set ret=%d cmd_ret=%d\n", r, (int)cmd.ret);
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_GET;
    r = ioctl(sfd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd);
    printf("smi mmdvfs_get_high ret=%d cmd_ret=0x%x\n", r, cmd.ret);
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_STEP_SET; /* scen >= 24: -1 */
    cmd.scen = (MTK_SMI_BWC_SCEN)MEDIA_MMDVFS_SCEN_COUNT;
    cmd.step = 0x0101;
    r = ioctl(sfd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd);
    printf("smi mmdvfs_step_set_bad ret=%d cmd_ret=%d\n", r, (int)cmd.ret);
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_SET;      /* scen 18 not concurrent */
    cmd.scen = MEDIA_SMI_BWC_SCEN_CNT;
    r = ioctl(sfd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd);
    printf("smi mmdvfs_set_bad ret=%d cmd_ret=%d\n", r, (int)cmd.ret);
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = 9;                              /* unknown: ret untouched */
    cmd.ret = 0x77;
    r = ioctl(sfd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd);
    printf("smi mmdvfs_invalid ret=%d cmd_ret=0x%x\n", r, cmd.ret);
#else
    MTK_MMDVFS_CMD cmd;
#ifdef MEDIA_MMDVFS_D2_MODEL
    /* A camera scenario needs the high step from 5.8 MP on; the size of the
     * last SET is used when a query gives none (mmdvfs_mgr.c:144-187). */
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_QUERY;
    cmd.scen = MEDIA_SMI_BWC_SCEN_VR;
    cmd.sensor_size = MEDIA_MMDVFS_PIXEL_NUM_SENSOR_6M - 1;
    r = ioctl(sfd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd);
    printf("smi mmdvfs_query_vr_small ret=%d cmd_ret=%d\n", r, (int)cmd.ret);
    cmd.sensor_size = MEDIA_MMDVFS_PIXEL_NUM_SENSOR_6M;
    r = ioctl(sfd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd);
    printf("smi mmdvfs_query_vr_big ret=%d cmd_ret=%d\n", r, (int)cmd.ret);
#endif
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_SET;
    cmd.scen = MEDIA_SMI_BWC_SCEN_ICFP;
    cmd.sensor_size = 307200;
    cmd.sensor_fps = 30;
    cmd.camera_mode = MEDIA_MMDVFS_CAMERA_MODE_FLAG_DEFAULT;
    r = ioctl(sfd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd);
    printf("smi mmdvfs_set ret=%d cmd_ret=%d\n", r, (int)cmd.ret);
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_QUERY;
    cmd.scen = MEDIA_SMI_BWC_SCEN_ICFP;
    cmd.camera_mode = MEDIA_MMDVFS_CAMERA_MODE_FLAG_DEFAULT;
    r = ioctl(sfd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd);
    printf("smi mmdvfs_query_high ret=%d cmd_ret=%d\n", r, (int)cmd.ret);
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_QUERY;
    cmd.scen = MEDIA_SMI_BWC_SCEN_NORMAL;
    cmd.camera_mode = MEDIA_MMDVFS_CAMERA_MODE_FLAG_DEFAULT;
    r = ioctl(sfd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd);
    printf("smi mmdvfs_query_low ret=%d cmd_ret=%d\n", r, (int)cmd.ret);
    memset(&cmd, 0, sizeof(cmd));
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_SET;
    cmd.scen = MEDIA_MMDVFS_SCEN_COUNT;
    cmd.camera_mode = MEDIA_MMDVFS_CAMERA_MODE_FLAG_DEFAULT;
    r = ioctl(sfd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd);
    printf("smi mmdvfs_set_bad ret=%d cmd_ret=%d\n", r, (int)cmd.ret);
    memset(&cmd, 0, sizeof(cmd));
#ifdef MEDIA_MMDVFS_D2_MODEL
    /* No MMSYS_SET on this kernel: an unknown type is a BUG(). The scenario
     * concurrency path instead: leaving ICFP keeps the step high through the
     * camera monitor (mmdvfs_mgr.c:359-366). */
    cfg.scenario = MEDIA_SMI_BWC_SCEN_ICFP;
    cfg.b_on_off = 0;
    r = ioctl(sfd, MEDIA_BWC_IOC_SMI_BWC_CONFIG, &cfg);
    printf("smi config_icfp_off ret=%d\n", r);
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_QUERY;
#else
    cmd.type = MEDIA_MMDVFS_CMD_TYPE_MMSYS_SET;
#endif
    cmd.scen = MEDIA_SMI_BWC_SCEN_NORMAL;
    cmd.ret = 0x77;
    r = ioctl(sfd, MEDIA_BWC_IOC_MMDVFS_CMD, &cmd);
#ifdef MEDIA_MMDVFS_D2_MODEL
    printf("smi mmdvfs_query_cam_mon ret=%d cmd_ret=%d\n", r, (int)cmd.ret);
#else
    printf("smi mmdvfs_mmsys ret=%d cmd_ret=0x%x\n", r, cmd.ret);
#endif
#endif
    errno = 0;
    r = ioctl(sfd, 0x40084f99, &info);
    printf("smi unknown ret=%d errno=%s\n", r, errname(errno));
    close(sfd);

    int dfd = open(MEDIA_BWC_DDR_TYPE_PATH, O_RDONLY);
    char buf[128];
    memset(buf, 0, sizeof(buf));
    ssize_t n = dfd >= 0 ? read(dfd, buf, sizeof(buf) - 1) : -1;
    if (dfd >= 0) close(dfd);
    if (n > 0 && buf[n - 1] == '\n') buf[n - 1] = 0;
    printf("ddr open=%s read=%s\n", dfd >= 0 ? "fd" : "fail", n > 0 ? buf : "fail");

    int efd = open(MEDIA_BWC_EMI_SCENARIO_PATH, O_WRONLY);
    const char* scen = "CON_SCE_NORMAL ON";
    r = efd >= 0 ? (int)write(efd, scen, strlen(scen)) : -1;
    if (efd >= 0) close(efd);
    printf("emi open=%s write=%d\n", efd >= 0 ? "fd" : "fail", r);

    char prop[92];
    memset(prop, 0, sizeof(prop));
    property_get(MEDIA_M4U_MAU_ENABLE_PROPERTY, prop, "0");
    printf("prop=%s\n", prop);
    return 0;
}
