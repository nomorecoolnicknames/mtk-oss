// SPDX-License-Identifier: Apache-2.0
/*
 * Open replacement for libm4u.so. The ABI (class methods, port constants and
 * ioctl protocol) is specified in SPEC.md part 1.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <android/log.h>
#include <cutils/properties.h>

#include "m4u.h"

#define LOG_TAG "M4U_L"

#ifdef MEDIA_M4U_EXPORT_PORT_CONSTANTS
extern "C" {
#define PORT(name, value) const int name = value
PORT(M4U_PORT_DISP_OVL0, MEDIA_M4U_PORT_DISP_OVL0);
PORT(M4U_PORT_DISP_RDMA0, MEDIA_M4U_PORT_DISP_RDMA0);
PORT(M4U_PORT_DISP_WDMA0, MEDIA_M4U_PORT_DISP_WDMA0);
PORT(M4U_PORT_DISP_RDMA1, MEDIA_M4U_PORT_DISP_RDMA1);
PORT(M4U_PORT_MDP_RDMA, MEDIA_M4U_PORT_MDP_RDMA);
PORT(M4U_PORT_MDP_WDMA, MEDIA_M4U_PORT_MDP_WDMA);
PORT(M4U_PORT_MDP_WROT, MEDIA_M4U_PORT_MDP_WROT);
PORT(M4U_PORT_HW_VDEC_MC_EXT, MEDIA_M4U_PORT_HW_VDEC_MC_EXT);
PORT(M4U_PORT_HW_VDEC_PP_EXT, MEDIA_M4U_PORT_HW_VDEC_PP_EXT);
PORT(M4U_PORT_HW_VDEC_AVC_MV_EXT, MEDIA_M4U_PORT_HW_VDEC_AVC_MV_EXT);
PORT(M4U_PORT_HW_VDEC_PRED_RD_EXT, MEDIA_M4U_PORT_HW_VDEC_PRED_RD_EXT);
PORT(M4U_PORT_HW_VDEC_PRED_WR_EXT, MEDIA_M4U_PORT_HW_VDEC_PRED_WR_EXT);
PORT(M4U_PORT_HW_VDEC_VLD_EXT, MEDIA_M4U_PORT_HW_VDEC_VLD_EXT);
PORT(M4U_PORT_HW_VDEC_PPWRAP_EXT, MEDIA_M4U_PORT_HW_VDEC_PPWRAP_EXT);
PORT(M4U_PORT_IMGO, MEDIA_M4U_PORT_IMGO);
PORT(M4U_PORT_RRZO, MEDIA_M4U_PORT_RRZO);
PORT(M4U_PORT_AAO, MEDIA_M4U_PORT_AAO);
PORT(M4U_PORT_LCSO, MEDIA_M4U_PORT_LCSO);
PORT(M4U_PORT_ESFKO, MEDIA_M4U_PORT_ESFKO);
PORT(M4U_PORT_IMGO_S, MEDIA_M4U_PORT_IMGO_S);
PORT(M4U_PORT_LSCI, MEDIA_M4U_PORT_LSCI);
PORT(M4U_PORT_LSCI_D, MEDIA_M4U_PORT_LSCI_D);
PORT(M4U_PORT_BPCI, MEDIA_M4U_PORT_BPCI);
PORT(M4U_PORT_BPCI_D, MEDIA_M4U_PORT_BPCI_D);
PORT(M4U_PORT_UFDI, MEDIA_M4U_PORT_UFDI);
PORT(M4U_PORT_IMGI, MEDIA_M4U_PORT_IMGI);
PORT(M4U_PORT_IMG2O, MEDIA_M4U_PORT_IMG2O);
PORT(M4U_PORT_IMG3O, MEDIA_M4U_PORT_IMG3O);
PORT(M4U_PORT_VIPI, MEDIA_M4U_PORT_VIPI);
PORT(M4U_PORT_VIP2I, MEDIA_M4U_PORT_VIP2I);
PORT(M4U_PORT_VIP3I, MEDIA_M4U_PORT_VIP3I);
PORT(M4U_PORT_LCEI, MEDIA_M4U_PORT_LCEI);
PORT(M4U_PORT_RB, MEDIA_M4U_PORT_RB);
PORT(M4U_PORT_RP, MEDIA_M4U_PORT_RP);
PORT(M4U_PORT_WR, MEDIA_M4U_PORT_WR);
PORT(M4U_PORT_VENC_RCPU, MEDIA_M4U_PORT_VENC_RCPU);
PORT(M4U_PORT_VENC_REC, MEDIA_M4U_PORT_VENC_REC);
PORT(M4U_PORT_VENC_BSDMA, MEDIA_M4U_PORT_VENC_BSDMA);
PORT(M4U_PORT_VENC_SV_COMV, MEDIA_M4U_PORT_VENC_SV_COMV);
PORT(M4U_PORT_VENC_RD_COMV, MEDIA_M4U_PORT_VENC_RD_COMV);
PORT(M4U_PORT_JPGENC_RDMA, MEDIA_M4U_PORT_JPGENC_RDMA);
PORT(M4U_PORT_JPGENC_BSDMA, MEDIA_M4U_PORT_JPGENC_BSDMA);
PORT(M4U_PORT_JPGDEC_WDMA, MEDIA_M4U_PORT_JPGDEC_WDMA);
PORT(M4U_PORT_JPGDEC_BSDMA, MEDIA_M4U_PORT_JPGDEC_BSDMA);
PORT(M4U_PORT_VENC_CUR_LUMA, MEDIA_M4U_PORT_VENC_CUR_LUMA);
PORT(M4U_PORT_VENC_CUR_CHROMA, MEDIA_M4U_PORT_VENC_CUR_CHROMA);
PORT(M4U_PORT_VENC_REF_LUMA, MEDIA_M4U_PORT_VENC_REF_LUMA);
PORT(M4U_PORT_VENC_REF_CHROMA, MEDIA_M4U_PORT_VENC_REF_CHROMA);
PORT(M4U_PORT_UNKNOWN, MEDIA_M4U_PORT_UNKNOWN);
PORT(M4U_PORT_VENC_MVQP, MEDIA_M4U_PORT_VENC_MVQP);
PORT(M4U_PORT_VENC_MC, MEDIA_M4U_PORT_VENC_MC);
PORT(M4U_PORT_VENC_CDMA_VDEC_CDMA, MEDIA_M4U_PORT_VENC_CDMA_VDEC_CDMA);
PORT(M4U_PORT_VENC_BSDMA_VDEC_POST0, MEDIA_M4U_PORT_VENC_BSDMA_VDEC_POST0);
PORT(M4U_PORT_VENC_REC_VDEC_WDMA, MEDIA_M4U_PORT_VENC_REC_VDEC_WDMA);
PORT(M4U_PORT_CAM_AAO, MEDIA_M4U_PORT_CAM_AAO);
PORT(M4U_PORT_CAM_ESFKO, MEDIA_M4U_PORT_CAM_ESFKO);
PORT(M4U_PORT_CAM_IMGI, MEDIA_M4U_PORT_CAM_IMGI);
PORT(M4U_PORT_DISP_OD_R, MEDIA_M4U_PORT_DISP_OD_R);
PORT(M4U_PORT_DISP_OD_W, MEDIA_M4U_PORT_DISP_OD_W);
PORT(M4U_PORT_DISP_FAKE, MEDIA_M4U_PORT_DISP_FAKE);
PORT(M4U_PORT_DISP_OVL1, MEDIA_M4U_PORT_DISP_OVL1);
#undef PORT
}
#endif /* MEDIA_M4U_EXPORT_PORT_CONSTANTS */

