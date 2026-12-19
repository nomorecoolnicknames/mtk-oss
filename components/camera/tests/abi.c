// SPDX-License-Identifier: Apache-2.0
/*
 * Prints every ABI fact the replacement relies on, so a test can compare the numbers with the
 * kernel headers and with the stock libraries' own constants. Nothing here touches a device: it
 * is a compile-time report plus one lookup in the generated stock tables.
 */
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "camera_isp.h"
#include "camera_sensor.h"
#include "camera_stock_ioctls.h"
#include "camera_stock_tg.h"
#include "camera_stock_list.h"
#include "sensor.h"

/* _IOC encoding of the kernel headers, for the report. */
#define IOC(dir, type, nr, size) \
    (((dir) << 30) | (((size) & 0x3FFF) << 16) | (((type) & 0xFF) << 8) | ((nr) & 0xFF))

static int contains(const unsigned int *set, size_t n, unsigned int value)
{
    for (size_t i = 0; i < n; i++)
        if (set[i] == value)
            return 1;
    return 0;
}

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static int has_tg_offset(unsigned int offset)
{
    for (size_t i = 0; i < COUNT(camera_stock_tg_registers); i++)
        if (camera_stock_tg_registers[i].offset == offset)
            return 1;
    return 0;
}

int main(void)
{
    printf("abi sensor=0x%08x,0x%08x,0x%08x,0x%08x,0x%08x,0x%08x,0x%08x,0x%08x\n",
           CAMERA_SENSOR_IOCTL_OPEN, CAMERA_SENSOR_IOCTL_GETINFO,
           CAMERA_SENSOR_IOCTL_GETRESOLUTION2, CAMERA_SENSOR_IOCTL_FEATURE,
           CAMERA_SENSOR_IOCTL_CONTROL, CAMERA_SENSOR_IOCTL_CLOSE,
           CAMERA_SENSOR_IOCTL_SET_DRIVER, CAMERA_SENSOR_IOCTL_GETINFO2);
    printf("abi sensor2=0x%08x,0x%08x,0x%08x,0x%08x,0x%08x,0x%08x\n",
           CAMERA_SENSOR_IOCTL_CHECK_ALIVE, CAMERA_SENSOR_IOCTL_SOCKET_POS,
           CAMERA_SENSOR_IOCTL_SET_I2CBUS, CAMERA_SENSOR_IOCTL_RELEASE_I2C,
           CAMERA_SENSOR_IOCTL_SHUTTER_DONE, CAMERA_SENSOR_IOCTL_SET_MCLK);
    printf("abi isp=0x%08x,0x%08x,0x%08x,0x%08x,0x%08x,0x%08x\n", CAMERA_ISP_IOCTL_RESET_P1,
           CAMERA_ISP_IOCTL_WRITE_REG, CAMERA_ISP_IOCTL_SET_USER_PID, CAMERA_ISP_IOCTL_REF_CNT,
           CAMERA_ISP_IOCTL_BUFFER_CTRL, CAMERA_ISP_IOCTL_WAKELOCK);
    printf("abi sizes sensor=%zu,%zu,%zu,%zu,%zu isp=%zu,%zu,%zu,%zu\n",
           sizeof(struct camera_sensor_feature), sizeof(struct camera_sensor_control),
           sizeof(struct camera_sensor_getinfo2), sizeof(struct camera_sensor_mclk),
           sizeof(struct camera_sensor_driver_index), sizeof(struct camera_isp_reg_io),
           sizeof(struct camera_isp_ref_cnt), sizeof(struct camera_isp_buffer_ctrl),
           sizeof(struct camera_isp_rt_buf_info));
    printf("abi offsets rt_buf=%zu,%zu,%zu,%zu,%zu,%zu,%zu\n",
           offsetof(struct camera_isp_rt_buf_info, mem_id),
           offsetof(struct camera_isp_rt_buf_info, size),
           offsetof(struct camera_isp_rt_buf_info, base_vaddr),
           offsetof(struct camera_isp_rt_buf_info, base_paddr),
           offsetof(struct camera_isp_rt_buf_info, image),
           offsetof(struct camera_isp_rt_buf_info, rrz),
           offsetof(struct camera_isp_rt_buf_info, buf_idx));
    printf("abi paths=%s %s\n", CAMERA_SENSOR_NODE_MAIN, CAMERA_ISP_DEV);

    /* The pass-1 pipe: the commands it sends, the structures it passes, and the register offsets it
     * programs. */
    printf("abi pipe=0x%08x,0x%08x,0x%08x,0x%08x,dma_en=%u\n", CAMERA_ISP_IOCTL_WAIT_IRQ,
           CAMERA_ISP_IOCTL_REGISTER_IRQ_KEY, CAMERA_ISP_IOCTL_BUFFER_CTRL,
           CAMERA_ISP_IOCTL_RESET_P1, (unsigned)CAMERA_ISP_BUF_DMA_EN);
    printf("abi sizes pipe=%zu,%zu,%zu,%zu\n", sizeof(struct camera_isp_wait_irq),
           sizeof(struct camera_isp_deque_buf), sizeof(struct camera_isp_user_key),
           sizeof(struct camera_isp_rt_buf_info));
    printf("abi offsets wait_irq=%zu,%zu,%zu,%zu,%zu,%zu\n",
           offsetof(struct camera_isp_wait_irq, user_number),
           offsetof(struct camera_isp_wait_irq, timeout),
           offsetof(struct camera_isp_wait_irq, user), offsetof(struct camera_isp_wait_irq, time),
           offsetof(struct camera_isp_wait_irq, eis),
           offsetof(struct camera_isp_wait_irq, spec_user));
    printf("abi regs tg=0x%04x,0x%04x,0x%04x,0x%04x imgo=0x%04x sw=0x%04x\n",
           CAMERA_ISP_REG_TG_VF_CON, CAMERA_ISP_REG_TG_GRAB_W, CAMERA_ISP_REG_TG_GRAB_H, 0x4410u,
           CAMERA_ISP_REG_IMGO_BASE, CAMERA_ISP_REG_CAM_SW_CTL);
    /* The window starts at 0x15000000 and the ISP block sits 0x4000 into it, so every offset the
     * kernel defines as ISP_ADDR + n appears here as n + 0x4000. */
    printf("abi regs isp_window=%d,%d,%d\n",
           CAMERA_ISP_REG_TG_VF_CON == 0x414u + 0x4000u,
           CAMERA_ISP_REG_CAM_SW_CTL == 0x8cu + 0x4000u,
           CAMERA_ISP_REG_IMGO_BASE == 0x3300u + 0x4000u);

    /* The encoding the platform header states must be the encoding the macros produce. */
    printf("encode check=%d,%d,%d\n",
           CAMERA_SENSOR_IOCTL_FEATURE == IOC(3, 'i', 15, 16),
           CAMERA_ISP_IOCTL_REF_CNT == IOC(3, 'k', 15, 12),
           CAMERA_ISP_IOCTL_SET_USER_PID == IOC(1, 'k', 13, 4));

    /* Every command the replacement sends has to exist in the stock library's code, otherwise the
     * phone's own binaries never send it either and the platform header is wrong. */
    printf("stock sensor ioctl present=%d,%d,%d,%d,%d\n",
           contains(camera_stock_ioctls_halsensor, COUNT(camera_stock_ioctls_halsensor),
                    CAMERA_SENSOR_IOCTL_FEATURE),
           contains(camera_stock_ioctls_halsensor, COUNT(camera_stock_ioctls_halsensor),
                    CAMERA_SENSOR_IOCTL_CONTROL),
           contains(camera_stock_ioctls_halsensor, COUNT(camera_stock_ioctls_halsensor),
                    CAMERA_SENSOR_IOCTL_SET_DRIVER),
           contains(camera_stock_ioctls_halsensor, COUNT(camera_stock_ioctls_halsensor),
                    CAMERA_SENSOR_IOCTL_GETINFO2),
           contains(camera_stock_ioctls_halsensor, COUNT(camera_stock_ioctls_halsensor),
                    CAMERA_SENSOR_IOCTL_CLOSE));
    printf("stock isp ioctl present=%d,%d,%d,%d\n",
           contains(camera_stock_ioctls_camdrv, COUNT(camera_stock_ioctls_camdrv),
                    CAMERA_ISP_IOCTL_REF_CNT),
           contains(camera_stock_ioctls_camdrv, COUNT(camera_stock_ioctls_camdrv),
                    CAMERA_ISP_IOCTL_BUFFER_CTRL),
           contains(camera_stock_ioctls_camdrv, COUNT(camera_stock_ioctls_camdrv),
                    CAMERA_ISP_IOCTL_WRITE_REG),
           /* The user-pid command is sent by the imageio driver layer, not by libcamdrv. */
           contains(camera_stock_ioctls_imageio, COUNT(camera_stock_ioctls_imageio),
                    CAMERA_ISP_IOCTL_SET_USER_PID));

    /* The TG registers the replacement programs have to be registers the stock sensor-interface
     * driver programs too: they are the only statement about what a mode needs. */
    printf("stock tg present=%d,%d,%d,%d,%d\n", has_tg_offset(0x4410u), has_tg_offset(0x4414u),
           has_tg_offset(CAMERA_ISP_REG_TG_GRAB_W), has_tg_offset(CAMERA_ISP_REG_TG_GRAB_H),
           has_tg_offset(0x4028u));
    printf("stock pipe ioctl present=%d,%d,%d,%d\n",
           contains(camera_stock_ioctls_camdrv, COUNT(camera_stock_ioctls_camdrv),
                    CAMERA_ISP_IOCTL_WAIT_IRQ),
           contains(camera_stock_ioctls_camdrv, COUNT(camera_stock_ioctls_camdrv),
                    CAMERA_ISP_IOCTL_REGISTER_IRQ_KEY),
           contains(camera_stock_ioctls_camdrv, COUNT(camera_stock_ioctls_camdrv),
                    CAMERA_ISP_IOCTL_BUFFER_CTRL),
           contains(camera_stock_ioctls_camdrv, COUNT(camera_stock_ioctls_camdrv),
                    CAMERA_ISP_IOCTL_RESET_P1));

    /* The sensor table of the phone's own customisation library, read by the extractor. */
    printf("stock sensors=%d\n", CAMERA_STOCK_SENSOR_COUNT);
    for (int i = 0; i < CAMERA_STOCK_SENSOR_COUNT; i++)
        printf("stock sensor %d=0x%04x %s\n", i, camera_stock_sensors[i].chip_id,
               camera_stock_sensors[i].drvname);
    return 0;
}
