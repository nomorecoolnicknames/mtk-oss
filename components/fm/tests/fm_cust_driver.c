// SPDX-License-Identifier: Apache-2.0
/*
 * Differential driver for libfmcust.so: calls CUST_get_cfg on the loaded
 * library and prints the fields it filled, without reading padding bytes.
 */
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "fm_cust.h"

typedef void (*cust_fn)(struct CUST_cfg_ds*);

int main(int argc, char** argv) {
    void* h;
    cust_fn fn;
    struct CUST_cfg_ds cfg;
    int i;

    if (argc < 2) {
        fprintf(stderr, "usage: %s <libfmcust.so>\n", argv[0]);
        return 2;
    }
    h = dlopen(argv[1], RTLD_NOW);
    if (!h) {
        printf("dlopen_failed=%s\n", dlerror());
        return 0;
    }
    *(void**)(&fn) = dlsym(h, "CUST_get_cfg");
    if (!fn) {
        printf("dlsym_failed=%s\n", dlerror());
        return 0;
    }
    memset(&cfg, 0xAA, sizeof(cfg));
    fn(&cfg);
    printf("chip=0x%04x band=%d low=%d high=%d space=%d max_scan=%d seek_lev=%d sort=%d "
           "short_ana=%d rssi_l2=%d\n",
           (unsigned)(uint16_t)cfg.chip, cfg.band, cfg.low_band, cfg.high_band, cfg.seek_space,
           cfg.max_scan_num, cfg.seek_lev, cfg.scan_sort, cfg.short_ana_sup, cfg.rssi_th_l2);
    if (!cfg.fake_chan) {
        printf("fake_chan=NULL\n");
    } else {
        printf("fake_size=%d\n", cfg.fake_chan->size);
        for (i = 0; i < cfg.fake_chan->size; i++) {
            printf("fake[%d]=%d,%d,%d\n", i, cfg.fake_chan->chan[i].freq,
                   cfg.fake_chan->chan[i].rssi_th, cfg.fake_chan->chan[i].reserve);
        }
    }
    return 0;
}
