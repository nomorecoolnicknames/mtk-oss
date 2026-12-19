// SPDX-License-Identifier: Apache-2.0
/*
 * ISP device ABI of the MT6735/MT6737 family on the MediaTek 3.18 kernel, 32-bit userspace on an
 * arm64 kernel. Source: drivers/misc/mediatek/cameraisp/src/mt6735/camera_isp_D1.c (the D1 variant
 * is the one built: cameraisp/src/mt6735/Makefile:10-21) and inc/camera_isp_D1.h.
 *
 * The device is a register window, not a frame sink: the kernel maps the ISP register block and
 * runs buffers and interrupts, while the register *contents* come from userspace.
 */
#ifndef MTKOSS_CAMERA_ISP_H
#define MTKOSS_CAMERA_ISP_H

#include <stdint.h>

#define CAMERA_ISP_DEV "/dev/camera-isp" /* ISP_DEV_NAME, camera_isp_D1.c:115 */
#define CAMERA_ISP_MAGIC 'k'             /* ISP_MAGIC, inc/camera_isp_D1.h:30 */

/* ISP_CMD_ENUM order, inc/camera_isp_D1.h:849-887. */
#define CAMERA_ISP_CMD_RESET_CAM_P1 0
#define CAMERA_ISP_CMD_RESET_CAM_P2 1
#define CAMERA_ISP_CMD_RESET_CAMSV 2
#define CAMERA_ISP_CMD_RESET_CAMSV2 3
#define CAMERA_ISP_CMD_RESET_BUF 4
#define CAMERA_ISP_CMD_READ_REG 5
#define CAMERA_ISP_CMD_WRITE_REG 6
#define CAMERA_ISP_CMD_HOLD_TIME 7
#define CAMERA_ISP_CMD_HOLD_REG 8
#define CAMERA_ISP_CMD_WAIT_IRQ 9
#define CAMERA_ISP_CMD_READ_IRQ 10
#define CAMERA_ISP_CMD_CLEAR_IRQ 11
#define CAMERA_ISP_CMD_DUMP_REG 12
#define CAMERA_ISP_CMD_SET_USER_PID 13
#define CAMERA_ISP_CMD_RT_BUF_CTRL 14
#define CAMERA_ISP_CMD_REF_CNT 15
#define CAMERA_ISP_CMD_DEBUG_FLAG 16
#define CAMERA_ISP_CMD_REGISTER_IRQ 17
#define CAMERA_ISP_CMD_UNREGISTER_IRQ 18
#define CAMERA_ISP_CMD_ED_QUEBUF_CTRL 19
#define CAMERA_ISP_CMD_UPDATE_REGSCEN 20
#define CAMERA_ISP_CMD_QUERY_REGSCEN 21
#define CAMERA_ISP_CMD_UPDATE_BURSTQNUM 22
#define CAMERA_ISP_CMD_QUERY_BURSTQNUM 23
#define CAMERA_ISP_CMD_DUMP_ISR_LOG 24
#define CAMERA_ISP_CMD_GET_CUR_SOF 25
#define CAMERA_ISP_CMD_GET_DMA_ERR 26
#define CAMERA_ISP_CMD_GET_INT_ERR 27
#define CAMERA_ISP_CMD_GET_DROP_FRAME 28
#define CAMERA_ISP_CMD_SET_FPS 29        /* only when T_STAMP_2_0 is defined; it is, :23 */
#define CAMERA_ISP_CMD_WAKELOCK_CTRL 30
#define CAMERA_ISP_CMD_REGISTER_IRQ_USER_KEY 31
#define CAMERA_ISP_CMD_MARK_IRQ_REQUEST 32
#define CAMERA_ISP_CMD_GET_MARK2QUERY_TIME 33
#define CAMERA_ISP_CMD_FLUSH_IRQ_REQUEST 34

/* Ioctl numbers as a 32-bit caller computes them (dir << 30 | size << 16 | 'k' << 8 | nr); the size
 * is sizeof() of the argument structure in the 32-bit process, which is what the compat layer
 * translates (camera_isp_D1.c:10623-10800, COMPAT_* macros at inc/camera_isp_D1.h:930-946). The
 * pointer-free commands are forwarded unchanged (:10930-10938). */
