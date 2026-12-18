// SPDX-License-Identifier: Apache-2.0
/*
 * Run-time configuration of the audio HAL.  Phone-dependent values are read
 * from /vendor/etc/mtkoss/audio.conf with common/config; a missing file or
 * key gives the platform defaults in platform/<family>-k3.18/audio_defaults.h.
 * components/audio/CONFIG.md documents every key.
 */
#ifndef MTKOSS_AUDIO_CONFIG_H
#define MTKOSS_AUDIO_CONFIG_H

#include <stdint.h>

struct mtkoss_config;

enum audio_seq {
    AUDIO_SEQ_NONE = 0,
    AUDIO_SEQ_HEADPHONE_OUTPUT,
    AUDIO_SEQ_EXT_SPEAKER_OUTPUT,
    AUDIO_SEQ_RECEIVER_OUTPUT,
    AUDIO_SEQ_BUILTIN_MIC,
    AUDIO_SEQ_BACK_MIC,
    AUDIO_SEQ_HEADSET_MIC,
    AUDIO_SEQ_MIC1_TYPE_ACC,
    AUDIO_SEQ_MIC2_TYPE_ACC,
    AUDIO_SEQ_MIC3_TYPE_ACC,
    AUDIO_SEQ_MIC4_TYPE_ACC,
};

struct audio_hal_config {
    struct mtkoss_config* raw;

    const char* audio_device_xml;
    const char* seq_headphone_output;
    const char* seq_ext_speaker_output;
    const char* seq_receiver_output;
    const char* seq_builtin_mic;
    const char* seq_back_mic;
    const char* seq_headset_mic;
    const char* seq_mic1_type_acc;
    const char* seq_mic2_type_acc;
    const char* seq_mic3_type_acc;
    const char* seq_mic4_type_acc;

    uint32_t supported_devices;
    int vowcfg2;
    int vowcfg3;
    int vowcfg4;

    const char* speech_enh_mask;
    int speech_md_ul_gain;
    int speech_hac_send_len;
};

struct audio_hal_config* audio_hal_config_load(void);
void audio_hal_config_free(struct audio_hal_config* cfg);
const char* audio_hal_config_seq(const struct audio_hal_config* cfg, enum audio_seq seq);

#endif /* MTKOSS_AUDIO_CONFIG_H */