class MTKM4UDrv {
  public:
    MTKM4UDrv();
    ~MTKM4UDrv();

    int m4u_power_on(int m4u_id);
    int m4u_power_off(int m4u_id);
    int m4u_alloc_mva(int port, unsigned long va, unsigned int size, unsigned int prot,
                      unsigned int flags, unsigned int* p_mva);
    int m4u_query_mva(int port, unsigned int mva, unsigned int size, unsigned int* p_mva);
    int m4u_dealloc_mva(int port, unsigned long va, unsigned int size, unsigned int mva);
    int m4u_insert_wrapped_range(int port, int a, unsigned int start, unsigned int end);
    int m4u_insert_tlb_range(int port, unsigned int start, unsigned int end,
                             M4U_RANGE_PRIORITY_ENUM priority, unsigned int seq_id);
    int m4u_invalid_tlb_range(int port, unsigned int start, unsigned int end);
    int m4u_invalid_tlb_all(int port);
    int m4u_manual_insert_entry(int port, unsigned int mva, bool lock);
    int m4u_config_port(M4U_PORT_STRUCT* port);
    int m4u_port_array_init(struct m4u_port_array* array);
    int m4u_port_array_add(struct m4u_port_array* array, int port, int virt, int sec);
    int m4u_config_port_array(struct m4u_port_array* array);
    int m4u_config_mau(int port, unsigned int mva, unsigned int size, bool write, bool enable,
                       bool force);
    int m4u_enable_tf(int port, bool enable);
    int m4u_config_port_rotator(M4U_PORT_ROTATOR* port);
    int m4u_reset_mva_release_tlb(int port);
    int m4u_monitor_start(int port);
    int m4u_monitor_stop(int port);
    int m4u_dump_reg(int m4u_id);
    int m4u_dump_info(int m4u_id);
    int m4u_cache_sync(int port, M4U_CACHE_SYNC_ENUM sync, unsigned int mva, unsigned int size);
    int m4u_cache_sync(int port, M4U_CACHE_SYNC_ENUM sync, unsigned long va, unsigned int size,
                       unsigned int mva);
    int m4u_dump_pagetable(int port, unsigned long va, unsigned int size, unsigned int mva);
    int m4u_register_buffer(int port, unsigned int a, unsigned int b, int c, int d,
                            unsigned int* e);
    int m4u_cache_flush_all(int m4u_id);
#ifdef MEDIA_M4U_DMA_TYPE_FLUSH_BY_RANGE
    int m4u_cache_flush_by_range(int port, unsigned long va, unsigned int size, unsigned int mva);
#endif
    int m4u_dma_map_area(int port, M4U_DMA_DIR dir, unsigned long va, unsigned int size,
                         unsigned int mva);
    int m4u_dma_unmap_area(int port, M4U_DMA_DIR dir, unsigned long va, unsigned int size,
                           unsigned int mva);
    int m4u_enable_m4u_func(int m4u_id);
    int m4u_disable_m4u_func(int m4u_id);
    int m4u_print_m4u_enable_status();
    int m4u_check_m4u_en(int m4u_id);