#define CAMERA_ISP_IOCTL_RESET_P1 0x00006b00u   /* _IO('k',0) */
#define CAMERA_ISP_IOCTL_RESET_P2 0x00006b01u   /* _IO('k',1) */
#define CAMERA_ISP_IOCTL_RESET_CAMSV 0x00006b02u
#define CAMERA_ISP_IOCTL_RESET_CAMSV2 0x00006b03u
#define CAMERA_ISP_IOCTL_RESET_BUF 0x00006b04u  /* _IO('k',4) */
#define CAMERA_ISP_IOCTL_READ_REG 0xc0086b05u   /* _IOWR('k',5), 8-byte struct */
#define CAMERA_ISP_IOCTL_WRITE_REG 0xc0086b06u  /* _IOWR('k',6), 8-byte struct */
#define CAMERA_ISP_IOCTL_HOLD_TIME 0x40046b07u  /* _IOW('k',7), enum */
#define CAMERA_ISP_IOCTL_HOLD_REG 0x40016b08u   /* _IOW('k',8), bool */
#define CAMERA_ISP_IOCTL_WAIT_IRQ 0x40546b09u   /* _IOW('k',9), 84-byte struct */
#define CAMERA_ISP_IOCTL_READ_IRQ 0x80086b0au   /* _IOR('k',10), 8-byte struct */
#define CAMERA_ISP_IOCTL_CLEAR_IRQ 0x400c6b0bu  /* _IOW('k',11), 12-byte struct */
#define CAMERA_ISP_IOCTL_DUMP_REG 0x00006b0cu   /* _IO('k',12) */
#define CAMERA_ISP_IOCTL_SET_USER_PID 0x40046b0du /* _IOW('k',13), unsigned int */
#define CAMERA_ISP_IOCTL_BUFFER_CTRL 0xc0146b0eu /* _IOWR('k',14), 20-byte struct */
#define CAMERA_ISP_IOCTL_REF_CNT 0xc00c6b0fu    /* _IOWR('k',15), 12-byte struct */
#define CAMERA_ISP_IOCTL_DEBUG_FLAG 0x40046b10u /* _IOW('k',16), unsigned char* */
#define CAMERA_ISP_IOCTL_REGISTER_IRQ 0x40546b11u /* _IOW('k',17), 84-byte struct */
#define CAMERA_ISP_IOCTL_UNREGISTER_IRQ 0x40546b12u
#define CAMERA_ISP_IOCTL_ED_QUEBUF_CTRL 0xc0186b13u /* _IOWR('k',19), 24-byte struct */
#define CAMERA_ISP_IOCTL_UPDATE_REGSCEN 0xc0046b14u
#define CAMERA_ISP_IOCTL_QUERY_REGSCEN 0x80046b15u
#define CAMERA_ISP_IOCTL_UPDATE_BURSTQNUM 0x40046b16u
#define CAMERA_ISP_IOCTL_QUERY_BURSTQNUM 0x80046b17u
#define CAMERA_ISP_IOCTL_DUMP_ISR_LOG 0x00006b18u
#define CAMERA_ISP_IOCTL_GET_CUR_SOF 0x80046b19u
#define CAMERA_ISP_IOCTL_GET_DMA_ERR 0xc0046b1au
#define CAMERA_ISP_IOCTL_GET_INT_ERR 0x80046b1bu
#define CAMERA_ISP_IOCTL_GET_DROP_FRAME 0xc0046b1cu
#define CAMERA_ISP_IOCTL_SET_FPS 0x40046b1du
#define CAMERA_ISP_IOCTL_WAKELOCK 0xc0046b1eu
#define CAMERA_ISP_IOCTL_REGISTER_IRQ_KEY 0x80086b1fu /* _IOR('k',31), 8-byte struct */
#define CAMERA_ISP_IOCTL_MARK_IRQ 0xc0546b20u
#define CAMERA_ISP_IOCTL_MARK2QUERY 0xc0546b21u
#define CAMERA_ISP_IOCTL_FLUSH_IRQ 0x40546b22u

