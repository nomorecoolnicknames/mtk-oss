// SPDX-License-Identifier: Apache-2.0
/*
 * libcustom_nvram: feature switches, conversion hooks and the BT-radio default.
 * The record table and its defaults are generated from the stock library at
 * build time (SPEC.md).
 */
#include <cutils/properties.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvram_log.h"
#include "nvram_platform.h"
#include "nvram_records.h"

/* Per-chip 64-byte BT radio defaults generated from the stock library. */
struct bt_chip_default {
    int chip_id;
    const unsigned char* rec;
};
extern const struct bt_chip_default g_bt_chip_defaults[];
extern const int g_bt_chip_default_count;

/* The platform feature switches (nvram_emmc_support and friends) are
 * generated into records.c from the stock blob's own stubs: each stock
 * stub is a 4-byte "movs r0, #N; bx lr" and the measured N differs per
 * phone (the M5c returns 0 for nvram_evdo_support where the CT07 returns
 * 1), so they are data, not constants written here. */

/* BT_Addr conversion hook: version 0 to 1 copies 30 bytes and zeroes the
 * remaining 34 (SPEC.md). */
int BT_ConvertFunc(int oldid, int newid, char* src, char* dst) {
    if (src == NULL || dst == NULL) return 0;
    if (oldid != 0) return 0;
    if (newid != 1) return 0;

    memcpy(dst, src, 28);
    memcpy(dst + 28, src + 28, 2);
    memset(dst + 30, 0, 34);
    return 1;
}

/* MD_SBP conversion hook: version 0 to 1 copies two words and stamps the
 * version numbers; returns the new version or 0 (SPEC.md). */
int SBP_ConvertFunc(int oldid, int newid, char* src, char* dst) {
    if (src == NULL || dst == NULL) return 0;
    if (oldid != 0) return 0;
    if (newid != 1) return 0;

    int s0 = *(int*)(src + 0);
    int s1 = *(int*)(src + 4);
    NVRAM_LOGD("SBP_ConvertFunc curid:%d, newid:%d, src[0]:%d, src[1]:%d", oldid, newid, s0, s1);

    *(int*)(dst + 0x00) = s0;
    *(int*)(dst + 0x04) = s1;
    *(int*)(dst + 0x08) = oldid;
    *(int*)(dst + 0x0c) = newid;
    *(int*)(dst + 0x10) = oldid;
    *(int*)(dst + 0x14) = newid;
    NVRAM_LOGD("SBP_ConvertFunc data[%d]:%d, data[%d]:%d", 0, s0, 1, s1);
    return newid;
}

/* WIFI conversion hook, present in the M5c stock blob (WIFI_ConvertFunc
 * @0x1a08, 64 bytes) and absent from the CT07 one, whose WIFI table entry
 * has no conversion function.  It ignores oldid/newid: it copies the
 * 512-byte stock default record and then keeps the source's word at
 * offset 4 and halfword at offset 8 -- the MAC fields -- over it.
 * Evidence: ldr r0, [r2, #4]! / ldrh r2, [r2, #4] (src+4, src+8 after the
 * writeback), blx memcpy@plt with r2=0x200 and r1=&stWifiCfgDefault
 * (GLOB_DAT), str r1, [r0, #4] / strh r0, [r3, #8] on the way out. */
extern const unsigned char stWifiCfgDefault[];
int WIFI_ConvertFunc(int oldid, int newid, char* src, char* dst) {
    (void)oldid;
    (void)newid;
    if (src == NULL) return 0;
    if (dst == NULL) return 0;

    unsigned int w = *(unsigned int*)(src + 4);
    unsigned short h = *(unsigned short*)(src + 8);
    memcpy(dst, stWifiCfgDefault, 512);
    *(unsigned int*)(dst + 4) = w;
    *(unsigned short*)(dst + 8) = h;
    return 1;
}

/* Fill *dst with the 64-byte BT record for the combo chip named by
 * "persist.mtk.wcn.combo.chipid".  Retries ten times with a 500 ms sleep,
 * returning 1 on success and 0 otherwise (SPEC.md). */
int nvram_bt_default_value(void* dst) {
    char value[PROPERTY_VALUE_MAX];
    int retry = 0;
    unsigned int chip = 0;

    for (;;) {
        int len = property_get(NVRAM_PROP_COMBO_CHIPID, value, NULL);
        if (len > 0 && strcmp(value, "-1") != 0) {
            chip = (unsigned int)strtoul(value, NULL, 16);
            break;
        }
        if (++retry >= 10) {
            NVRAM_LOGD("Get combo chip id fails!");
            return 0;
        }
        usleep(500000);
    }
    NVRAM_LOGD("Combo chip id %x", chip);

    for (int i = 0; i < g_bt_chip_default_count; i++) {
        if ((unsigned int)g_bt_chip_defaults[i].chip_id == chip) {
            memcpy(dst, g_bt_chip_defaults[i].rec, 64);
            return 1;
        }
    }
    NVRAM_LOGD("Unknown combo chip id");
    return 0;
}