  private:
    int m_fd;
    int ioctl_simple(unsigned long cmd, void* arg);
};

MTKM4UDrv::MTKM4UDrv() {
    m_fd = open(MEDIA_M4U_DEVICE, O_RDONLY);
    if (m_fd < 0) {
        int err = errno;
        m_fd = -1;
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                            "Open file failed mFileDescriptor=%d, error=%d :%s", m_fd, err,
                            strerror(err));
    }
}

MTKM4UDrv::~MTKM4UDrv() {
    int fd = m_fd;
    m_fd = -1;
    if (fd != -1) close(fd);
}

int MTKM4UDrv::ioctl_simple(unsigned long cmd, void* arg) {
    if (m_fd < 0) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "m4u ioctl 0x%lx failed, no /proc/m4u",
                            cmd);
        return -1;
    }
    if (ioctl(m_fd, cmd, arg) < 0) {
        int err = errno;
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, " ioctl 0x%lx fail! %d, %s", cmd, err,
                            strerror(err));
        return -1;
    }
    return 0;
}

int MTKM4UDrv::m4u_power_on(int m4u_id) {
    if (m_fd < 0) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "m4u_power_on failed \n");
        return -1;
    }
    if (ioctl(m_fd, MEDIA_M4U_T_POWER_ON, &m4u_id) < 0) {
        int err = errno;
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, " ioctl MTK_M4U_T_POWER_ON fail! %d, %s \n",
                            err, strerror(err));
        return -1;
    }
    return 0;
}

int MTKM4UDrv::m4u_power_off(int m4u_id) {
    if (m_fd < 0) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "m4u_power_off failed \n");
        return -1;
    }
    if (ioctl(m_fd, MEDIA_M4U_T_POWER_OFF, &m4u_id) < 0) {
        int err = errno;
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                            " ioctl MTK_M4U_T_POWER_OFF fail! %d, %s \n", err, strerror(err));
        return -1;
    }
    return 0;
}

int MTKM4UDrv::m4u_alloc_mva(int port, unsigned long va, unsigned int size, unsigned int prot,
                             unsigned int flags, unsigned int* p_mva) {
    if (m_fd < 0) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "m4u_alloc_mva failed fd=%d", m_fd);
        return -1;
    }
    M4U_MOUDLE_STRUCT module;
    memset(&module, 0, sizeof(module));
    module.port = port;
    module.BufAddr = va;
    module.BufSize = size;
    module.prot = prot;
    module.MVAStart = *p_mva;
    module.MVAEnd = 0;
    module.flags = flags;
    if (ioctl(m_fd, MEDIA_M4U_T_ALLOC_MVA, &module) < 0) {
        int err = errno;
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, " ioctl MTK_M4U_T_ALLOC_MVA fail! %d, %s",
                            err, strerror(err));
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                            "ioctl MTK_M4U_T_ALLOC_MVA fail:va = %lx,size=%x,port=%d", va, size,
                            port);
        *p_mva = 0;
        return -1;
    }
    *p_mva = module.MVAStart;
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG,
                        "ioctl MTK_M4U_T_ALLOC_MVA :va = 0x%lx,size = 0x%x,mva = 0x%x,port = %d",
                        va, size, *p_mva, port);
    return 0;
}