/* The register windows a client maps on /dev/camera-isp. ISP_mmap (camera_isp_D1.c:11261) reads the
 * mapping offset as a *physical address* and admits only the values below, each with its own length
 * limit (:11278-11328, constants at :120-136); anything else is -EAGAIN (:11325-11327). The mapping
 * is forced uncached (:11273). The first window starts at IMGSYS_BASE_ADDR and the ISP block sits
 * 0x4000 into it (ISP_ADDR = IMGSYS_BASE + 0x4000, :225), which is why the kernel's own register
 * definitions read ISP_ADDR + n and a client's register file reads window + 0x4000 + n. */
#define CAMERA_ISP_MMAP_REGS_OFFSET 0x15000000u /* IMGSYS_BASE_ADDR, :121 */
#define CAMERA_ISP_MMAP_REGS_SIZE 0x10000u      /* ISP_REG_RANGE, :122 */
#define CAMERA_ISP_MMAP_SENINF_OFFSET 0x15008000u /* SENINF_BASE_ADDR, :124 */
#define CAMERA_ISP_MMAP_SENINF_SIZE 0x4000u       /* SENINF_REG_RANGE, :125 */
#define CAMERA_ISP_MMAP_PLL_OFFSET 0x10000000u    /* PLL_BASE_ADDR, :126 */
#define CAMERA_ISP_MMAP_PLL_SIZE 0x1000u          /* PLL_RANGE, :127 */
#define CAMERA_ISP_MMAP_MIPIRX_CONFIG_OFFSET 0x1500c000u /* MIPIRX_CONFIG_ADDR, :128 */
#define CAMERA_ISP_MMAP_MIPIRX_CONFIG_SIZE 0x1000u       /* MIPIRX_CONFIG_RANGE, :129 */
#define CAMERA_ISP_MMAP_MIPIRX_ANALOG_OFFSET 0x10215000u /* MIPIRX_ANALOG_ADDR, :130 */
#define CAMERA_ISP_MMAP_MIPIRX_ANALOG_SIZE 0x3000u       /* MIPIRX_ANALOG_RANGE, :131 */
#define CAMERA_ISP_MMAP_GPIO_OFFSET 0x10211000u          /* GPIO_BASE_ADDR, :132 */
#define CAMERA_ISP_MMAP_GPIO_SIZE 0x1000u                /* GPIO_RANGE, :133 */
/* The driver's own ring-buffer table, reached with pgoff == RT_BUF_TBL_NPAGES (16) and served by
 * mmap_kmem (:11229, :11267). It is a view of the kernel's own bookkeeping; no frame data crosses
 * it, and this component does not map it. */
#define CAMERA_ISP_MMAP_RTBUF_OFFSET 0x10000u
#define CAMERA_ISP_MMAP_RTBUF_SIZE 0x10000u /* ISP_RTBUF_REG_RANGE, :120 */

/* Register offsets inside the first window (base 0x15000000). Each is the kernel's ISP_REG_ADDR_*
 * plus 0x4000: the kernel adds ISP_ADDR (ISP:225) to offsets defined at camera_isp_D1.c:234-300.
 * Only the registers the *kernel* touches are here; the ISP pipeline registers a client programs to
 * make a frame come out are not defined anywhere in the kernel tree (SPEC.md §9). */
