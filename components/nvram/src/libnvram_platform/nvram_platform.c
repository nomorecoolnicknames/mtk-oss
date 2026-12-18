// SPDX-License-Identifier: Apache-2.0
/*
 * libnvram_platform: the platform layout numbers and log line the stock
 * library callback returns (SPEC.md).  layout_version and header_offset are
 * left as the caller passed them.  The three block numbers come from
 * nvram.conf with the platform defaults.
 */
#include "mtkoss_config.h"
#include "nvram.h"
#include "nvram_log.h"

int nvram_platform_callback(NVRAM_PLATFORM_T* platform) {
    struct mtkoss_config* cfg = mtkoss_config_load("nvram");
    NVRAM_LOGD("nvram_layout_callback will run!!!");
    platform->log_block =
            (int)mtkoss_config_int(cfg, "log_block", NVRAM_PLATFORM_DEFAULT_LOG_BLOCK);
    platform->resv_block =
            (int)mtkoss_config_int(cfg, "resv_block", NVRAM_PLATFORM_DEFAULT_RESV_BLOCK);
    platform->DM_block = (int)mtkoss_config_int(cfg, "dm_block", NVRAM_PLATFORM_DEFAULT_DM_BLOCK);
    mtkoss_config_free(cfg);
    return 0;
}