int MTKM4UDrv::m4u_query_mva(int port, unsigned int mva, unsigned int size, unsigned int* p_mva) {
    (void)port;
    (void)mva;
    (void)size;
    *p_mva = 0;
    return -1;
}

int MTKM4UDrv::m4u_dealloc_mva(int port, unsigned long va, unsigned int size, unsigned int mva) {
    if (m_fd < 0) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "m4u_dealloc_mva failed");
        return -1;
    }
    M4U_MOUDLE_STRUCT module;
    memset(&module, 0, sizeof(module));
    module.port = port;
    module.MVAStart = mva;
    if (ioctl(m_fd, MEDIA_M4U_T_DEALLOC_MVA, &module) < 0) {
        int err = errno;
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, " ioctl MTK_M4U_T_DEALLOC_MVA fail! %d, %s",
                            err, strerror(err));
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                            "ioctl MTK_M4U_T_DEALLOC_MVA fail:va = 0x%lx,size = 0x%x,mva = "
                            "0x%x,port = %d",
                            va, size, mva, port);
        return -1;
    }
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG,
                        "ioctl MTK_M4U_T_DEALLOC_MVA :va = 0x%lx,size =0x%x,mva = 0x%x, port=%d",
                        va, size, mva, port);
    return 0;
}

int MTKM4UDrv::m4u_config_port(M4U_PORT_STRUCT* port) {
    if (port == nullptr) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                            "m4u_config_port failed, input M4U_PORT_STRUCT* is null! \n");
        return -1;
    }
    if (m_fd < 0) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "m4u_config_port failed \n");
        return -1;
    }
    if (ioctl(m_fd, MEDIA_M4U_T_CONFIG_PORT, port) < 0) {
        int err = errno;
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                            " ioctl MTK_M4U_T_CONFIG_PORT fail! %d, %s \n", err, strerror(err));
        return -1;
    }
    return 0;
}

int MTKM4UDrv::m4u_port_array_init(struct m4u_port_array* array) {
    return (int)(uintptr_t)memset(array, 0, sizeof(*array));
}

int MTKM4UDrv::m4u_port_array_add(struct m4u_port_array* array, int port, int virt, int sec) {
    /* The bound is the port array length: MT6735 stock rejects port > 50
     * (array of 51), MT6757 stock rejects port >= 71 (array of 71,
     * stock libm4u.so 0x1640). */
    if (port >= MEDIA_M4U_PORT_ARRAY_LEN) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                            "error: port_array_add, port=%d, v(%d), s(%d)\n", port, virt, sec);
        return -1;
    }
    array->ports[port] = (unsigned char)(virt ? 3 : 1);
    if (sec) array->ports[port] |= 4;
    return 0;
}

int MTKM4UDrv::m4u_config_port_array(struct m4u_port_array* array) {
    return ioctl_simple(MEDIA_M4U_T_CONFIG_PORT_ARRAY, array);
}

int MTKM4UDrv::m4u_config_mau(int port, unsigned int mva, unsigned int size, bool write,
                              bool enable, bool force) {
    char value[PROP_VALUE_MAX];
    property_get(MEDIA_M4U_MAU_ENABLE_PROPERTY, value, "0");
    int enabled = atoi(value);
    __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "mtk.m4u.mau.enable: %d\n", enabled);
    if (enabled == 0) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "m4u_config_mau failed \n");
        return -1;
    }
    if (m_fd < 0) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "m4u_config_mau failed \n");
        return -1;
    }
    M4U_MAU_STRUCT mau;
    memset(&mau, 0, sizeof(mau));
    mau.port = port;
    mau.write = write;
    mau.mva = mva;
    mau.size = size;
    mau.enable = enable;
    mau.force = force;
    if (ioctl(m_fd, MEDIA_M4U_T_CONFIG_MAU, &mau) < 0) {
        int err = errno;
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                            " ioctl MTK_M4U_T_CONFIG_MAU fail! %d, %s \n", err, strerror(err));
        return -1;
    }
    return 0;
}

