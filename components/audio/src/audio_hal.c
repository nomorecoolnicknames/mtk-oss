// SPDX-License-Identifier: Apache-2.0
/*
 * Audio HAL device object for MediaTek MT6735/MT6737 boards.
 *
 * The member set and the values it reports are those of the stock module
 * (SPEC.md sections 1 and 3).  The Android 9+ audio_hw_device layout moves
 * get_microphones to the end of the struct; the tests and the device build use
 * that patched header so the older slot order stays a prefix.
 */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "audio_config.h"
#include "audio_defaults.h"
#include "audio_generated.h"
#include "audio_mixer.h"
#include "hal.h"

int hal_open_output_stream(audio_hal* h, audio_io_handle_t handle, audio_devices_t devices,
                           audio_output_flags_t flags, struct audio_config* config,
                           struct audio_stream_out** out);
void hal_close_output_stream(audio_hal* h, struct audio_stream_out* s);
int hal_open_input_stream(audio_hal* h, audio_io_handle_t handle, audio_devices_t devices,
                          struct audio_config* config, audio_stream_in_t** in,
                          audio_input_flags_t flags, audio_source_t source);
void hal_close_input_stream(audio_hal* h, struct audio_stream_in* s);

/* ---------------------------------------------------------- device level */

static uint32_t adev_get_supported_devices(const struct audio_hw_device* dev) {
    const audio_hal* h = (const audio_hal*)dev;
    return h->config ? h->config->supported_devices : AUDIO_DEFAULT_SUPPORTED_DEVICES;
}

static int adev_init_check(const struct audio_hw_device* dev) {
    const audio_hal* h = (const audio_hal*)dev;
    return h->mixer ? 0 : -ENODEV;
}

static void apply_voice_volume(audio_hal* h, audio_devices_t device) {
    volume_apply_voice(h, device, h->voice_volume);
    if (h->speech) speech_set_volume(h->speech, device, h->voice_volume);
}

static int adev_set_voice_volume(struct audio_hw_device* dev, float volume) {
    audio_hal* h = (audio_hal*)dev;

    if (volume < 0.0f) volume = 0.0f;
    if (volume > 1.0f) volume = 1.0f;
    pthread_mutex_lock(&h->lock);
    h->voice_volume = volume;
    ALOGD("setVoiceVolume %f", volume);
    apply_voice_volume(h, h->out_device);
    pthread_mutex_unlock(&h->lock);
    return 0;
}

static int adev_set_master_volume(struct audio_hw_device* dev, float volume) {
    audio_hal* h = (audio_hal*)dev;

    if (volume < 0.0f) volume = 0.0f;
    if (volume > 1.0f) volume = 1.0f;
    pthread_mutex_lock(&h->lock);
    h->master_volume = volume;
    ALOGD("setMasterVolume %f", volume);
    volume_apply_master(h, h->out_device, volume);
    pthread_mutex_unlock(&h->lock);
    return 0;
}

/* The stock HAL leaves this unimplemented and answers -ENOSYS (SPEC.md 1.1). */
static int adev_get_master_volume(struct audio_hw_device* dev, float* volume) {
    (void)dev;
    (void)volume;
    return -ENOSYS;
}

/*
 * The voice link.  Entering a call opens card 0 device Voice_MD1 for capture
 * and playback, starts both, sets Speech_MD_USAGE and then applies the call's
 * microphone path (SPEC.md section 7).  The handles stay open for the whole
 * call and streams hand their samples to them; leaving stops and closes them.
 */
static int call_link_open(audio_hal* h) {
    struct pcm_config cfg;

    memset(&cfg, 0, sizeof cfg);
    cfg.channels = 2;
    cfg.rate = AUDIO_PCM_VOICE_RATE;
    cfg.period_size = 1024;
    cfg.period_count = 2;
    cfg.format = PCM_FORMAT_S16_LE;
    h->call_in = pcm_open(AUDIO_PCM_CARD, AUDIO_PCM_VOICE_MD1, PCM_IN, &cfg);
    if (!h->call_in || !pcm_is_ready(h->call_in)) {
        ALOGE("voice link capture did not open: %s",
              h->call_in ? pcm_get_error(h->call_in) : "no memory");
        goto fail;
    }
    h->call_out = pcm_open(AUDIO_PCM_CARD, AUDIO_PCM_VOICE_MD1, PCM_OUT, &cfg);
    if (!h->call_out || !pcm_is_ready(h->call_out)) {
        ALOGE("voice link playback did not open: %s",
              h->call_out ? pcm_get_error(h->call_out) : "no memory");
        goto fail;
    }
    pcm_start(h->call_in);
    pcm_start(h->call_out);
    set_enum_named(h->mixer, AUDIO_CTL_SPEECH_MD_USAGE, AUDIO_ENUM_ON);
    routes_call_input_on(h);
    return 0;

fail:
    if (h->call_in) {
        pcm_close(h->call_in);
        h->call_in = NULL;
    }
    if (h->call_out) {
        pcm_close(h->call_out);
        h->call_out = NULL;
    }
    return -ENODEV;
}

