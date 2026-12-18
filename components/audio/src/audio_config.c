// SPDX-License-Identifier: Apache-2.0
#include <errno.h>
#include <stddef.h>
#include <stdlib.h>

#include "audio_config.h"
#include "audio_defaults.h"
#include "mtkoss_config.h"

static uint32_t parse_uint32(const char* value, uint32_t def) {
    char* end;
    unsigned long n;

    if (!value || !*value) return def;
    errno = 0;
    n = strtoul(value, &end, 0);
    if (errno || end == value || *end != '\0') return def;
    return (uint32_t)n;
}

struct audio_hal_config* audio_hal_config_load(void) {
    struct audio_hal_config* c = calloc(1, sizeof(*c));
    const struct mtkoss_config* raw;

    if (!c) return NULL;
    raw = c->raw = mtkoss_config_load("audio");

    c->audio_device_xml =
            mtkoss_config_str(raw, "audio_device_xml", AUDIO_DEFAULT_XML_PATH);
    c->seq_headphone_output =
            mtkoss_config_str(raw, "seq_headphone_output", AUDIO_DEFAULT_SEQ_HEADPHONE_OUTPUT);
    c->seq_ext_speaker_output = mtkoss_config_str(raw, "seq_ext_speaker_output",
                                                  AUDIO_DEFAULT_SEQ_EXT_SPEAKER_OUTPUT);
    c->seq_receiver_output =
            mtkoss_config_str(raw, "seq_receiver_output", AUDIO_DEFAULT_SEQ_RECEIVER_OUTPUT);
    c->seq_builtin_mic =
            mtkoss_config_str(raw, "seq_builtin_mic", AUDIO_DEFAULT_SEQ_BUILTIN_MIC);
    c->seq_back_mic = mtkoss_config_str(raw, "seq_back_mic", AUDIO_DEFAULT_SEQ_BACK_MIC);
    c->seq_headset_mic =
            mtkoss_config_str(raw, "seq_headset_mic", AUDIO_DEFAULT_SEQ_HEADSET_MIC);
    c->seq_mic1_type_acc =
            mtkoss_config_str(raw, "seq_mic1_type_acc", AUDIO_DEFAULT_SEQ_MIC1_TYPE_ACC);
    c->seq_mic2_type_acc =
            mtkoss_config_str(raw, "seq_mic2_type_acc", AUDIO_DEFAULT_SEQ_MIC2_TYPE_ACC);
    c->seq_mic3_type_acc =
            mtkoss_config_str(raw, "seq_mic3_type_acc", AUDIO_DEFAULT_SEQ_MIC3_TYPE_ACC);
    c->seq_mic4_type_acc =
            mtkoss_config_str(raw, "seq_mic4_type_acc", AUDIO_DEFAULT_SEQ_MIC4_TYPE_ACC);

    c->supported_devices = parse_uint32(
            mtkoss_config_str(raw, "supported_devices", AUDIO_DEFAULT_SUPPORTED_DEVICES_STR),
            AUDIO_DEFAULT_SUPPORTED_DEVICES);
    c->vowcfg2 = (int)mtkoss_config_int(raw, "vowcfg2", AUDIO_DEFAULT_VOWCFG2_DATA);
    c->vowcfg3 = (int)mtkoss_config_int(raw, "vowcfg3", AUDIO_DEFAULT_VOWCFG3_DATA);
    c->vowcfg4 = (int)mtkoss_config_int(raw, "vowcfg4", AUDIO_DEFAULT_VOWCFG4_DATA);

    c->speech_enh_mask =
            mtkoss_config_str(raw, "speech_enh_mask", AUDIO_DEFAULT_SPEECH_ENH_MASK);
    c->speech_md_ul_gain =
            (int)mtkoss_config_int(raw, "speech_md_ul_gain", AUDIO_DEFAULT_SPEECH_MD_UL_GAIN);
    c->speech_hac_send_len =
            (int)mtkoss_config_int(raw, "speech_hac_send_len",
                                   AUDIO_DEFAULT_SPEECH_HAC_SEND_LEN);
    if (c->speech_hac_send_len < 0)
        c->speech_hac_send_len = AUDIO_DEFAULT_SPEECH_HAC_SEND_LEN;
    return c;
}

void audio_hal_config_free(struct audio_hal_config* cfg) {
    if (!cfg) return;
    mtkoss_config_free(cfg->raw);
    free(cfg);
}

const char* audio_hal_config_seq(const struct audio_hal_config* cfg, enum audio_seq seq) {
    if (!cfg) return NULL;
    switch (seq) {
        case AUDIO_SEQ_HEADPHONE_OUTPUT:
            return cfg->seq_headphone_output;
        case AUDIO_SEQ_EXT_SPEAKER_OUTPUT:
            return cfg->seq_ext_speaker_output;
        case AUDIO_SEQ_RECEIVER_OUTPUT:
            return cfg->seq_receiver_output;
        case AUDIO_SEQ_BUILTIN_MIC:
            return cfg->seq_builtin_mic;
        case AUDIO_SEQ_BACK_MIC:
            return cfg->seq_back_mic;
        case AUDIO_SEQ_HEADSET_MIC:
            return cfg->seq_headset_mic;
        case AUDIO_SEQ_MIC1_TYPE_ACC:
            return cfg->seq_mic1_type_acc;
        case AUDIO_SEQ_MIC2_TYPE_ACC:
            return cfg->seq_mic2_type_acc;
        case AUDIO_SEQ_MIC3_TYPE_ACC:
            return cfg->seq_mic3_type_acc;
        case AUDIO_SEQ_MIC4_TYPE_ACC:
            return cfg->seq_mic4_type_acc;
        case AUDIO_SEQ_NONE:
            return NULL;
    }
    return NULL;
}