int MTKM4UDrv::m4u_enable_tf(int port, bool enable) {
    if (m_fd < 0) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "m4u_enable_tf failed \n");
        return -1;
    }
    M4U_TF_STRUCT tf;
    memset(&tf, 0, sizeof(tf));
    tf.port = port;
    tf.fgEnable = enable;
    if (ioctl(m_fd, MEDIA_M4U_T_CONFIG_TF, &tf) < 0) {
        int err = errno;
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                            " ioctl MTK_M4U_T_CONFIG_TF fail! %d, %s \n", err, strerror(err));
        return -1;
    }
    return 0;
}

int MTKM4UDrv::m4u_monitor_start(int port) {
    if (m_fd < 0) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "m4u_monitor_start failed \n");
        return -1;
    }
    if (ioctl(m_fd, MEDIA_M4U_T_MONITOR_START, &port) < 0) {
        int err = errno;
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                            " ioctl MTK_M4U_T_MONITOR_START fail! %d, %s \n", err, strerror(err));
        return -1;
    }
    return 0;
}

int MTKM4UDrv::m4u_monitor_stop(int port) {
    if (m_fd < 0) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "m4u_monitor_stop failed \n");
        return -1;
    }
    if (ioctl(m_fd, MEDIA_M4U_T_MONITOR_STOP, &port) < 0) {
        int err = errno;
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                            " ioctl MTK_M4U_T_MONITOR_STOP fail! %d, %s \n", err, strerror(err));
        return -1;
    }
    return 0;
}

int MTKM4UDrv::m4u_dump_info(int m4u_id) {
    if (m_fd < 0) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "m4u_dump_info failed \n");
        return -1;
    }
    if (ioctl(m_fd, MEDIA_M4U_T_DUMP_INFO, &m4u_id) < 0) {
        int err = errno;
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                            " ioctl MTK_M4U_T_DUMP_INFO fail! %d, %s \n", err, strerror(err));
        return -1;
    }
    return 0;
}

int MTKM4UDrv::m4u_cache_sync(int port, M4U_CACHE_SYNC_ENUM sync, unsigned int mva,
                              unsigned int size) {
    (void)port;
    (void)sync;
    (void)mva;
    (void)size;
    __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "error!! use old m4u_cache_sync interface!!\n");
    return -1;
}

int MTKM4UDrv::m4u_cache_sync(int port, M4U_CACHE_SYNC_ENUM sync, unsigned long va,
                              unsigned int size, unsigned int mva) {
    if (m_fd < 0) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "m4u_cache_sync failed \n");
        return -1;
    }
    M4U_CACHE_STRUCT cs;
    memset(&cs, 0, sizeof(cs));
    cs.port = port;
    cs.eCacheSync = sync;
    cs.va = va;
    cs.size = size;
    cs.mva = mva;
    if (ioctl(m_fd, MEDIA_M4U_T_CACHE_SYNC, &cs) < 0) {
        int err = errno;
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                            " ioctl MTK_M4U_T_CACHE_SYNC fail! %d, %s \n", err, strerror(err));
        return -1;
    }
    return 0;
}

int MTKM4UDrv::m4u_dump_pagetable(int port, unsigned long va, unsigned int size, unsigned int mva) {
    if (m_fd < 0) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "m4u_dump_pagetable failed \n");
        return -1;
    }
    M4U_MOUDLE_STRUCT module;
    memset(&module, 0, sizeof(module));
    module.port = port;
    module.BufAddr = va;
    module.BufSize = size;
    module.MVAStart = mva;
    if (ioctl(m_fd, MEDIA_M4U_T_DUMP_PAGETABLE, &module) < 0) {
        int err = errno;
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                            " ioctl MTK_M4U_T_DUMP_PAGETABLE fail! %d, %s \n", err, strerror(err));
        return -1;
    }
    return 0;
}

int MTKM4UDrv::m4u_cache_flush_all(int m4u_id) {
    (void)m4u_id;
    if (m_fd < 0) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "m4u_cache_flush_all failed \n");
        return -1;
    }
    if (ioctl(m_fd, MEDIA_M4U_T_CACHE_FLUSH_ALL, nullptr) < 0) {
        int err = errno;
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                            " ioctl MTK_M4U_T_CACHE_FLUSH_ALL fail! %d, %s \n", err, strerror(err));
        return -1;
    }
    return 0;
}