#define CAMERA_ISP_REG_EN1 0x4004u          /* ISP_REG_ADDR_EN1, :234 */
#define CAMERA_ISP_REG_CAM_SW_CTL 0x408cu   /* ISP_REG_ADDR_CAM_SW_CTL, :243 */
#define CAMERA_ISP_REG_IMGO_FBC 0x40f0u     /* ISP_REG_ADDR_IMGO_FBC, :244 */
#define CAMERA_ISP_REG_RRZO_FBC 0x40f4u     /* ISP_REG_ADDR_RRZO_FBC, :245 */
#define CAMERA_ISP_REG_TG_VF_CON 0x4414u    /* ISP_REG_ADDR_TG_VF_CON, :248 */
#define CAMERA_ISP_REG_TG_INTER_ST 0x444cu  /* ISP_REG_ADDR_TG_INTER_ST, :249 */
#define CAMERA_ISP_REG_TG2_VF_CON 0x6414u   /* ISP_REG_ADDR_TG2_VF_CON, :250 */
#define CAMERA_ISP_REG_IMGO_BASE 0x7300u    /* ISP_REG_ADDR_IMGO_BASE_ADDR, :252 */
#define CAMERA_ISP_REG_RRZO_BASE 0x7320u    /* ISP_REG_ADDR_RRZO_BASE_ADDR, :253 */
#define CAMERA_ISP_REG_SENINF1_INT 0x8128u  /* ISP_REG_ADDR_SENINF1_INT, :257 */
#define CAMERA_ISP_REG_CAMSV_FMT_SEL 0x9004u /* ISP_REG_ADDR_CAMSV_FMT_SEL, :261 */
#define CAMERA_ISP_REG_CAMSV_INT 0x900cu     /* ISP_REG_ADDR_CAMSV_INT, :262 */
#define CAMERA_ISP_REG_CAMSV_SW_CTL 0x9010u  /* ISP_REG_ADDR_CAMSV_SW_CTL, :263 */
#define CAMERA_ISP_REG_IMGO_SV_BASE 0x9208u  /* ISP_REG_ADDR_IMGO_SV_BASE_ADDR, :270 */
#define CAMERA_ISP_REG_IMGO_SV_XSIZE 0x9210u /* ISP_REG_ADDR_IMGO_SV_XSIZE, :271 */
#define CAMERA_ISP_REG_IMGO_SV_YSIZE 0x9214u /* ISP_REG_ADDR_IMGO_SV_YSIZE, :272 */
#define CAMERA_ISP_REG_IMGO_SV_STRIDE 0x9218u /* ISP_REG_ADDR_IMGO_SV_STRIDE, :273 */
#define CAMERA_ISP_REG_CAMSV_TG_VF_CON 0x9414u /* ISP_REG_ADDR_CAMSV_TG_VF_CON, :282 */
#define CAMERA_ISP_REG_TG_GRAB_W 0x4418u     /* TG_REG_ADDR_GRAB_W, :278 */
#define CAMERA_ISP_REG_TG_GRAB_H 0x441cu     /* TG_REG_ADDR_GRAB_H, :280 */

/* The bits of those registers that the kernel itself reads or writes, which tells a client what it
 * must leave alone and what it must set. */
#define CAMERA_ISP_TG_VF_EN (1u << 0)      /* "view finder running", tested at :4739-4744 */
#define CAMERA_ISP_SW_RST_P1_MASK (0x7u << 8) /* ISP_REG_SW_CTL_SW_RST_P1_MASK, inc:*, used :3277 */
#define CAMERA_ISP_IMGO_FBC_RCNT_INC (1u << 14) /* cleared by the kernel at :4238-4244 */

/* ISP_WAIT_IRQ_STRUCT, 84 bytes (inc/camera_isp_D1.h:412-426). The 32-bit process and the kernel
 * agree on this layout: no 8-byte member, so nothing is padded differently. */
struct camera_isp_wait_irq {
    int32_t clear;        /* +0,  ISP_IRQ_CLEAR_ENUM */
    uint32_t type;        /* +4,  ISP_IRQ_TYPE_ENUM, v1 only */
    uint32_t status;      /* +8,  OR of the bits to wait for, v1 only */
    int32_t user_number;  /* +12, ISP_IRQ_USER_ENUM, v1 only; 0 selects the v3 path (:9961-9988) */
    uint32_t timeout;     /* +16, milliseconds (:8106) */
    uint32_t user_name;   /* +20, char*: logging only */
    uint32_t tstamp;      /* +24, irq_TStamp out */
    uint32_t dump_reg;    /* +28, dump the ISP registers on timeout */
    struct {              /* +32, ISP_IRQ_USER_STRUCT, v3 only */
        int32_t type;     /* ISP_IRQ_TYPE_ENUM */
        uint32_t status;
        int32_t user_key; /* from CAMERA_ISP_IOCTL_REGISTER_IRQ_KEY */
    } user;
    struct {              /* +44, ISP_IRQ_TIME_STRUCT, out */
        uint32_t last_sig_s, last_sig_us;
        uint32_t mark2wait_s, mark2wait_us;
        uint32_t last2get_s, last2get_us;
        int32_t passed_by;
    } time;
    struct {              /* +72, ISP_EIS_META_STRUCT, out */
        uint32_t last_sof2p1done_s, last_sof2p1done_us;
    } eis;
    int32_t spec_user;    /* +80, ISP_IRQ_WAITIRQ_SPEUSER_ENUM */
};

