// SPDX-License-Identifier: Apache-2.0
/*
 * Analog gain for the audio HAL: the analog PGA tables, the stock clamp and
 * the per-route master/voice volume curves.  The tables come from
 * platform/mt6735-k3.18/audio_mixer.h and the per-slot ranges from the
 * generated audio_generated.h; SPEC.md section 6 has the evidence.
 */
#include <errno.h>
#include <math.h>
#include <string.h>

#include "audio_generated.h"
#include "audio_mixer.h"
#include "hal.h"

/*
 * Per-slot volume range from the generated stock table (audio_vol_range):
 * slot 0..15 is the stock HAL's small mode index, not the audio_devices_t
 * bitmask.  setMasterVolume() maps EARPIECE to 0, WIRED_HEADSET to 1,
 * WIRED_HEADPHONE to 2, SPEAKER to 3, and "no single device" to 6 and 7.
 */
static const char* ctl_name_for(enum audio_gain_ctl which) {
    switch (which) {
        case GAIN_HEADSET_L:
            return AUDIO_CTL_HEADSET_PGAL_GAIN;
        case GAIN_HEADSET_R:
            return AUDIO_CTL_HEADSET_PGAR_GAIN;
        case GAIN_HANDSET:
            return AUDIO_CTL_HANDSET_PGA_GAIN;
        case GAIN_LINEOUT_L:
            return AUDIO_CTL_LINEOUT_PGAL_GAIN;
        case GAIN_LINEOUT_R:
            return AUDIO_CTL_LINEOUT_PGAR_GAIN;
        case GAIN_SPEAKER:
            return AUDIO_CTL_SPEAKER_PGA_GAIN;
        case GAIN_MIC1:
            return AUDIO_CTL_PGA1_SETTING;
        case GAIN_MIC2:
            return AUDIO_CTL_PGA2_SETTING;
        case GAIN_MIC3:
            return AUDIO_CTL_PGA3_SETTING;
        case GAIN_MIC4:
            return AUDIO_CTL_PGA4_SETTING;
    }
    return NULL;
}

static const char* const* table_for(enum audio_gain_ctl which, size_t* n) {
    switch (which) {
        case GAIN_SPEAKER:
            *n = sizeof(audio_spk_pga) / sizeof(audio_spk_pga[0]);
            return audio_spk_pga;
        case GAIN_MIC1:
        case GAIN_MIC2:
        case GAIN_MIC3:
        case GAIN_MIC4:
            *n = sizeof(audio_adc_pga) / sizeof(audio_adc_pga[0]);
            return audio_adc_pga;
        default:
            *n = sizeof(audio_dac_pga) / sizeof(audio_dac_pga[0]);
            return audio_dac_pga;
    }
}

int volume_gain_max(enum audio_gain_ctl which) {
    size_t n;
    table_for(which, &n);
    return (int)n - 1;
}

/* One PGA write with the stock clamp: 0..19 for the shared table, reversed
 * speaker index (index 0 and negative indexes read "8Db" from the next table,
 * index > 15 gives "0Db"), 0..5 for the ADC (SPEC.md section 6). */
int volume_set_gain(struct mixer* m, enum audio_gain_ctl which, int index) {
    const char* name = ctl_name_for(which);
    const char* const* tab;
    struct mixer_ctl* c;
    size_t n;

    if (!m || !name) return -EINVAL;
    tab = table_for(which, &n);
    c = mixer_get_ctl_by_name(m, name);
    if (!c) return -ENODEV;

    switch (which) {
        case GAIN_SPEAKER: {
            int t;
            if (index < 0)
                t = 16; /* reads past the table: "8Db" in the stock table */
            else if (index > 15)
                t = 1; /* "0Db" */
            else
                t = 16 - index;
            return mixer_ctl_set_enum_by_string(c, t >= (int)n ? audio_dac_pga[0] : tab[t]);
        }
        default:
            if (index < 0) index = 0;
            if (index >= (int)n) index = (int)n - 1;
            return mixer_ctl_set_enum_by_string(c, tab[index]);
    }
}

/* Stock logToLinear(): 256 - (int)(0.5 - 80*log10(v)); 0 for v == 0. */
static int log_to_linear(float v) {
    if (v <= 0.0f) return 0;
    return 256 - (int)(0.5 - 80.0 * log10((double)v));
}

/* DegradedBGain = range + (64 - range) * (256 - gain) / 256, truncated. */
static int degraded_bgain(int range, int gain) {
    return (int)((float)range + (float)(64 - range) * ((256.0f - (float)gain) * (1.0f / 256.0f)));
}

static void set_pair(struct mixer* m, enum audio_gain_ctl l, enum audio_gain_ctl r, int index) {
    volume_set_gain(m, l, index);
    volume_set_gain(m, r, index);
}

/* The current stream device as the stock slot index; a value outside the four
 * single-device routes takes the dual-mode path. */