int MTKM4UDrv::m4u_dma_map_area(int port, M4U_DMA_DIR dir, unsigned long va, unsigned int size,
                                unsigned int mva) {
    if (m_fd < 0) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "m4u_dma_map_area failed \n");
        return -1;
    }
    M4U_DMA_STRUCT dma;
    memset(&dma, 0, sizeof(dma));
    dma.port = port;
    dma.eDMAType = M4U_DMA_MAP_AREA;
    dma.eDMADir = dir;
    dma.va = va;
    dma.size = size;
    dma.mva = mva;
    if (ioctl(m_fd, MEDIA_M4U_T_DMA_OP, &dma) < 0) {
        int err = errno;
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                            " ioctl MTK_M4U_T_DMA_MAP_AREA fail! %d, %s \n", err, strerror(err));
        return -1;
    }
    return 0;
}

int MTKM4UDrv::m4u_dma_unmap_area(int port, M4U_DMA_DIR dir, unsigned long va, unsigned int size,
                                  unsigned int mva) {
    if (m_fd < 0) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "m4u_dma_map_area failed \n");
        return -1;
    }
    M4U_DMA_STRUCT dma;
    memset(&dma, 0, sizeof(dma));
    dma.port = port;
    dma.eDMAType = M4U_DMA_UNMAP_AREA;
    dma.eDMADir = dir;
    dma.va = va;
    dma.size = size;
    dma.mva = mva;
    if (ioctl(m_fd, MEDIA_M4U_T_DMA_OP, &dma) < 0) {
        int err = errno;
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                            " ioctl MTK_M4U_T_DMA_UNMAP_AREA fail! %d, %s \n", err, strerror(err));
        return -1;
    }
    return 0;
}

#ifdef MEDIA_M4U_DMA_TYPE_FLUSH_BY_RANGE
/* MT6757 stock (libm4u.so 0x1bec): issues MTK_M4U_T_DMA_OP with
 * eDMAType = M4U_DMA_FLUSH_BY_RANGE. The stock library leaves eDMADir
 * uninitialized; the kernel ignores the direction for this operation
 * (m4u.c:1239-1240, m4u_dma_cache_flush_range), so this replacement sets
 * it to 0 deterministically. */
int MTKM4UDrv::m4u_cache_flush_by_range(int port, unsigned long va, unsigned int size,
                                        unsigned int mva) {
    if (m_fd < 0) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "m4u_cache_flush_by_range failed \n");
        return -1;
    }
    M4U_DMA_STRUCT dma;
    memset(&dma, 0, sizeof(dma));
    dma.port = port;
    dma.eDMAType = M4U_DMA_FLUSH_BY_RANGE;
    dma.va = va;
    dma.size = size;
    dma.mva = mva;
    if (ioctl(m_fd, MEDIA_M4U_T_DMA_OP, &dma) < 0) {
        int err = errno;
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                            " ioctl MTK_M4U_T_DMA_OP fail! %d, %s \n", err, strerror(err));
        return -1;
    }
    return 0;
}
#endif /* MEDIA_M4U_DMA_TYPE_FLUSH_BY_RANGE */

/* The remaining methods have one no-op body in the stock library (SPEC.md part 1). */
int MTKM4UDrv::m4u_insert_wrapped_range(int, int, unsigned int, unsigned int) {
    return 0;
}
int MTKM4UDrv::m4u_insert_tlb_range(int, unsigned int, unsigned int, M4U_RANGE_PRIORITY_ENUM,
                                    unsigned int) {
    return 0;
}
int MTKM4UDrv::m4u_invalid_tlb_range(int, unsigned int, unsigned int) {
    return 0;
}
int MTKM4UDrv::m4u_invalid_tlb_all(int) {
    return 0;
}
int MTKM4UDrv::m4u_manual_insert_entry(int, unsigned int, bool) {
    return 0;
}
int MTKM4UDrv::m4u_config_port_rotator(M4U_PORT_ROTATOR*) {
    return 0;
}
int MTKM4UDrv::m4u_reset_mva_release_tlb(int) {
    return 0;
}
int MTKM4UDrv::m4u_dump_reg(int) {
    return 0;
}
int MTKM4UDrv::m4u_register_buffer(int, unsigned int, unsigned int, int, int, unsigned int*) {
    return 0;
}
int MTKM4UDrv::m4u_enable_m4u_func(int) {
    return 0;
}
int MTKM4UDrv::m4u_disable_m4u_func(int) {
    return 0;
}
int MTKM4UDrv::m4u_print_m4u_enable_status() {
    return 0;
}
int MTKM4UDrv::m4u_check_m4u_en(int) {
    return 0;
}
