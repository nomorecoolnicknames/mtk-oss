// SPDX-License-Identifier: Apache-2.0
/*
 * Customer configuration ABI shared by libfmcust.so and libfmjni.so
 * (components/fm/SPEC.md sections 2.2 and 3.2).
 */
#ifndef MTKOSS_FM_CUST_H
#define MTKOSS_FM_CUST_H

#include <stdint.h>

struct fm_fake_channel {
    int freq;
    int rssi_th;
    int reserve;
};

struct fm_fake_channel_t {
    int size;
    struct fm_fake_channel* chan;
};

struct CUST_cfg_ds {
    int16_t chip;
    int32_t band;
    int32_t low_band;
    int32_t high_band;
    int32_t seek_space;
    int32_t max_scan_num;
    int32_t seek_lev;
    int32_t scan_sort;
    int32_t short_ana_sup;
    int32_t rssi_th_l2;
    struct fm_fake_channel_t* fake_chan;
};

void CUST_get_cfg(struct CUST_cfg_ds* cfg);

#endif /* MTKOSS_FM_CUST_H */
