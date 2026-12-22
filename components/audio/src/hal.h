// SPDX-License-Identifier: Apache-2.0
/*
 * Shared definitions for the MediaTek MT6735/MT6737 audio HAL.
 * Kernel ABI values and platform defaults come from
 * platform/<family>-k<kernel>/audio*.h; phone-dependent values come from the
 * run-time configuration (CONFIG.md).  SPEC.md has the contract and evidence.
 */
#ifndef MTKOSS_AUDIO_HAL_H
#define MTKOSS_AUDIO_HAL_H

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

#include <hardware/audio.h>
#include <system/audio.h>
#include <tinyalsa/asoundlib.h>

#include "audio_pcm.h"
#include "resample.h"

#define LOG_TAG "audio"

/* ------------------------------------------------------------- logging */
int __android_log_print(int prio, const char* tag, const char* fmt, ...);
void hal_log(int prio, const char* fmt, ...);

#define ALOGE(...) hal_log(6, __VA_ARGS__)
#define ALOGW(...) hal_log(5, __VA_ARGS__)
#define ALOGI(...) hal_log(4, __VA_ARGS__)
#define ALOGD(...) hal_log(3, __VA_ARGS__)

/* ------------------------------------------------------------- mixer */
struct mixer;
struct mixer_ctl;
struct audio_hal_config;

struct audio_hal {
    struct audio_hw_device device;
    pthread_mutex_t lock;

    struct mixer* mixer;

    /* Run-time configuration and the audio_device.xml sequence database,
     * loaded at open(). */
    struct audio_hal_config* config;
    struct devcfg* cfg;

    audio_mode_t mode;
    bool mic_mute;
    float master_volume;
    float voice_volume;

    /* Per-device client counts: the stock HAL counts clients, so two streams
     * that want the speaker must not switch it off when the first one closes. */
    struct hal_dev_ref {
        audio_devices_t device;
        int count;
    } out_devs[8], in_devs[8];

    uint32_t out_device;
    uint32_t in_device;

    /* Speech control channel to the modem, opened at device open and kept
     * across calls. */
    struct speech_driver* speech;

    /* The voice link: card 0 device Voice_MD1 in both directions, opened when
     * the mode enters IN_CALL and closed when it leaves.  Streams in a call
     * borrow these handles instead of opening their own PCM. */
    struct pcm* call_out;
    bool call_ending; /* the voice link is being taken down */
    struct pcm* call_in;

    /* Open streams, for the device-level audio patch API (Android 11 routes
     * with create_audio_patch). */
    struct hal_stream_out* outs;
    struct hal_stream_in* ins;

    struct hal_patch {
        audio_patch_handle_t id;
        int is_out;
        audio_io_handle_t stream_handle;
        audio_devices_t device;
        audio_source_t source;
    } patches[16];
    int npatches;
    audio_patch_handle_t next_patch;
};
typedef struct audio_hal audio_hal;

/* ------------------------------------------------------------- routes */

/* Audio device on/off, driven by the sequences in audio_device.xml. */
struct devcfg;
struct devcfg* devcfg_load(const char* path);
void devcfg_free(struct devcfg* d);
int devcfg_apply(struct devcfg* d, struct mixer* m, const char* name, const char* value);

void set_enum_named(struct mixer* m, const char* name, const char* val);

struct mixer* routes_mixer_open(void);
void routes_mixer_close(struct mixer* m);

void routes_reset(audio_hal* h);
void routes_vow_init(audio_hal* h);

int routes_output_on(audio_hal* h, audio_devices_t device);
int routes_output_off(audio_hal* h, audio_devices_t device);
int routes_input_on(audio_hal* h, audio_devices_t device, audio_source_t source);
void routes_call_input_on(audio_hal* h);
void routes_call_input_off(audio_hal* h);
int routes_input_off(audio_hal* h, audio_devices_t device, audio_source_t source);

void routes_aud_clk_buf(struct mixer* m, bool on);
void routes_irq_period(struct mixer* m, unsigned frames);