/* ISP_IRQ_TYPE_ENUM, inc/camera_isp_D1.h:353-371. Only the pass-1 entry is used here; the D (dual)
 * and CAMSV entries exist for the second TG and the video path. */
#define CAMERA_ISP_IRQ_TYPE_P1_ST 0
#define CAMERA_ISP_IRQ_TYPE_P1_ST2 1
#define CAMERA_ISP_IRQ_TYPE_P1_ST_D 2
#define CAMERA_ISP_IRQ_TYPE_P1_ST2_D 3
#define CAMERA_ISP_IRQ_TYPE_P2_ST 4
#define CAMERA_ISP_IRQ_TYPE_STATUSX 5
#define CAMERA_ISP_IRQ_TYPE_CAMSV 12

/* Pass-1 interrupt status bits, inc/camera_isp_D1.h:35-64, read from INT_P1_ST (ISP_ADDR+0x4C). */
#define CAMERA_ISP_IRQ_P1_SOF1 (1u << 12)      /* ISP_IRQ_P1_STATUS_SOF1_INT_ST, :47 */
#define CAMERA_ISP_IRQ_P1_PASS1_DONE (1u << 10) /* ISP_IRQ_P1_STATUS_PASS1_DON_ST, :45 */

/* ISP_IRQ_CLEAR_ENUM, inc/camera_isp_D1.h:346-351. CLEAR_STATUS returns without waiting (:8093). */
#define CAMERA_ISP_IRQ_CLEAR_NONE 0
#define CAMERA_ISP_IRQ_CLEAR_WAIT 1
#define CAMERA_ISP_IRQ_CLEAR_STATUS 2
#define CAMERA_ISP_IRQ_CLEAR_ALL 3

/* ISP_IRQ_USER_ENUM, inc/camera_isp_D1.h:374-383: the per-user status slot. Zero means "the
 * driver", and a zero also switches the ioctl to the v3 argument (:9961-9988), so a v1 client uses
 * a value of 1 or more. */
#define CAMERA_ISP_IRQ_USER_ISPDRV 0
#define CAMERA_ISP_IRQ_USER_MW 1
#define CAMERA_ISP_IRQ_USER_3A 2

/* ISP_REGISTER_USERKEY_STRUCT, 8 bytes (inc/camera_isp_D1.h:428-431). */
struct camera_isp_user_key {
    int32_t user_key;   /* in: -1 to allocate; out: the key */
    uint32_t user_name; /* char*: 31 characters at most, kept in a fixed table (:7749-7793) */
};

/* ISP_REG_IO_STRUCT, 8 bytes (inc/camera_isp_D1.h:456-459): a pointer to an array of
 * {u32 addr, u32 val} pairs and its count. 32-bit caller: pointers are 4 bytes. */
struct camera_isp_reg_io {
    uint32_t data;  /* ISP_REG_STRUCT*: {u32 Addr; u32 Val;} pairs */
    uint32_t count;
};

/* ISP_REF_CNT_CTRL_STRUCT, 12 bytes (inc/camera_isp_D1.h:666-670). The reference count is what
 * keeps the ISP clocked while several clients hold it; libcamdrv increments it before any other
 * ISP command and decrements it at teardown. */