static void call_link_close(audio_hal* h) {
    if (h->call_in) {
        pcm_stop(h->call_in);
        pcm_close(h->call_in);
        h->call_in = NULL;
    }
    if (h->call_out) {
        pcm_stop(h->call_out);
        pcm_close(h->call_out);
        h->call_out = NULL;
    }
    routes_call_input_off(h);
    set_enum_named(h->mixer, AUDIO_CTL_SPEECH_MD_USAGE, AUDIO_ENUM_OFF);
}

static int adev_set_mode(struct audio_hw_device* dev, audio_mode_t mode) {
    audio_hal* h = (audio_hal*)dev;

    if (mode != AUDIO_MODE_IN_CALL) hal_release_call_links(h);
    pthread_mutex_lock(&h->lock);
    h->call_ending = false;
    ALOGI("setMode %d (was %d)", mode, h->mode);
    if (mode == h->mode) {
        pthread_mutex_unlock(&h->lock);
        return 0;
    }
    switch (mode) {
        case AUDIO_MODE_IN_CALL: {
            audio_devices_t call_dev;
            if (!h->speech) h->speech = speech_open(h->config);
            /* A music stream open when a call starts is stopped and its path
             * turned off, then the call output path is brought up and the stored
             * voice volume applied (SPEC.md section 7). */
            call_dev = hal_suspend_outputs_for_call(h);
            call_link_open(h);
            /* "Speech on" goes last, after the speech-mode setup messages. */
            speech_set_mode(h->speech, mode);
            speech_on(h->speech);
            if (call_dev != AUDIO_DEVICE_NONE) routes_output_on(h, call_dev);
            apply_voice_volume(h, call_dev);
            break;
        }
        default:
            if (h->mode == AUDIO_MODE_IN_CALL) {
                audio_devices_t dev = h->outs ? h->outs->device : AUDIO_DEVICE_NONE;
                if (dev != AUDIO_DEVICE_NONE) routes_output_off(h, dev);
                call_link_close(h);
                speech_off(h->speech);
                speech_set_mode_state(h->speech, mode);
                /* The speech driver is opened once at device open and stays open
                 * across calls; the port survives SpeechOff (SPEC.md section 7). */
                /* Re-apply the master volume at the stream device, or the
                 * dual-device path when no stream is open (SPEC.md section 6). */
                volume_apply_master(h, dev, h->master_volume);
            }
            break;
    }
    h->mode = mode;
    pthread_mutex_unlock(&h->lock);
    return 0;
}

static int adev_set_mic_mute(struct audio_hw_device* dev, bool state) {
    audio_hal* h = (audio_hal*)dev;

    h->mic_mute = state;
    if (h->speech) speech_mic_mute(h->speech, state);
    return 0;
}

static int adev_get_mic_mute(const struct audio_hw_device* dev, bool* state) {
    const audio_hal* h = (const audio_hal*)dev;
    *state = h->mic_mute;
    return 0;
}

/*
 * Device parameters.  The framework's set of keys to a primary HAL is small;
 * the stock HAL's engineering-mode keys are not handled here (SPEC.md 9).
 */
static int adev_set_parameters(struct audio_hw_device* dev, const char* kv_pairs) {
    (void)dev;
    ALOGD("set_parameters \"%s\"", kv_pairs ? kv_pairs : "");
    if (!kv_pairs) return 0;
    if (!strncmp(kv_pairs, "screen_state=", 13)) {
        /* The stock HAL turns on the audio buffer clock when the screen is
         * off; nothing to do here. */
        return 0;
    }
    if (AUDIO_STOCK_HAC && !strncmp(kv_pairs, "HACSetting=", 11)) return 0;
    /* Every other key is rejected with -EINVAL, including tty_mode
     * (SPEC.md section 6). */
    return -EINVAL;
}

static char* adev_get_parameters(const struct audio_hw_device* dev, const char* keys) {
    (void)dev;
    (void)keys;
    return strdup("");
}

static size_t adev_get_input_buffer_size(const struct audio_hw_device* dev,
                                         const struct audio_config* config) {
    (void)dev;
    (void)config;
    /* The stock wrapper returns 1024 for every rate and channel count
     * (SPEC.md section 1.1). */
    return 1024;
}

