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
 * setVoiceVolume: the in-call volume.  The index is 256 - logToLinear(v), the
 * degraded value is (256 - index) / 4, then the analog write depends on the
 * device bit (SPEC.md section 6):
 *   earpiece  handset PGA = 2 * degraded, saturating at 18
 *   speaker   headset PGA = 2 * degraded, saturating at 5, line-out at 0Db
 *   headset   headset PGA = 6 (constant; the table is unknown, SPEC.md 10)
 */
/* After the DAC write the stock HAL re-applies the call microphone's ADC gain
 * on every in-call volume set: all four PGA controls, index 1 (6Db) for the
 * handset microphone and index 3 (18Db) for the headset one (SPEC.md 6). */
static void voice_apply_call_adc(struct mixer* m, audio_devices_t device) {
    int idx;

    if (device & (AUDIO_DEVICE_OUT_WIRED_HEADSET | AUDIO_DEVICE_OUT_WIRED_HEADPHONE))
        idx = 3;
    else
        idx = 1;
    volume_set_gain(m, GAIN_MIC1, idx);
    volume_set_gain(m, GAIN_MIC2, idx);
    volume_set_gain(m, GAIN_MIC3, idx);
    volume_set_gain(m, GAIN_MIC4, idx);
}

void volume_apply_voice(audio_hal* h, audio_devices_t device, float v) {
    struct mixer* m = h->mixer;
    int idx, dd;

    if (!m) return;
    idx = log_to_linear(v);
    dd = 256 - idx;
    if (dd < 0) dd += 3;
    dd >>= 2;

    if (device & AUDIO_DEVICE_OUT_EARPIECE) {
        int gain = 2 * dd;
        if (gain > 18) gain = 18;
        volume_set_gain(m, GAIN_HANDSET, gain);
    } else if (device & (AUDIO_DEVICE_OUT_WIRED_HEADSET | AUDIO_DEVICE_OUT_WIRED_HEADPHONE)) {
        /* Right before left on this path (SPEC.md section 6). */
        volume_set_gain(m, GAIN_HEADSET_R, 6);
        volume_set_gain(m, GAIN_HEADSET_L, 6);
    } else if (device & AUDIO_DEVICE_OUT_SPEAKER) {
        int gain = 2 * dd;
        if (gain > 5) gain = 5;
        /* A speaker call parks the line-out pair at 0Db and writes the headset
         * pair right before left (SPEC.md section 6). */
        volume_set_gain(m, GAIN_LINEOUT_L, 8);
        volume_set_gain(m, GAIN_LINEOUT_R, 8);
        volume_set_gain(m, GAIN_HEADSET_R, gain);
        volume_set_gain(m, GAIN_HEADSET_L, gain);
    } else {
        /* No device bit: the stock HAL writes nothing for setVoiceVolume()
         * before any stream (SPEC.md section 6). */
        return;
    }
    voice_apply_call_adc(m, device);
}

/* Capture gain: the ADC PGA controls from the microphone parameters; with
 * the default NVRAM record all four are written at index 3, 18Db (SPEC.md 6). */
void volume_apply_capture(audio_hal* h) {
    struct mixer* m = h->mixer;
    if (!m) return;
    volume_set_gain(m, GAIN_MIC1, 3);
    volume_set_gain(m, GAIN_MIC2, 3);
    volume_set_gain(m, GAIN_MIC3, 3);
    volume_set_gain(m, GAIN_MIC4, 3);
}