struct camera_isp_ref_cnt {
    int32_t ctrl;    /* ISP_REF_CNT_CTRL_ENUM, inc/camera_isp_D1.h:647-656 */
    int32_t id;      /* ISP_REF_CNT_ID_ENUM, inc/camera_isp_D1.h:657-665 */
    uint32_t value;  /* int* : count in/out */
};
#define CAMERA_ISP_REF_GET 0
#define CAMERA_ISP_REF_INC 1
#define CAMERA_ISP_REF_DEC 2
#define CAMERA_ISP_REF_DEC_RESET_ALL 3
#define CAMERA_ISP_REF_ID_IMEM 0
#define CAMERA_ISP_REF_ID_FUNC 1
#define CAMERA_ISP_REF_ID_GLOBAL_PIPE 2
#define CAMERA_ISP_REF_ID_P1_PIPE 3
#define CAMERA_ISP_REF_ID_P2_PIPE 4

/* ISP_RT_BUF_INFO_STRUCT, 136 bytes (inc/camera_isp_D1.h:554-569): one pass-1 DMA buffer.
 * base_vAddr is 8-byte aligned, which puts base_pAddr at 16. */
struct camera_isp_rt_buf_info {
    uint32_t mem_id;       /* +0 */
    uint32_t size;         /* +4 */
    uint64_t base_vaddr;   /* +8,  caller address */
    uint32_t base_paddr;   /* +16, M4U MVA */
    uint32_t timestamp_s;  /* +20 */
    uint32_t timestamp_us; /* +24 */
    uint32_t filled;       /* +28 */
    uint32_t process_raw;  /* +32, ISP_RAW_TYPE_ENUM */
    struct {               /* ISP_RT_IMAGE_INFO_STRUCT, +36, 13 words */
        uint32_t w, h, xsize, stride, fmt, pxl_id, wbn, ob, lsc, rpg, m_num_0, frm_cnt, bus_size;
    } image;
    struct {               /* ISP_RT_RRZ_INFO_STRUCT, +88, 6 words */
        uint32_t src_x, src_y, src_w, src_h, dst_w, dst_h;
    } rrz;
    struct {               /* ISP_RT_DMAO_CROPPING_STRUCT, +112, 4 words */
        uint32_t x, y, w, h;
    } crop;
    uint32_t dequeued;     /* +128 */
    int32_t buf_idx;       /* +132 */
};

/* ISP_DEQUE_BUF_INFO_STRUCT, 152 bytes with the padding an 8-byte-aligned member forces
 * (inc/camera_isp_D1.h:571-578): the dequeue answer is written here, not into the enqueue
 * structure.
 * P1_DEQUE_CNT is 1 (:480), so exactly one buffer comes back per call. */
struct camera_isp_deque_buf {
    uint32_t count;
    uint32_t sof_cnt;
    uint32_t img_cnt;
    struct camera_isp_rt_buf_info data[1];
};

/* ISP_BUFFER_CTRL_STRUCT, 20 bytes (inc/camera_isp_D1.h:634-642). data_ptr points at an array of
 * camera_isp_rt_buf_info for the enqueue direction, and to the kernel's copy of it for the
 * dequeue direction. */
struct camera_isp_buffer_ctrl {
    uint32_t ctrl;        /* ISP_RT_BUF_CTRL_ENUM */
    uint32_t buf_id;      /* _isp_dma_enum_ */
    uint32_t data;        /* camera_isp_rt_buf_info* */
    uint32_t ex_data;     /* exchanged buffer, same type */
    uint32_t extend;      /* unsigned char* */
};
#define CAMERA_ISP_BUF_ENQUE 0 /* ISP_RT_BUF_CTRL_ENUM, inc/camera_isp_D1.h:591-608 */
#define CAMERA_ISP_BUF_EXCHANGE_ENQUE 1
#define CAMERA_ISP_BUF_DEQUE 2
#define CAMERA_ISP_BUF_IS_RDY 3
/* Activates DMA ports: pExtend points at one byte per _isp_dma_enum_, and only an activated port
 * accepts buffers (camera_isp_D1.c:6094-6135 sets ring_buf[n].active, :5292-5306 rejects the rest).
 * The enqueue path lets this control through even for a port that is not one of the four pass-1
 * ports (:4714-4718). */