/* Analog gain, in the units the kernel's mixer controls use. */
enum audio_gain_ctl {
    GAIN_HEADSET_L,
    GAIN_HEADSET_R,
    GAIN_HANDSET,
    GAIN_LINEOUT_L,
    GAIN_LINEOUT_R,
    GAIN_SPEAKER,
    GAIN_MIC1,
    GAIN_MIC2,
    GAIN_MIC3,
    GAIN_MIC4,
};
int volume_set_gain(struct mixer* m, enum audio_gain_ctl which, int index);
int volume_gain_max(enum audio_gain_ctl which);
void volume_apply_master(audio_hal* h, audio_devices_t device, float v);
void volume_apply_voice(audio_hal* h, audio_devices_t device, float v);
void volume_apply_capture(audio_hal* h, audio_devices_t in, audio_source_t source);
int volume_capture_digital_gain(audio_hal* h, audio_devices_t in, audio_source_t source);
int volume_call_downlink_gain(audio_devices_t device, float v);
int volume_call_uplink_gain(audio_devices_t out);

/* ------------------------------------------------------------- speech */

#define SPEECH_MODEM_NONE (-1)
#define SPEECH_MODEM_1 0
#define SPEECH_MODEM_2 1

struct speech_driver;
struct speech_driver* speech_open(const struct audio_hal_config* cfg);
void speech_close(struct speech_driver* s);
int speech_set_mode(struct speech_driver* s, audio_mode_t mode);
void speech_set_mode_state(struct speech_driver* s, audio_mode_t mode);
int speech_set_volume(struct speech_driver* s, audio_devices_t device, float volume);
int speech_on(struct speech_driver* s);
int speech_off(struct speech_driver* s);
int speech_mic_mute(struct speech_driver* s, bool mute);
int speech_set_route(struct speech_driver* s, audio_devices_t device);
int speech_call_output_opened(struct speech_driver* s);
int speech_call_output_closed(struct speech_driver* s);
int speech_record_on(struct speech_driver* s, audio_devices_t out);
int speech_record_off(struct speech_driver* s);

/* ------------------------------------------------------------- streams */

struct hal_stream_out {
    struct audio_stream_out stream;
    audio_hal* hal;
    audio_io_handle_t handle;
    struct hal_stream_out* next;
    struct pcm* pcm;
    pthread_mutex_t lock;

    audio_devices_t device;
    struct pcm_config cfg;
    /*
     * The stream the framework asked for and the link the kernel runs do not
     * always share a rate: the FM transmit link is 44.1 kHz only.  cfg holds
     * the link (what the kernel gets), these two hold the client (what the
     * framework asked for and what get_sample_rate() answers).
     */
    unsigned client_rate;
    unsigned client_channels;
    struct resample rs;
    int16_t* rs_buf;
    size_t rs_frames;
    unsigned period_frames;
    unsigned latency_ms;
    float volume_l;
    float volume_r;
    bool running;
    bool hd_audio;
    bool pcm_borrowed;
    bool call_signalled;
};
typedef struct hal_stream_out hal_stream_out;

struct hal_stream_in {
    struct audio_stream_in stream;
    audio_hal* hal;
    audio_io_handle_t handle;
    struct hal_stream_in* next;
    struct pcm* pcm;
    pthread_mutex_t lock;

    audio_devices_t device;
    struct pcm_config cfg;
    unsigned client_rate;
    unsigned client_channels;
    struct resample rs;
    /* The microphone link: its digital gain (16.16), the two DC filter stages
     * and the frames read since it started. */
    int64_t mic_gain;
    int64_t mic_dc[2];
    size_t mic_frames;
    /* One period of the link as the kernel wrote it, the same period as 16-bit
     * stereo at the link rate, and the client-format frames the next read
     * still has to hand out. */
    int32_t* period_buf;
    size_t period_bytes;
    int16_t* s16_buf;
    size_t s16_frames;
    int16_t* pend;
    size_t pend_cap;
    size_t pend_frames;
    size_t pend_pos;
    audio_source_t source;
    bool running;
    bool pcm_borrowed;
    bool call_signalled;
};
typedef struct hal_stream_in hal_stream_in;

int hal_patch_route_output(audio_hal* h, audio_io_handle_t handle, audio_devices_t device);
audio_devices_t hal_suspend_outputs_for_call(audio_hal* h);
void hal_release_call_links(audio_hal* h);
audio_devices_t hal_open_output_device(const audio_hal* h);
int hal_patch_route_input(audio_hal* h, audio_io_handle_t handle, audio_devices_t device,
                          audio_source_t source);

#endif