static int adev_open_output_stream(struct audio_hw_device* dev, audio_io_handle_t handle,
                                   audio_devices_t devices, audio_output_flags_t flags,
                                   struct audio_config* config,
                                   struct audio_stream_out** stream_out, const char* address) {
    (void)address;
    return hal_open_output_stream((audio_hal*)dev, handle, devices, flags, config, stream_out);
}

static void adev_close_output_stream(struct audio_hw_device* dev,
                                     struct audio_stream_out* stream_out) {
    hal_close_output_stream((audio_hal*)dev, stream_out);
}

static int adev_open_input_stream(struct audio_hw_device* dev, audio_io_handle_t handle,
                                  audio_devices_t devices, struct audio_config* config,
                                  struct audio_stream_in** stream_in, audio_input_flags_t flags,
                                  const char* address, audio_source_t source) {
    (void)address;
    return hal_open_input_stream((audio_hal*)dev, handle, devices, config, stream_in, flags,
                                 source);
}

static void adev_close_input_stream(struct audio_hw_device* dev,
                                    struct audio_stream_in* stream_in) {
    hal_close_input_stream((audio_hal*)dev, stream_in);
}

static int adev_get_microphones(const struct audio_hw_device* dev,
                                struct audio_microphone_characteristic_t* mic_array,
                                size_t* mic_count) {
    (void)dev;
    if (mic_array == NULL && mic_count != NULL) *mic_count = 0;
    return 0;
}

/* The stock dumpState() returns 0 (SPEC.md 1.1). */
static int adev_dump(const struct audio_hw_device* dev, int fd) {
    (void)dev;
    (void)fd;
    return 0;
}

/* ------------------------------------------------------------- patches */

static int adev_create_audio_patch(struct audio_hw_device* dev, unsigned int num_sources,
                                   const struct audio_port_config* sources, unsigned int num_sinks,
                                   const struct audio_port_config* sinks,
                                   audio_patch_handle_t* handle) {
    audio_hal* h = (audio_hal*)dev;
    int is_out = 0, rc = 0;
    audio_io_handle_t sh = 0;
    audio_devices_t device = AUDIO_DEVICE_NONE;
    audio_source_t source = AUDIO_SOURCE_DEFAULT;

    if (!handle || !sources || !sinks || num_sources == 0 || num_sinks == 0) return -EINVAL;

    /*
     * Android 11 routes AudioFlinger streams with the device-level patch API
     * (version 3.0).  Output: mix source -> device sink.  Input: device
     * source -> mix sink.  The mix port's handle identifies the stream.
     */
    if (sources[0].type == AUDIO_PORT_TYPE_MIX && sinks[0].type == AUDIO_PORT_TYPE_DEVICE) {
        is_out = 1;
        sh = sources[0].ext.mix.handle;
        for (unsigned i = 0; i < num_sinks; i++) device |= sinks[i].ext.device.type;
    } else if (sources[0].type == AUDIO_PORT_TYPE_DEVICE && sinks[0].type == AUDIO_PORT_TYPE_MIX) {
        is_out = 0;
        sh = sinks[0].ext.mix.handle;
        device = sources[0].ext.device.type;
        source = sinks[0].ext.mix.usecase.source;
    } else {
        /* device-to-device patch (telephony etc.): no local stream to route */
        device = AUDIO_DEVICE_NONE;
    }

    pthread_mutex_lock(&h->lock);
    if (*handle == AUDIO_PATCH_HANDLE_NONE)
        *handle = h->next_patch++;
    else if (h->next_patch <= *handle)
        h->next_patch = *handle + 1;
    if (h->npatches < (int)(sizeof(h->patches) / sizeof(h->patches[0]))) {
        struct hal_patch* p = &h->patches[h->npatches++];
        p->id = *handle;
        p->is_out = is_out;
        p->stream_handle = sh;
        p->device = device;
        p->source = source;
    }
    pthread_mutex_unlock(&h->lock);

    if (device != AUDIO_DEVICE_NONE) {
        if (is_out)
            rc = hal_patch_route_output(h, sh, device);
        else
            rc = hal_patch_route_input(h, sh, device, source);
    }
    ALOGI("create_audio_patch %d: %s %#x stream %d -> rc=%d", *handle, is_out ? "out" : "in",
          device, sh, rc);
    return rc;
}

