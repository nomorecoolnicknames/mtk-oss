// SPDX-License-Identifier: Apache-2.0
/*
 * Identity records the binder agent must not write.  SPEC.md lists the LIDs
 * and why the stock agent's unrestricted writes are refused.
 */
#ifndef NVRAM_IDENTITY_H
#define NVRAM_IDENTITY_H

#include <string.h>

#define NVRAM_IDENTITY_LID_BT_ADDR 1
#define NVRAM_IDENTITY_LID_WIFI 53
#define NVRAM_IDENTITY_LID_PRODUCT_INFO 59

static inline int nvram_agent_is_identity_lid(int lid) {
    return lid == NVRAM_IDENTITY_LID_BT_ADDR || lid == NVRAM_IDENTITY_LID_WIFI ||
           lid == NVRAM_IDENTITY_LID_PRODUCT_INFO;
}

static inline int nvram_agent_is_identity_name(const char* name) {
    if (!name || !name[0]) return 0;
    if (strstr(name, "BT_Addr")) return 1;
    if (strstr(name, "PRODUCT_INFO")) return 1;
    if (strstr(name, "IMEI") || strstr(name, "Barcode")) return 1;
    if (strstr(name, "WIFI_CUSTOM")) return 0;
    if (strstr(name, "WIFI")) return 1;
    return 0;
}

#endif /* NVRAM_IDENTITY_H */
