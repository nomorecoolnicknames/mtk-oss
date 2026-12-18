// SPDX-License-Identifier: Apache-2.0
/*
 * Differential driver for libm4u.so: exercises every exported method and the
 * exported M4U_PORT_* constants. Stock and replacement run this driver under
 * the emulated /proc/m4u and their stdout and syscall traces are compared.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "m4u.h"

class MTKM4UDrv {
  public:
    MTKM4UDrv();
    ~MTKM4UDrv();
    int m4u_power_on(int);
    int m4u_power_off(int);
    int m4u_alloc_mva(int, unsigned long, unsigned int, unsigned int, unsigned int, unsigned int*);
    int m4u_query_mva(int, unsigned int, unsigned int, unsigned int*);
    int m4u_dealloc_mva(int, unsigned long, unsigned int, unsigned int);
    int m4u_insert_wrapped_range(int, int, unsigned int, unsigned int);
    int m4u_insert_tlb_range(int, unsigned int, unsigned int, M4U_RANGE_PRIORITY_ENUM,
                             unsigned int);
    int m4u_invalid_tlb_range(int, unsigned int, unsigned int);
    int m4u_invalid_tlb_all(int);
    int m4u_manual_insert_entry(int, unsigned int, bool);
    int m4u_config_port(M4U_PORT_STRUCT*);
    int m4u_port_array_init(struct m4u_port_array*);
    int m4u_port_array_add(struct m4u_port_array*, int, int, int);
    int m4u_config_port_array(struct m4u_port_array*);
    int m4u_config_mau(int, unsigned int, unsigned int, bool, bool, bool);
    int m4u_enable_tf(int, bool);
    int m4u_config_port_rotator(M4U_PORT_ROTATOR*);
    int m4u_reset_mva_release_tlb(int);
    int m4u_monitor_start(int);
    int m4u_monitor_stop(int);
    int m4u_dump_reg(int);
    int m4u_dump_info(int);
    int m4u_cache_sync(int, M4U_CACHE_SYNC_ENUM, unsigned int, unsigned int);
    int m4u_cache_sync(int, M4U_CACHE_SYNC_ENUM, unsigned long, unsigned int, unsigned int);
    int m4u_dump_pagetable(int, unsigned long, unsigned int, unsigned int);
    int m4u_register_buffer(int, unsigned int, unsigned int, int, int, unsigned int*);
    int m4u_cache_flush_all(int);
    int m4u_dma_map_area(int, M4U_DMA_DIR, unsigned long, unsigned int, unsigned int);
    int m4u_dma_unmap_area(int, M4U_DMA_DIR, unsigned long, unsigned int, unsigned int);
    int m4u_enable_m4u_func(int);
    int m4u_disable_m4u_func(int);
    int m4u_print_m4u_enable_status();
    int m4u_check_m4u_en(int);

  private:
    int m_fd;
};

static void por(const char* name, int r) {
    printf("%s -> %d\n", name, r);
}

static void show_ports(void) {
    const int* ports[] = {
            &M4U_PORT_DISP_OVL0,
            &M4U_PORT_DISP_RDMA0,
            &M4U_PORT_DISP_WDMA0,
            &M4U_PORT_DISP_RDMA1,
            &M4U_PORT_MDP_RDMA,
            &M4U_PORT_MDP_WDMA,
            &M4U_PORT_MDP_WROT,
            &M4U_PORT_HW_VDEC_MC_EXT,
            &M4U_PORT_HW_VDEC_PP_EXT,
            &M4U_PORT_HW_VDEC_AVC_MV_EXT,
            &M4U_PORT_HW_VDEC_PRED_RD_EXT,
            &M4U_PORT_HW_VDEC_PRED_WR_EXT,
            &M4U_PORT_HW_VDEC_VLD_EXT,
            &M4U_PORT_HW_VDEC_PPWRAP_EXT,
            &M4U_PORT_IMGO,
            &M4U_PORT_RRZO,
            &M4U_PORT_AAO,
            &M4U_PORT_LCSO,
            &M4U_PORT_ESFKO,
            &M4U_PORT_IMGO_S,
            &M4U_PORT_LSCI,
            &M4U_PORT_LSCI_D,
            &M4U_PORT_BPCI,
            &M4U_PORT_BPCI_D,
            &M4U_PORT_UFDI,
            &M4U_PORT_IMGI,
            &M4U_PORT_IMG2O,
            &M4U_PORT_IMG3O,
            &M4U_PORT_VIPI,
            &M4U_PORT_VIP2I,
            &M4U_PORT_VIP3I,
            &M4U_PORT_LCEI,
            &M4U_PORT_RB,
            &M4U_PORT_RP,
            &M4U_PORT_WR,
            &M4U_PORT_VENC_RCPU,
            &M4U_PORT_VENC_REC,
            &M4U_PORT_VENC_BSDMA,
            &M4U_PORT_VENC_SV_COMV,
            &M4U_PORT_VENC_RD_COMV,
            &M4U_PORT_JPGENC_RDMA,
            &M4U_PORT_JPGENC_BSDMA,
            &M4U_PORT_JPGDEC_WDMA,
            &M4U_PORT_JPGDEC_BSDMA,
            &M4U_PORT_VENC_CUR_LUMA,
            &M4U_PORT_VENC_CUR_CHROMA,
            &M4U_PORT_VENC_REF_LUMA,
            &M4U_PORT_VENC_REF_CHROMA,
            &M4U_PORT_UNKNOWN,
            &M4U_PORT_VENC_MVQP,
            &M4U_PORT_VENC_MC,
            &M4U_PORT_VENC_CDMA_VDEC_CDMA,
            &M4U_PORT_VENC_BSDMA_VDEC_POST0,
            &M4U_PORT_VENC_REC_VDEC_WDMA,
            &M4U_PORT_CAM_AAO,
            &M4U_PORT_CAM_ESFKO,
            &M4U_PORT_CAM_IMGI,
            &M4U_PORT_DISP_OD_R,
            &M4U_PORT_DISP_OD_W,
            &M4U_PORT_DISP_FAKE,
            &M4U_PORT_DISP_OVL1,
    };
    for (unsigned i = 0; i < sizeof(ports) / sizeof(ports[0]); i++)
        printf("port[%u]=%d\n", i, *ports[i]);
}

int main(int argc, char** argv) {
    const char* scen = argc > 1 ? argv[1] : "normal";
    MTKM4UDrv drv;

    if (!strcmp(scen, "normal")) show_ports();

    if (!strcmp(scen, "openfail")) {
        por("power_on", drv.m4u_power_on(0));
        unsigned int mva = 0x55;
        por("alloc", drv.m4u_alloc_mva(7, 0x1000, 0x1000, 3, 0, &mva));
        printf("alloc mva=0x%x\n", mva);
        por("dealloc", drv.m4u_dealloc_mva(7, 0x1000, 0x1000, 0x1234));
        M4U_PORT_STRUCT port = {0, 1, 2, 3, 4, 5};
        por("config_port", drv.m4u_config_port(&port));
        por("cache_sync_new",
            drv.m4u_cache_sync(0, M4U_CACHE_CLEAN_BY_RANGE, 0x1000, 0x100, 0x2000));
        por("dma_map", drv.m4u_dma_map_area(0, M4U_DMA_FROM_DEVICE, 0x1000, 0x100, 0x2000));
        por("dump_info", drv.m4u_dump_info(0));
        return 0;
    }

    por("power_on", drv.m4u_power_on(0));
    por("power_off", drv.m4u_power_off(1));
    por("dump_info", drv.m4u_dump_info(0));
    por("monitor_start", drv.m4u_monitor_start(7));
    por("monitor_stop", drv.m4u_monitor_stop(7));
    por("dump_reg", drv.m4u_dump_reg(0));
    por("check_en", drv.m4u_check_m4u_en(0));
    por("enable_func", drv.m4u_enable_m4u_func(1));
    por("disable_func", drv.m4u_disable_m4u_func(1));
    por("print_status", drv.m4u_print_m4u_enable_status());

    unsigned int mva = 0;
    por("alloc0", drv.m4u_alloc_mva(7, 0x12345000, 0x10000, 3, 0, &mva));
    printf("alloc0 mva=0x%x\n", mva);
    unsigned int mva2 = 0x80000000;
    por("alloc_fixed", drv.m4u_alloc_mva(25, 0x20000000, 0x2000, 1, 2, &mva2));
    printf("alloc_fixed mva=0x%x\n", mva2);
    unsigned int q = 0xdeadbeef;
    por("query", drv.m4u_query_mva(7, 0x1000, 0x100, &q));
    printf("query mva=0x%x\n", q);
    por("dealloc", drv.m4u_dealloc_mva(7, 0x12345000, 0x10000, mva));

    M4U_PORT_STRUCT port = {3, 1, 2, 3, 4, 5};
    por("config_port", drv.m4u_config_port(&port));
    por("config_port_null", drv.m4u_config_port(NULL));

    struct m4u_port_array arr;
    memset(&arr, 0xaa, sizeof(arr));
    int ilen = drv.m4u_port_array_init(&arr);
    printf("port_array_init matches_ptr=%d zeroed=%d\n",
           (unsigned int)ilen == (unsigned int)(uintptr_t)&arr, arr.ports[0] == 0 ? 1 : 0);
    por("arr_add1", drv.m4u_port_array_add(&arr, 3, 1, 0));
    por("arr_add2", drv.m4u_port_array_add(&arr, 4, 0, 1));
    por("arr_add3", drv.m4u_port_array_add(&arr, 5, 1, 1));
    por("arr_add_oob", drv.m4u_port_array_add(&arr, 51, 1, 1));
    printf("arr[3]=0x%x arr[4]=0x%x arr[5]=0x%x\n", arr.ports[3], arr.ports[4], arr.ports[5]);
    por("config_port_array", drv.m4u_config_port_array(&arr));

    setenv("EMU_PROP_MTK_M4U_MAU_ENABLE", "0", 1);
    por("config_mau_off", drv.m4u_config_mau(3, 0x4000, 0x100, 1, 1, 0));
    setenv("EMU_PROP_MTK_M4U_MAU_ENABLE", "1", 1);
    por("config_mau_on", drv.m4u_config_mau(3, 0x4000, 0x100, 1, 1, 0));
    por("enable_tf", drv.m4u_enable_tf(4, true));
    por("enable_tf_off", drv.m4u_enable_tf(4, false));

    por("cache_sync_old", drv.m4u_cache_sync(3, M4U_CACHE_CLEAN_BY_RANGE, 0x4000, 0x100));
    por("cache_sync_bad",
        drv.m4u_cache_sync(3, M4U_CACHE_FLUSH_BY_RANGE, 0x12345000, 0x1000, 0x10000000));
    por("cache_sync_new",
        drv.m4u_cache_sync(3, M4U_CACHE_FLUSH_BY_RANGE, 0x12345000, 0x10000, 0x10000000));
    por("cache_invalid_all",
        drv.m4u_cache_sync(3, M4U_CACHE_INVALID_ALL, 0x12345000, 0x10000, 0x10000000));
    por("cache_flush_all", drv.m4u_cache_flush_all(0));
    por("dma_map_bad", drv.m4u_dma_map_area(7, M4U_DMA_TO_DEVICE, 0x12345000, 0x1000, 0x10000000));
    por("dma_map", drv.m4u_dma_map_area(7, M4U_DMA_TO_DEVICE, 0x12345000, 0x10000, 0x10000000));
    por("dma_unmap", drv.m4u_dma_unmap_area(7, M4U_DMA_TO_DEVICE, 0x12345000, 0x10000, 0x10000000));
    por("dump_pagetable", drv.m4u_dump_pagetable(7, 0x12345000, 0x1000, 0x10000000));

    por("insert_wrapped", drv.m4u_insert_wrapped_range(7, 9, 0x1000, 0x2000));
    por("insert_tlb", drv.m4u_insert_tlb_range(7, 0x1000, 0x2000, RT_RANGE_HIGH_PRIORITY, 5));
    por("invalid_tlb_range", drv.m4u_invalid_tlb_range(7, 0x1000, 0x2000));
    por("invalid_tlb_all", drv.m4u_invalid_tlb_all(7));
    por("manual_insert", drv.m4u_manual_insert_entry(7, 0x1000, true));
    M4U_PORT_ROTATOR rot = {7};
    por("rotator", drv.m4u_config_port_rotator(&rot));
    por("reset_mva", drv.m4u_reset_mva_release_tlb(7));
    unsigned int reg = 0;
    por("register_buffer", drv.m4u_register_buffer(7, 1, 2, 3, 4, &reg));

    if (!strcmp(scen, "allocfail")) {
        unsigned int x = 0x77;
        por("alloc_fail", drv.m4u_alloc_mva(7, 0x1000, 0x1000, 3, 0, &x));
        printf("alloc_fail mva=0x%x\n", x);
    }
    if (!strcmp(scen, "deallocfail")) {
        por("dealloc_fail", drv.m4u_dealloc_mva(7, 0x1000, 0x1000, 0x10));
    }
    return 0;
}
