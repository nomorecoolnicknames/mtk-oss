// SPDX-License-Identifier: Apache-2.0
/* Kernel ABI for the MTK MT6735/MT6737 connectivity drivers on the 4.9 kernel.
 *
 * Driver files cited (all under drivers/misc/mediatek/connectivity/):
 *   common/common_detect/wmt_detect.c, wmt_detect.h, sdio_detect.c
 *   common/common_detect/drv_init/common_drv_init.c
 *   common/conn_soc/linux/pri/wmt_dev.c, linux/pri/include/wmt_dev.h
 *   common/conn_soc/linux/pub/stp_chrdev_bt.c, wmt_chrdev_wifi.c
 *   common/conn_soc/core/include/wmt_lib.h, wmt_core.h, core/wmt_lib.c, core/wmt_core.c
 *   common/conn_soc/include/wmt_exp.h
 *   common/conn_soc/mt6735/include/mtk_wcn_consys_hw.h, mt6735/mtk_wcn_consys_hw.c,
 *   mt6735/wmt_plat_alps.c
 *   gps/gps.c, gps/stp_chrdev_gps.c
 *   thermal zone: drivers/misc/mediatek/thermal/common/thermal_zones/mtk_ts_wmt.c
 *
 * Note: the 4.9 tree's in-tree connectivity stack is itself a port of the
 * 3.18 driver (the 4.9 BSP's standalone connectivity repo is not linked),
 * see drivers/misc/mediatek/connectivity/Makefile:1-8. Values below were
 * nevertheless each re-verified against the 4.9 sources cited.
 */
#pragma once

#include "connectivity_detect.h"
#include "connectivity_framework.h"
#include "connectivity_stp.h"
#include "connectivity_wmt.h"
