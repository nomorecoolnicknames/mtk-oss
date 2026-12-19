// SPDX-License-Identifier: Apache-2.0

#include "ril_config.h"

#include <stdio.h>
#include <string.h>

#include "mtkoss_config.h"
#include "ril_defaults.h"

static int load_int(const struct mtkoss_config* c, const char* key, int def) {
    long v = mtkoss_config_int(c, key, def);

    return (v < 0 || v > 0x7fffffffL) ? def : (int)v;
}

void ril_config_load(struct ril_config* cfg) {
    struct mtkoss_config* c;
    const char* uuid;
    int channel_count;

    if (!cfg) return;
    memset(cfg, 0, sizeof(*cfg));
    c = mtkoss_config_load("ril");

    channel_count = load_int(c, "channel_count", RIL_DEFAULT_CHANNEL_COUNT);
    cfg->channel_count = channel_count > 0 ? channel_count : RIL_DEFAULT_CHANNEL_COUNT;
    cfg->radio_capability_rat =
            load_int(c, "radio_capability_rat", RIL_DEFAULT_RADIO_CAPABILITY_RAT);
    cfg->radio_capability_rat_sim2 =
            load_int(c, "radio_capability_rat_sim2", RIL_DEFAULT_RADIO_CAPABILITY_RAT_SIM2);
    uuid = mtkoss_config_str(c, "logical_modem_uuid", RIL_DEFAULT_LOGICAL_MODEM_UUID);
    if (!uuid || !uuid[0]) uuid = RIL_DEFAULT_LOGICAL_MODEM_UUID;
    snprintf(cfg->logical_modem_uuid, sizeof(cfg->logical_modem_uuid), "%s", uuid);
    uuid = mtkoss_config_str(c, "logical_modem_uuid_sim2", RIL_DEFAULT_LOGICAL_MODEM_UUID_SIM2);
    if (!uuid || !uuid[0]) uuid = RIL_DEFAULT_LOGICAL_MODEM_UUID_SIM2;
    snprintf(cfg->logical_modem_uuid_sim2, sizeof(cfg->logical_modem_uuid_sim2), "%s", uuid);

    mtkoss_config_free(c);
}