static int slot_for(audio_devices_t device) {
    switch (device) {
        case AUDIO_DEVICE_OUT_EARPIECE:
            return 0;
        case AUDIO_DEVICE_OUT_WIRED_HEADSET:
            return 1;
        case AUDIO_DEVICE_OUT_WIRED_HEADPHONE:
            return 2;
        case AUDIO_DEVICE_OUT_SPEAKER:
            return 3;
        default:
            return -1; /* not a single known device bit */
    }
}

/* setMasterVolume: the stock write sequences, in order (SPEC.md section 6):
 *   no stream  headset L,R slot 6; lineout L,R "0Db"; speaker slot 7
 *   speaker    lineout L,R then headset L,R, slot 3
 *   headset    headset L,R slot 1
 *   earpiece   handset slot 0
 */
void volume_apply_master(audio_hal* h, audio_devices_t device, float v) {
    struct mixer* m = h->mixer;
    int g, idx, slot;

    if (!m) return;
    g = log_to_linear(v);
    slot = slot_for(device);

    if (slot < 0) {
        /* Dual-mode path: slot 6 for the headphones and slot 7 for the
         * amplifier and speaker. */
        idx = degraded_bgain(audio_vol_range[6], g);
        set_pair(m, GAIN_HEADSET_L, GAIN_HEADSET_R, idx);
        volume_set_gain(m, GAIN_LINEOUT_L, 8);
        volume_set_gain(m, GAIN_LINEOUT_R, 8);
        volume_set_gain(m, GAIN_SPEAKER, degraded_bgain(audio_vol_range[7], g));
        return;
    }

    idx = degraded_bgain(audio_vol_range[slot], g);
    switch (device) {
        case AUDIO_DEVICE_OUT_EARPIECE:
            volume_set_gain(m, GAIN_HANDSET, idx);
            break;
        case AUDIO_DEVICE_OUT_SPEAKER:
            set_pair(m, GAIN_LINEOUT_L, GAIN_LINEOUT_R, idx);
            set_pair(m, GAIN_HEADSET_L, GAIN_HEADSET_R, idx);
            break;
        default:
            set_pair(m, GAIN_HEADSET_L, GAIN_HEADSET_R, idx);
            break;
    }
}

/*
 * Microphone gain.  The stored value is worth (value - 56) / 4 dB; the stock
 * HAL gives the ADC PGA (0..24 dB in steps of 6, control index 0..4) as much
 * of it as leaves at most 16 dB to the digital side: ApplyMicGain() and its
 * table of 46 pairs (SPEC.md section 6).
 */
static void mic_gain_split(enum audio_mic_gain_use use, int* pga, int* digital_db) {
    int step = (252 - audio_mic_gain[use]) / 4;
    int total;

    if (step > 45) step = 45;
    total = 49 - step;
    *pga = total > 16 ? (total - 16 + 5) / 6 : 0;
    if (*pga > 4) *pga = 4;
    *digital_db = total - 6 * *pga;
}

static void mic_gain_apply(struct mixer* m, enum audio_mic_gain_use use) {
    int pga, digital_db;

    mic_gain_split(use, &pga, &digital_db);
    volume_set_gain(m, GAIN_MIC1, pga);
    volume_set_gain(m, GAIN_MIC2, pga);
    volume_set_gain(m, GAIN_MIC3, pga);
    volume_set_gain(m, GAIN_MIC4, pga);
}

/* The call microphone follows the output device. */
static enum audio_mic_gain_use call_mic_use(audio_devices_t out) {
    if (out == AUDIO_DEVICE_OUT_EARPIECE) return AUDIO_MIC_GAIN_CALL;
    if (out == AUDIO_DEVICE_OUT_SPEAKER) return AUDIO_MIC_GAIN_CALL_SPEAKER;
    return AUDIO_MIC_GAIN_CALL_HEADSET;
}

/* The modem's share of the call microphone gain, in its 0.25 dB units. */
int volume_call_uplink_gain(audio_devices_t out) {
    int pga, digital_db;

    mic_gain_split(call_mic_use(out), &pga, &digital_db);
    return digital_db * 4;
}

/*
 * setVoiceVolume: the in-call volume as an attenuation in dB, 0..40 in steps
 * of 2.  The analog gain takes the first part of it and the modem's downlink
 * gain the rest (the ApplyVoiceGain() tables, SPEC.md section 6):
 *   earpiece  handset PGA down to index 18, then the modem
 *   speaker   headset PGA down to index 5, then the modem; line-out at 0Db
 *   headset   headset PGA fixed at index 6, all of it in the modem
 */
#define VOICE_EARPIECE_PGA_LAST 18
#define VOICE_SPEAKER_PGA_LAST 5
#define VOICE_HEADSET_PGA 6
#define VOICE_ATTENUATION_MAX 40
#define VOICE_HEADSET_DEVICES (AUDIO_DEVICE_OUT_WIRED_HEADSET | AUDIO_DEVICE_OUT_WIRED_HEADPHONE)

