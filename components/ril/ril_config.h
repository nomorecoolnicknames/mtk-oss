// SPDX-License-Identifier: Apache-2.0
/*
 * Run-time configuration of the RIL component.  Values that differ between
 * phones come from /vendor/etc/mtkoss/ril.conf through common/config; a
 * missing key keeps the platform default in platform/.../ril_defaults.h.
 * CONFIG.md lists every key.
 */
#ifndef MTKOSS_RIL_CONFIG_H
#define MTKOSS_RIL_CONFIG_H

struct ril_config {
    int channel_count;
    int radio_capability_rat;
    int radio_capability_rat_sim2;
    char logical_modem_uuid[64];
    char logical_modem_uuid_sim2[64];
};

void ril_config_load(struct ril_config* cfg);

#endif /* MTKOSS_RIL_CONFIG_H */