static int adev_release_audio_patch(struct audio_hw_device* dev, audio_patch_handle_t handle) {
    audio_hal* h = (audio_hal*)dev;
    int found = 0;

    pthread_mutex_lock(&h->lock);
    for (int i = 0; i < h->npatches; i++) {
        if (h->patches[i].id == handle) {
            h->patches[i] = h->patches[--h->npatches];
            found = 1;
            break;
        }
    }
    pthread_mutex_unlock(&h->lock);
    ALOGI("release_audio_patch %d: %s", handle, found ? "ok" : "unknown");
    return found ? 0 : -EINVAL;
}

static int adev_get_audio_port(struct audio_hw_device* dev, struct audio_port* port) {
    (void)dev;
    (void)port;
    return -ENOSYS; /* the stock HAL answers -38 */
}

static int adev_set_audio_port_config(struct audio_hw_device* dev,
                                      const struct audio_port_config* config) {
    (void)dev;
    (void)config;
    return -ENOSYS; /* the stock HAL answers -38 */
}

/* ------------------------------------------------------------- lifecycle */

static int adev_close(struct hw_device_t* device);

static int adev_open(const hw_module_t* module, const char* name, hw_device_t** device) {
    audio_hal* h;

    if (strcmp(name, AUDIO_HARDWARE_INTERFACE)) return -EINVAL;

    h = calloc(1, sizeof(*h));
    if (!h) return -ENOMEM;
    pthread_mutex_init(&h->lock, NULL);

    h->device.common.tag = HARDWARE_DEVICE_TAG;
    h->device.common.version = AUDIO_DEVICE_API_VERSION_3_0;
    h->device.common.module = (hw_module_t*)module;
    h->device.common.close = adev_close;

    h->device.get_supported_devices = adev_get_supported_devices;
    h->device.init_check = adev_init_check;
    h->device.set_voice_volume = adev_set_voice_volume;
    h->device.set_master_volume = adev_set_master_volume;
    h->device.get_master_volume = adev_get_master_volume;
    h->device.set_mode = adev_set_mode;
    h->device.set_mic_mute = adev_set_mic_mute;
    h->device.get_mic_mute = adev_get_mic_mute;
    h->device.set_parameters = adev_set_parameters;
    h->device.get_parameters = adev_get_parameters;
    h->device.get_input_buffer_size = adev_get_input_buffer_size;
    h->device.open_output_stream = adev_open_output_stream;
    h->device.close_output_stream = adev_close_output_stream;
    h->device.open_input_stream = adev_open_input_stream;
    h->device.close_input_stream = adev_close_input_stream;
    h->device.get_microphones = adev_get_microphones;
    h->device.dump = adev_dump;
    h->device.set_master_mute = NULL; /* as the stock HAL */
    h->device.get_master_mute = NULL; /* as the stock HAL (old layout) */
    h->device.create_audio_patch = adev_create_audio_patch;
    h->device.release_audio_patch = adev_release_audio_patch;
    h->device.get_audio_port = adev_get_audio_port;
    h->device.set_audio_port_config = adev_set_audio_port_config;

    h->mode = AUDIO_MODE_NORMAL;
    h->next_patch = 1;
    h->master_volume = 1.0f;
    h->voice_volume = 1.0f;

    h->config = audio_hal_config_load();
    if (!h->config) {
        free(h);
        return -ENOMEM;
    }
    h->mixer = routes_mixer_open();
    if (!h->mixer) {
        ALOGE("no mixer: audio will not work");
        /* Keep going: init_check() reports the failure to the framework. */
    }
    h->cfg = devcfg_load(h->config->audio_device_xml);
    routes_reset(h);
    /* The speech messenger is created at device open, before the VOW
     * configuration writes (SPEC.md section 3). */
    h->speech = speech_open(h->config);
    routes_vow_init(h);

    *device = &h->device.common;
    ALOGI("opened (mixer %p, xml %p)", (void*)h->mixer, (void*)h->cfg);
    return 0;
}

static int adev_close(struct hw_device_t* device) {
    audio_hal* h = (audio_hal*)device;

    if (h->speech) speech_close(h->speech);
    devcfg_free(h->cfg);
    audio_hal_config_free(h->config);
    routes_mixer_close(h->mixer);
    pthread_mutex_destroy(&h->lock);
    free(h);
    return 0;
}

static struct hw_module_methods_t hal_module_methods = {
        .open = adev_open,
};

struct audio_module HAL_MODULE_INFO_SYM = {
        .common =
                {
                        .tag = HARDWARE_MODULE_TAG,
                        /* The stock HAL reports 0x01000001: module_api_version 1,
                         * hal_api_version 1. */
                        .module_api_version = 1,
                        .hal_api_version = 1,
                        .id = "audio",
                        .name = "MTK Audio HW HAL",
                        .author = "MTK",
                        .methods = &hal_module_methods,
                },
};