static int voice_attenuation(float v) {
    int db = 2 * ((256 - log_to_linear(v)) / 4);

    return db > VOICE_ATTENUATION_MAX ? VOICE_ATTENUATION_MAX : db;
}

static int min_int(int a, int b) {
    return a < b ? a : b;
}

/* The modem's share of the in-call volume, in its 0.25 dB units (0 or less). */
int volume_call_downlink_gain(audio_devices_t device, float v) {
    int db = voice_attenuation(v);

    if (device & AUDIO_DEVICE_OUT_EARPIECE)
        db -= min_int(db, VOICE_EARPIECE_PGA_LAST);
    else if (device & VOICE_HEADSET_DEVICES)
        ; /* all of it */
    else if (device & AUDIO_DEVICE_OUT_SPEAKER)
        db -= min_int(db, VOICE_SPEAKER_PGA_LAST);
    else
        db = 0;
    return -4 * db;
}

void volume_apply_voice(audio_hal* h, audio_devices_t device, float v) {
    struct mixer* m = h->mixer;
    int db = voice_attenuation(v);

    if (!m) return;
    if (device & AUDIO_DEVICE_OUT_EARPIECE) {
        volume_set_gain(m, GAIN_HANDSET, min_int(db, VOICE_EARPIECE_PGA_LAST));
    } else if (device & VOICE_HEADSET_DEVICES) {
        /* Right before left on this path (SPEC.md section 6). */
        volume_set_gain(m, GAIN_HEADSET_R, VOICE_HEADSET_PGA);
        volume_set_gain(m, GAIN_HEADSET_L, VOICE_HEADSET_PGA);
    } else if (device & AUDIO_DEVICE_OUT_SPEAKER) {
        /* A speaker call parks the line-out pair at 0Db and writes the headset
         * pair right before left (SPEC.md section 6). */
        volume_set_gain(m, GAIN_LINEOUT_L, 8);
        volume_set_gain(m, GAIN_LINEOUT_R, 8);
        volume_set_gain(m, GAIN_HEADSET_R, min_int(db, VOICE_SPEAKER_PGA_LAST));
        volume_set_gain(m, GAIN_HEADSET_L, min_int(db, VOICE_SPEAKER_PGA_LAST));
    } else {
        /* No device bit: the stock HAL writes nothing for setVoiceVolume()
         * before any stream (SPEC.md section 6). */
        return;
    }
    mic_gain_apply(m, call_mic_use(device));
}

/* The use of the microphone, by mode, output device, source and input device as
 * SetCaptureGain() chooses it. */
static enum audio_mic_gain_use capture_mic_use(const audio_hal* h, audio_devices_t in,
                                               audio_source_t source) {
    bool headset = in == AUDIO_DEVICE_IN_WIRED_HEADSET;
    audio_devices_t out = hal_open_output_device(h);

    if (h->mode == AUDIO_MODE_IN_CALL)
        return call_mic_use(out);
    if (h->mode == AUDIO_MODE_IN_COMMUNICATION)
        return out == AUDIO_DEVICE_OUT_EARPIECE  ? AUDIO_MIC_GAIN_VOIP
               : out == AUDIO_DEVICE_OUT_SPEAKER ? AUDIO_MIC_GAIN_VOIP_SPEAKER
                                                 : AUDIO_MIC_GAIN_VOIP_HEADSET;
    if (source == AUDIO_SOURCE_VOICE_RECOGNITION)
        return headset ? AUDIO_MIC_GAIN_RECOGNITION_HEADSET : AUDIO_MIC_GAIN_RECOGNITION;
    if (source == AUDIO_SOURCE_CAMCORDER)
        return headset ? AUDIO_MIC_GAIN_CAMCORDER_HEADSET : AUDIO_MIC_GAIN_CAMCORDER;
    return headset ? AUDIO_MIC_GAIN_RECORD_HEADSET : AUDIO_MIC_GAIN_RECORD;
}

/* Capture gain, analog part: the ADC PGA controls. */
void volume_apply_capture(audio_hal* h, audio_devices_t in, audio_source_t source) {
    if (h->mixer) mic_gain_apply(h->mixer, capture_mic_use(h, in, source));
}

/* Capture gain, digital part, in dB.  The stock HAL hands it to its record
 * processing library, which adds 6 dB of its own (measured, SPEC.md 4.2). */
#define MIC_PROCESSING_GAIN_DB 6

int volume_capture_digital_gain(audio_hal* h, audio_devices_t in, audio_source_t source) {
    int pga, digital_db;

    mic_gain_split(capture_mic_use(h, in, source), &pga, &digital_db);
    return digital_db + MIC_PROCESSING_GAIN_DB;
}
