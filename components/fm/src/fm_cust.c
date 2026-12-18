// SPDX-License-Identifier: Apache-2.0
/*
 * Open replacement for libfmcust.so: fills the 44-byte customer configuration
 * from the phone's run-time fm.conf and the stock binary's property table
 * (components/fm/SPEC.md section 3).
 */
#include "fm_cust.h"

#include <string.h>

#include "fm_defaults.h"
#include "fm_stock_generated.h"
#include "mtkoss_config.h"

extern int property_get(const char* key, char* value, const char* default_value);
extern int __android_log_print(int prio, const char* tag, const char* fmt, ...);

#define FMLIB_CUST_TAG "FMLIB_CUST"
#define FMLIB_LOG(prio, ...) __android_log_print(prio, FMLIB_CUST_TAG, __VA_ARGS__)

FM_STATIC_ASSERT(sizeof(struct CUST_cfg_ds) == 44, "CUST_cfg_ds layout");

static struct fm_fake_channel_t g_fake_desc = {
        FM_STOCK_FAKE_CHANNEL_COUNT,
        fm_stock_fake_channels,
};

void CUST_get_cfg(struct CUST_cfg_ds* cfg) {
    struct mtkoss_config* conf = mtkoss_config_load("fm");
    const char* prop_key = mtkoss_config_str(conf, "chipid_property", FM_DEFAULT_CHIPID_PROPERTY);
    char prop[92];
    size_t i;

    memset(prop, 0, sizeof(prop));
    cfg->chip = (int16_t)-1;

    if (property_get(prop_key, prop, NULL) > 0) {
        FMLIB_LOG(4, "WCN CHIP ID=%s", prop);
        for (i = 0; i < FM_STOCK_CHIP_TABLE_COUNT; i++) {
            if (strcmp(prop, fm_stock_chip_table[i].property_value) == 0) {
                cfg->chip = fm_stock_chip_table[i].chip;
                FMLIB_LOG(4, "detect %x chip", (unsigned)cfg->chip);
                break;
            }
        }
    }

    if (cfg->chip == (int16_t)-1) {
        FMLIB_LOG(4, "WCN CHIP ID fail!");
        cfg->chip = FM_DEFAULT_CHIP_ID;
    }

    cfg->band = (int32_t)mtkoss_config_int(conf, "band", FM_DEFAULT_BAND);
    cfg->low_band = (int32_t)mtkoss_config_int(conf, "low_band", FM_DEFAULT_LOW_BAND);
    cfg->high_band = (int32_t)mtkoss_config_int(conf, "high_band", FM_DEFAULT_HIGH_BAND);
    cfg->seek_space = (int32_t)mtkoss_config_int(conf, "seek_space", FM_DEFAULT_SEEK_SPACE);
    cfg->max_scan_num = (int32_t)mtkoss_config_int(conf, "max_scan_num", FM_DEFAULT_MAX_SCAN_NUM);
    cfg->seek_lev = (int32_t)mtkoss_config_int(conf, "seek_lev", FM_DEFAULT_SEEK_LEV);
    cfg->scan_sort = (int32_t)mtkoss_config_int(conf, "scan_sort", FM_DEFAULT_SCAN_SORT);
    cfg->short_ana_sup = mtkoss_config_bool(conf, "short_ana_sup", FM_DEFAULT_SHORT_ANA_SUP);
    cfg->rssi_th_l2 = (int32_t)mtkoss_config_int(conf, "rssi_th_l2", FM_DEFAULT_RSSI_TH_L2);
    cfg->fake_chan = &g_fake_desc;

    mtkoss_config_free(conf);
}