#define CAMERA_ISP_BUF_DMA_EN 4
#define CAMERA_ISP_BUF_GET_SIZE 5
#define CAMERA_ISP_BUF_CLEAR 6
#define CAMERA_ISP_BUF_CUR_STATUS 7

/* _isp_dma_enum_, inc/camera_isp_D1.h:496-521: the ISP DMA port an operation applies to. */
#define CAMERA_ISP_DMA_IMGO 4
#define CAMERA_ISP_DMA_UFDI 5
#define CAMERA_ISP_DMA_LCEI 6
#define CAMERA_ISP_DMA_UFEO 7
#define CAMERA_ISP_DMA_RRZO 8
#define CAMERA_ISP_DMA_IMGO_D 9
#define CAMERA_ISP_DMA_RRZO_D 10
#define CAMERA_ISP_DMA_IMG2O 11
#define CAMERA_ISP_DMA_IMG3O 12
#define CAMERA_ISP_DMA_CAMSV_IMGO 15
#define CAMERA_ISP_DMA_CAMSV2_IMGO 16
#define CAMERA_ISP_DMA_WROT 19
#define CAMERA_ISP_DMA_WDMA 20

/* _isp_dma_enum_ ends at _rt_dma_max_ = 22 (inc/camera_isp_D1.h:496-521); the kernel copies one
 * activation byte per entry for CAMERA_ISP_BUF_DMA_EN (:6102-6108). */
#define CAMERA_ISP_DMA_MAX 22

/* M4U port ids the camera path configures, from the family's port enum
 * (drivers/misc/mediatek/m4u/mt6735/mt6735/m4u_port.h:8-62). Ports 0..6 are display and MDP. */
#define CAMERA_M4U_PORT_MDP_RDMA 4
#define CAMERA_M4U_PORT_MDP_WDMA 5
#define CAMERA_M4U_PORT_MDP_WROT 6
#define CAMERA_M4U_PORT_IMGO 14
#define CAMERA_M4U_PORT_RRZO 15
#define CAMERA_M4U_PORT_AAO 16
#define CAMERA_M4U_PORT_LCSO 17
#define CAMERA_M4U_PORT_ESFKO 18
#define CAMERA_M4U_PORT_IMGO_S 19
#define CAMERA_M4U_PORT_LSCI 20
#define CAMERA_M4U_PORT_LSCI_D 21
#define CAMERA_M4U_PORT_BPCI 22
#define CAMERA_M4U_PORT_BPCI_D 23
#define CAMERA_M4U_PORT_UFDI 24
#define CAMERA_M4U_PORT_IMGI 25
#define CAMERA_M4U_PORT_IMG2O 26
#define CAMERA_M4U_PORT_IMG3O 27
#define CAMERA_M4U_PORT_VIPI 28
#define CAMERA_M4U_PORT_VIP2I 29
#define CAMERA_M4U_PORT_VIP3I 30
#define CAMERA_M4U_PORT_LCEI 31
#define CAMERA_M4U_PORT_RB 32
#define CAMERA_M4U_PORT_RP 33
#define CAMERA_M4U_PORT_WR 34
#define CAMERA_M4U_PORT_JPGENC_RDMA 39
#define CAMERA_M4U_PORT_JPGENC_BSDMA 40
#define CAMERA_M4U_PORT_JPGDEC_WDMA 41
#define CAMERA_M4U_PORT_JPGDEC_BSDMA 42

/* ION heap and flags the camera buffers need: the multimedia heap mask and the cached flag pair,
 * as libcamdrv requests them (MTK ION: ion/mtk/mtk_ion.h:21-24, flags from uapi/ion.h:59-63). */
#define CAMERA_ION_HEAP_MULTIMEDIA (1u << 10)
#define CAMERA_ION_FLAG_CACHED 1u
#define CAMERA_ION_FLAG_CACHED_NEEDS_SYNC 2u

#endif /* MTKOSS_CAMERA_ISP_H */
