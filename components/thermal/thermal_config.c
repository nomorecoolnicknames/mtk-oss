// SPDX-License-Identifier: Apache-2.0
#include "thermal_config.h"

#include <stddef.h>

void thermal_config_load(struct thermal_config* out) {
    if (!out) return;
    out->cfg = mtkoss_config_load("thermal");
    out->wlan_iface =
            mtkoss_config_str(out->cfg, THERMAL_CONFIG_KEY_WLAN_IFACE, THERMAL_DEFAULT_WLAN_IFACE);
    out->ccemni_iface = mtkoss_config_str(out->cfg, THERMAL_CONFIG_KEY_CCEMNI_IFACE,
                                          THERMAL_DEFAULT_CCEMNI_IFACE);
    out->mdinfoex_thre = mtkoss_config_str(out->cfg, THERMAL_CONFIG_KEY_MDINFOEX_THRE,
                                           THERMAL_DEFAULT_MDINFOEX_THRE);
}

void thermal_config_free(struct thermal_config* cfg) {
    if (!cfg) return;
    mtkoss_config_free(cfg->cfg);
    cfg->cfg = NULL;
}
