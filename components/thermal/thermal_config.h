// SPDX-License-Identifier: Apache-2.0
#ifndef THERMAL_CONFIG_H
#define THERMAL_CONFIG_H

#include "mtkoss_config.h"
#include "thermal_kernel.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Configuration keys read from /vendor/etc/mtkoss/thermal.conf. */
#define THERMAL_CONFIG_KEY_WLAN_IFACE "wlan_iface"
#define THERMAL_CONFIG_KEY_CCEMNI_IFACE "ccemni_iface"
#define THERMAL_CONFIG_KEY_MDINFOEX_THRE "mdinfoex_thre"

struct thermal_config {
    struct mtkoss_config* cfg;
    const char* wlan_iface;
    const char* ccemni_iface;
    const char* mdinfoex_thre;
};

/* Loads "thermal" and fills the fields with the configured values or the
 * platform defaults from thermal_kernel.h. The strings live in cfg until
 * thermal_config_free(). */
void thermal_config_load(struct thermal_config* out);
void thermal_config_free(struct thermal_config* cfg);

#ifdef __cplusplus
}
#endif

#endif /* THERMAL_CONFIG_H */
