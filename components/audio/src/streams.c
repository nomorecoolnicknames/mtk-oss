// SPDX-License-Identifier: Apache-2.0
/*
 * Output and input streams for the audio HAL: PCM parameters, S16-to-32-bit
 * conversion, routing and standby, error recovery and the call voice link.
 * SPEC.md sections 4-7 have the contract and the evidence.
 */
#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "audio_defaults.h"
#include "audio_mixer.h"
#include "hal.h"

#define PERIOD_FRAMES_DEFAULT 1024
#define PERIOD_COUNT 2
/* Capture keeps four periods on the AWB link and the client's own rate and
 * channel count on the others; the FM I2S capture link takes eight
 * (NOTES-playback.md section 10). */
#define CAPTURE_PERIOD_COUNT 4
#define FM_CAPTURE_PERIOD_COUNT 8

static unsigned bytes_per_frame(const struct pcm_config* cfg) {
    unsigned sample = cfg->format == PCM_FORMAT_S32_LE ? 4 : 2;
    return sample * cfg->channels;
}

/*
 * What a link offers, in one parameter query: the largest buffer it will take
 * (the stock HAL divides that into its periods) and whether it takes 32-bit
 * frames.  The I2S0 DL1, DL1 and FM transmit links take SND_SOC_ADV_MT_FMTS
 * (32-bit included), the BT DAI and FM I2S links only SND_SOC_STD_MT_FMTS
 * (16-bit) - a 32-bit request on those is refused with -EINVAL
 * (mt_soc_pcm_common.h:155-171).
 */
struct link_caps {
    unsigned buffer_bytes;
    bool s32;
};

static void link_query(unsigned card, unsigned device, unsigned flags, struct link_caps* caps) {
    struct pcm_params* p = pcm_params_get(card, device, flags);

    caps->buffer_bytes = 0;
    caps->s32 = true;
    if (!p) return;
    caps->buffer_bytes = pcm_params_get_max(p, PCM_PARAM_BUFFER_BYTES);
    caps->s32 = pcm_params_format_test(p, PCM_FORMAT_S32_LE) != 0;
    pcm_params_free(p);
}

/* The period the link can take: its largest buffer divided into the periods
 * this HAL opens with, which is the arithmetic the stock handler uses
 * (NOTES-playback.md section 2). */
static unsigned period_frames(unsigned buffer_bytes, unsigned frame_bytes, unsigned period_count) {
    if (!buffer_bytes || !frame_bytes || !period_count) return 0;
    return buffer_bytes / frame_bytes / period_count;
}

/*
 * S16 client samples to the 32-bit slot the kernel wants: each 16-bit sample
 * goes in bits 8..23 (a 24-bit sign-extended sample), and the speaker device
 * gets the mono average in both slots (SPEC.md section 4.1).  src is in the
 * client's channel count and dst in the link's.
 */
static void s16_to_dev(const int16_t* src, int32_t* dst, size_t frames, unsigned client_ch,
                       unsigned link_ch, bool mono) {
    size_t f;
    unsigned c;

    for (f = 0; f < frames; f++) {
        if (mono) {
            int32_t v;
            if (client_ch == 1)
                v = src[f];
            else
                /* Halved one channel at a time, then added, as the stock
                 * downmix does (SPEC.md section 4.1). */
                v = ((int32_t)src[f * client_ch] >> 1) + ((int32_t)src[f * client_ch + 1] >> 1);
            for (c = 0; c < link_ch; c++) dst[f * link_ch + c] = v << 8;
        } else {
            for (c = 0; c < link_ch; c++) {
                /* A mono client stream feeds every link channel. */
                int16_t s = src[f * client_ch + (c < client_ch ? c : client_ch - 1)];
                dst[f * link_ch + c] = (int32_t)s << 8;
            }
        }
    }
}

/* ------------------------------------------------------------- playback */

static uint32_t out_get_sample_rate(const struct audio_stream* s) {
    return ((const hal_stream_out*)s)->client_rate;
}

static int out_set_sample_rate(struct audio_stream* s, uint32_t rate) {
    /* Accepts the call but keeps the original rate (SPEC.md section 4.1). */
    (void)s;
    (void)rate;
    return 0;
}

static size_t out_get_buffer_size(const struct audio_stream* s) {
    /* The buffer AudioFlinger writes into, which the stock HAL sizes by sample
     * rate and not by the PCM period (SPEC.md 4.1). */
    const hal_stream_out* o = (const hal_stream_out*)s;
    return o->period_frames * bytes_per_frame(&o->cfg);
}

/* The stream buffer the stock HAL hands AudioFlinger: 1024 frames up to
 * 48000 Hz, 2048 up to 96000 and 4096 above
 * (AudioALSAStreamOut::setBufferSize(), 0x66614: 512000/rate latency and
 * 256/512/1024 frames per shot).  It is independent of the period the kernel
 * gets; the phone logs both for one stream: buffer_size = 8192 with
 * period_size = 2048 (NOTES-playback.md section 2). */
static unsigned stream_period_frames(unsigned rate) {
    if (rate <= 48000) return 1024;
    if (rate <= 96000) return 2048;
    return 4096;
}

/* Frames between two playback interrupts: the stream buffer divided by a frame,
 * which is the link's frame in the 3.18 stock HAL and the client's in the 4.9
 * one (AudioALSAPlaybackHandlerNormal::setLowLatencyMode()). */
static unsigned out_irq_frames(const hal_stream_out* o) {
    if (AUDIO_IRQ_PERIOD_CLIENT_FRAMES)
        return o->period_frames * bytes_per_frame(&o->cfg) /
               (o->client_channels * sizeof(int16_t));
    return o->period_frames;
}

static audio_channel_mask_t out_get_channels(const struct audio_stream* s) {
    const hal_stream_out* o = (const hal_stream_out*)s;
    return o->client_channels == 1 ? AUDIO_CHANNEL_OUT_MONO : AUDIO_CHANNEL_OUT_STEREO;
}

static audio_format_t out_get_format(const struct audio_stream* s) {
    (void)s;
    /* The client always writes 16-bit; the conversion to 32-bit happens here. */
    return AUDIO_FORMAT_PCM_16_BIT;
}

static int out_set_format(struct audio_stream* s, audio_format_t format) {
    /* Accepts every format and keeps reporting 16-bit (SPEC.md 4.1). */
    (void)s;
    (void)format;
    return 0;
}

static int out_standby(struct audio_stream* s);
static int out_open_pcm(hal_stream_out* o, struct pcm_config* cfg);
static void set_hd_audio(audio_hal* h, bool on);

static int out_dump(const struct audio_stream* s, int fd) {
    (void)s;
    (void)fd;
    return 0;
}

/* Route an open stream through set_parameters("routing=<device>"); the stock
 * HAL leaves set_device and get_device NULL (SPEC.md section 4.1). */
#define PARAM_ROUTING "routing="

static int routing_from_params(const char* kv, audio_devices_t* device) {
    const char* p;

    if (!kv) return -1;
    p = strstr(kv, PARAM_ROUTING);
    if (!p) return -1;
    *device = (audio_devices_t)strtoul(p + sizeof(PARAM_ROUTING) - 1, NULL, 10);
    return 0;
}

static void out_path_off_locked(hal_stream_out* o);
static int out_path_on_locked(hal_stream_out* o, bool hp_probe);

static int out_set_parameters(struct audio_stream* s, const char* kv) {
    hal_stream_out* o = (hal_stream_out*)s;
    audio_hal* h = o->hal;
    audio_devices_t device;

    if (routing_from_params(kv, &device)) return 0;
    if (device == o->device) return 0;
    if (!device) return 0; /* AudioFlinger releasing the patch */

    pthread_mutex_lock(&o->lock);
    pthread_mutex_lock(&h->lock);
    /* Reroute in place: new device gains, old path down, new PCM and path up
     * with the headset impedance probe (SPEC.md section 4.1). */
    volume_apply_master(h, device, h->master_volume);
    out_path_off_locked(o);
    o->device = device;
    if (out_path_on_locked(o, true)) {
        pthread_mutex_unlock(&h->lock);
        pthread_mutex_unlock(&o->lock);
        return -ENODEV;
    }
    h->out_device = device;
    pthread_mutex_unlock(&h->lock);
    pthread_mutex_unlock(&o->lock);
    ALOGI("setParameters routing=%#x", device);
    return 0;
}

static char* parameters_reply(const char* keys) {
    size_t n;
    char* r;
    if (!keys) return strdup("");
    if (strchr(keys, '=')) return strdup(keys);
    n = strlen(keys);
    r = malloc(n + 2);
    if (!r) return NULL;
    memcpy(r, keys, n);
    r[n] = '=';
    r[n + 1] = 0;
    return r;
}

static char* out_get_parameters(const struct audio_stream* s, const char* keys) {
    (void)s;
    return parameters_reply(keys);
}

static int out_add_audio_effect(const struct audio_stream* s, effect_handle_t e) {
    (void)s;
    (void)e;
    return 0;
}

static int out_remove_audio_effect(const struct audio_stream* s, effect_handle_t e) {
    (void)s;
    (void)e;
    return 0;
}

static uint32_t out_get_latency(const struct audio_stream_out* s) {
    const hal_stream_out* o = (const hal_stream_out*)s;
    return o->latency_ms;
}

static int out_set_volume(struct audio_stream_out* s, float left, float right) {
    hal_stream_out* o = (hal_stream_out*)s;
    o->volume_l = left;
    o->volume_r = right;
    return 0;
}

static ssize_t out_write(struct audio_stream_out* s, const void* buffer, size_t bytes) {
    hal_stream_out* o = (hal_stream_out*)s;
    struct pcm* pcm;
    int32_t stackbuf[1024];
    int32_t* conv = stackbuf;
    unsigned fb;
    size_t frames;

    pthread_mutex_lock(&o->lock);
    /* During a call the modem owns the voice PCM: accept the data and drop
     * it, as the stock HAL does (SPEC.md section 7). */
    if (o->hal->mode == AUDIO_MODE_IN_CALL) {
        pthread_mutex_unlock(&o->lock);
        return (ssize_t)bytes;
    }
    pcm = o->pcm;
    if (!pcm) {
        /* Reopen the whole path, not just the PCM, so a write after standby
         * brings the amplifiers, clock buffer and gains back (SPEC.md 5). */
        pthread_mutex_lock(&o->hal->lock);
        if (out_path_on_locked(o, false))
            pcm = NULL;
        else
            pcm = o->pcm;
        pthread_mutex_unlock(&o->hal->lock);
        if (!pcm) {
            pthread_mutex_unlock(&o->lock);
            return -ENODEV;
        }
        o->running = true;
    }
    frames = bytes / (2 * o->client_channels);
    if (o->client_rate != o->cfg.rate) {
        /*
         * The link runs at its own rate (the FM transmit link is 44.1 kHz
         * only): convert the client's frames to the link's before they become
         * 32-bit slots.  The converter works on stereo frames, so a mono
         * client stream is duplicated into a scratch pair first.
         */
        const int16_t* src = (const int16_t*)buffer;
        int16_t* dup = NULL;
        size_t cap, i;

        if (o->client_channels == 1) {
            dup = malloc(frames * 2 * sizeof(int16_t));
            if (!dup) {
                pthread_mutex_unlock(&o->lock);
                return -ENOMEM;
            }
            for (i = 0; i < frames; i++) dup[2 * i] = dup[2 * i + 1] = ((const int16_t*)buffer)[i];
            src = dup;
        }
        cap = resample_capacity(&o->rs, frames);
        if (cap > o->rs_frames) {
            int16_t* nb = realloc(o->rs_buf, cap * 2 * sizeof(int16_t));
            if (!nb) {
                free(dup);
                pthread_mutex_unlock(&o->lock);
                return -ENOMEM;
            }
            o->rs_buf = nb;
            o->rs_frames = cap;
        }
        frames = resample_run(&o->rs, src, frames, o->rs_buf, o->rs_frames);
        free(dup);
        if (frames * 4 * o->cfg.channels > sizeof(stackbuf)) {
            conv = malloc(frames * 4 * o->cfg.channels);
            if (!conv) {
                pthread_mutex_unlock(&o->lock);
                return -ENOMEM;
            }
        }
        s16_to_dev(o->rs_buf, conv, frames, 2, o->cfg.channels,
                   o->device == AUDIO_DEVICE_OUT_SPEAKER);
    } else {
        if (frames * 4 * o->cfg.channels > sizeof(stackbuf)) {
            conv = malloc(frames * 4 * o->cfg.channels);
            if (!conv) {
                pthread_mutex_unlock(&o->lock);
                return -ENOMEM;
            }
        }
        s16_to_dev(buffer, conv, frames, o->client_channels, o->cfg.channels,
                   o->device == AUDIO_DEVICE_OUT_SPEAKER);
    }
    fb = frames * 4 * o->cfg.channels;
    {
        int rc = pcm_write(pcm, conv, fb);
        if (rc) {
            ALOGE("pcm_write failed: %s (%d)", pcm_get_error(pcm), rc);
            if (conv != stackbuf) free(conv);
            /*
             * An underrun (EPIPE) leaves the stream stopped inside the kernel:
             * it has to be prepared again before the next write, which is what
             * tinyalsa's own pcm_write does for a blocking stream, and what the
             * framework expects to be able to retry into.  A dead descriptor
             * (EBADFD) or a closed device is the end of this PCM: drop it so
             * the next write reopens the path instead of writing into a dead
             * stream for the rest of the call.
             */
            if (rc == -EPIPE) {
                pcm_prepare(pcm);
            } else if (rc == -EBADFD || rc == -ENODEV) {
                /* Tear the path down with the dead PCM so the reference
                 * count matches what the next write will bring back up. */
                pthread_mutex_lock(&o->hal->lock);
                out_path_off_locked(o);
                pthread_mutex_unlock(&o->hal->lock);
            }
            pthread_mutex_unlock(&o->lock);
            return rc == -ENODEV ? -ENODEV : -EIO;
        }
    }
    if (conv != stackbuf) free(conv);
    pthread_mutex_unlock(&o->lock);
    return (ssize_t)bytes;
}

static int out_get_render_position(const struct audio_stream_out* s, uint32_t* frames) {
    (void)s;
    /* -ENOSYS and frames cleared, as the stock HAL answers. */
    if (frames) *frames = 0;
    return -ENOSYS;
}

static int out_get_next_write_timestamp(const struct audio_stream_out* s, int64_t* ts) {
    (void)s;
    (void)ts; /* the stock HAL leaves the caller's value alone */
    return -ENOSYS;
}

static int out_get_presentation_position(const struct audio_stream_out* s, uint64_t* frames,
                                         struct timespec* ts) {
    (void)s;
    (void)ts;
    /* -ENOSYS, frames cleared, timestamp untouched. */
    if (frames) *frames = 0;
    return -ENOSYS;
}

static int out_pause(struct audio_stream_out* s) {
    (void)s;
    return -ENOSYS; /* as the stock HAL */
}

static int out_resume(struct audio_stream_out* s) {
    (void)s;
    return -ENOSYS; /* as the stock HAL */
}

static int out_drain(struct audio_stream_out* s, audio_drain_type_t type) {
    (void)s;
    (void)type;
    return 0; /* as the stock HAL */
}

static int out_flush(struct audio_stream_out* s) {
    (void)s;
    return -ENOSYS; /* as the stock HAL */
}

static int out_start(const struct audio_stream_out* s) {
    const hal_stream_out* o = (const hal_stream_out*)s;
    if (o->pcm) pcm_start(o->pcm);
    return 0;
}

static int out_stop(const struct audio_stream_out* s) {
    const hal_stream_out* o = (const hal_stream_out*)s;
    if (o->pcm) pcm_stop(o->pcm);
    return 0;
}

static int out_set_callback(struct audio_stream_out* s, stream_callback_t cb, void* cookie) {
    (void)s;
    (void)cb;
    (void)cookie;
    return -ENOSYS;
}

/* The PCM device for an output device: I2S0DL1 for speaker/headset/earpiece,
 * Voice_MD1 in a call; BT and FM use their kernel links (SPEC.md section 4). */
static int out_pcm_device(audio_hal* h, audio_devices_t device) {
    if (h->mode == AUDIO_MODE_IN_CALL) return AUDIO_PCM_VOICE_MD1;
    switch (device) {
        case AUDIO_DEVICE_OUT_BLUETOOTH_SCO:
        case AUDIO_DEVICE_OUT_BLUETOOTH_SCO_HEADSET:
        case AUDIO_DEVICE_OUT_BLUETOOTH_SCO_CARKIT:
            return AUDIO_PCM_VOICE_MD1_BT;
        case AUDIO_DEVICE_OUT_FM:
            /* FM goes to the FM chip's transmit path, not through the I2S
             * capture/playback pair the same driver also offers
             * (NOTES-playback.md section 10). */
            return AUDIO_PCM_FM_MRGTX;
        default:
            return AUDIO_PCM_I2S0_DL1;
    }
}

static int in_pcm_device(audio_devices_t device) {
    switch (device) {
        case AUDIO_DEVICE_IN_BLUETOOTH_SCO_HEADSET:
            return AUDIO_PCM_VOIP_BT_IN;
        case AUDIO_DEVICE_IN_FM_TUNER:
            return AUDIO_PCM_FM_I2S_CAPTURE;
        case AUDIO_DEVICE_IN_VOICE_CALL:
            return AUDIO_PCM_VOICE_MD1;
        default:
            return AUDIO_PCM_UL1;
    }
}

/* Ask the link for its rate and channel ranges before opening it; a config
 * outside them is refused with -EINVAL (SPEC.md section 4).  One query covers
 * both, as the stock handler's single parameter dump does. */
static int pcm_check(unsigned card, unsigned device, unsigned flags, unsigned rate, unsigned ch) {
    struct pcm_params* p = pcm_params_get(card, device, flags);
    unsigned min, max;

    if (!p) return 0; /* nothing to compare against: try the open */
    min = pcm_params_get_min(p, PCM_PARAM_RATE);
    max = pcm_params_get_max(p, PCM_PARAM_RATE);
    if (rate && (rate < min || rate > max)) {
        pcm_params_free(p);
        ALOGE("rate %u outside %u..%u on card %u device %u", rate, min, max, card, device);
        return -EINVAL;
    }
    min = pcm_params_get_min(p, PCM_PARAM_CHANNELS);
    max = pcm_params_get_max(p, PCM_PARAM_CHANNELS);
    pcm_params_free(p);
    if (ch && (ch < min || ch > max)) {
        ALOGE("channels %u outside %u..%u on card %u device %u", ch, min, max, card, device);
        return -EINVAL;
    }
    return 0;
}

/*
 * The configuration the link has to be opened with.  For speaker, earpiece and
 * headset that is the client's own rate and channel count with 32-bit frames
 * and two periods; the FM transmit link is different: the kernel only takes
 * 32000, 44100 and 48000 Hz on it (soc_fm_supported_sample_rates,
 * mt_soc_pcm_common.h:190-207) and the stock HAL opens it at 44100 Hz with two
 * periods and resamples the client's stream (NOTES-playback.md section 10).
 */
static void out_link_params(const hal_stream_out* o, int dev, const struct link_caps* caps,
                            struct pcm_config* cfg) {
    cfg->rate = o->client_rate;
    cfg->channels = o->client_channels;
    cfg->format = caps->s32 ? PCM_FORMAT_S32_LE : PCM_FORMAT_S16_LE;
    cfg->period_count = PERIOD_COUNT;
    if (dev == AUDIO_PCM_FM_MRGTX) cfg->rate = AUDIO_PCM_FM_RATE;
    cfg->period_size = period_frames(caps->buffer_bytes, bytes_per_frame(cfg), cfg->period_count);
}

/* Open the PCM device for the given output device and start it. */
static int out_open_pcm(hal_stream_out* o, struct pcm_config* cfg) {
    unsigned flags = PCM_OUT | PCM_MONOTONIC;
    int dev = out_pcm_device(o->hal, o->device);
    struct link_caps caps;
    struct pcm* pcm;

    if (pcm_check(AUDIO_PCM_CARD, dev, flags, o->client_rate, o->client_channels)) return -EINVAL;
    link_query(AUDIO_PCM_CARD, dev, flags, &caps);
    out_link_params(o, dev, &caps, cfg);
    /* pcm_open() writes the period the kernel settled on back into cfg. */
    pcm = pcm_open(AUDIO_PCM_CARD, dev, flags, cfg);
    if (!pcm || !pcm_is_ready(pcm)) {
        ALOGE("pcm_open(card %d, device %d) failed: %s", AUDIO_PCM_CARD, dev,
              pcm ? pcm_get_error(pcm) : "no memory");
        if (pcm) pcm_close(pcm);
        return -ENODEV;
    }
    o->pcm = pcm;
    resample_init(&o->rs, o->client_rate, cfg->rate);
    pcm_start(pcm);
    return 0;
}

/* Low-jitter ("HD audio") mode: the switch is set around the PCM at 48000 Hz
 * only and not at 44100 Hz (SPEC.md section 5). */
static void set_hd_audio(audio_hal* h, bool on) {
    set_enum_named(h->mixer, AUDIO_CTL_I2S0DL1_HD_SWITCH, on ? AUDIO_ENUM_ON : AUDIO_ENUM_OFF);
}

static bool hd_audio_wanted(const struct pcm_config* cfg) {
    return cfg->rate == 48000;
}

int hal_open_output_stream(audio_hal* h, audio_io_handle_t handle, audio_devices_t devices,
                           audio_output_flags_t flags, struct audio_config* config,
                           struct audio_stream_out** out) {
    hal_stream_out* o;
    unsigned channels = audio_channel_count_from_out_mask(config->channel_mask);

    if (!channels) channels = 2;
    if (config->format == AUDIO_FORMAT_PCM_8_BIT ||
        config->format == AUDIO_FORMAT_PCM_24_BIT_PACKED)
        return -EINVAL;
    /*
     * BT SCO playback is not implemented: the samples go through the SCO
     * socket that the Bluetooth stack owns, and this HAL does not open it.  The
     * stock HAL refuses such a stream with -EINVAL on this phone too
     * (`OPEN_OUT BT_SCO_HEADSET ... -> rc=-22`, SPEC.md section 9).
     */
    switch (devices) {
        case AUDIO_DEVICE_OUT_BLUETOOTH_SCO:
        case AUDIO_DEVICE_OUT_BLUETOOTH_SCO_HEADSET:
        case AUDIO_DEVICE_OUT_BLUETOOTH_SCO_CARKIT:
            return -EINVAL;
        default:
            break;
    }

    o = calloc(1, sizeof(*o));
    if (!o) return -ENOMEM;
    pthread_mutex_init(&o->lock, NULL);
    o->hal = h;
    o->handle = handle;
    o->device = devices;
    o->client_channels = channels;
    o->client_rate = config->sample_rate ? config->sample_rate : 44100;
    o->cfg.channels = channels;
    o->cfg.rate = o->client_rate; /* out_open_pcm() sets the link's own rate */
    /* The period comes from the link when it is opened (out_open_pcm); nothing
     * is fixed here, so that a route change or a standby cannot ask the kernel
     * for a period the link cannot take. */
    o->cfg.period_size = 0;
    o->cfg.period_count = PERIOD_COUNT;
    o->cfg.format = PCM_FORMAT_S32_LE;
    if (h->mode == AUDIO_MODE_IN_CALL) {
        /* Voice link format: S16, 16 kHz, two channels, with Speech_MD_USAGE
         * selecting the codec path (mt_soc_pcm_voice_md1.c:143). */
        o->cfg.rate = AUDIO_PCM_VOICE_RATE;
        o->cfg.channels = 2;
        o->cfg.format = PCM_FORMAT_S16_LE;
        /* The voice link uses a 1024-frame period and two periods (SPEC.md 7). */
        o->cfg.period_size = 1024;
        resample_init(&o->rs, AUDIO_PCM_VOICE_RATE, o->client_rate);
    }

    o->stream.common.get_sample_rate = out_get_sample_rate;
    o->stream.common.set_sample_rate = out_set_sample_rate;
    o->stream.common.get_buffer_size = out_get_buffer_size;
    o->stream.common.get_channels = out_get_channels;
    o->stream.common.get_format = out_get_format;
    o->stream.common.set_format = out_set_format;
    o->stream.common.standby = out_standby;
    o->stream.common.dump = out_dump;
    o->stream.common.set_parameters = out_set_parameters;
    o->stream.common.get_parameters = out_get_parameters;
    o->stream.common.add_audio_effect = out_add_audio_effect;
    o->stream.common.remove_audio_effect = out_remove_audio_effect;
    o->stream.get_latency = out_get_latency;
    o->stream.set_volume = out_set_volume;
    o->stream.write = out_write;
    o->stream.get_render_position = out_get_render_position;
    o->stream.get_next_write_timestamp = out_get_next_write_timestamp;
    o->stream.set_callback = out_set_callback;
    o->stream.pause = out_pause;
    o->stream.resume = out_resume;
    o->stream.drain = out_drain;
    o->stream.flush = out_flush;
    o->stream.get_presentation_position = out_get_presentation_position;
    o->stream.start = out_start;
    o->stream.stop = out_stop;

    pthread_mutex_lock(&h->lock);
    if (out_path_on_locked(o, false)) {
        pthread_mutex_unlock(&h->lock);
        pthread_mutex_destroy(&o->lock);
        free(o);
        return -ENODEV;
    }
    /* pcm_open() wrote the negotiated period into o->cfg; the stock HAL
     * divides the byte count from get_buffer_size() by the frame rate (185 at
     * 44100 Hz), and the replacement keeps that arithmetic (SPEC.md 4.1). */
    o->latency_ms = (uint32_t)((out_get_buffer_size(&o->stream.common) * 1000) / o->cfg.rate);
    h->out_device = devices;
    o->next = h->outs;
    h->outs = o;
    pthread_mutex_unlock(&h->lock);

    *out = &o->stream;
    ALOGI("openOutputStream devices=%#x rate=%u ch=%u", devices, o->client_rate, channels);
    return 0;
}

/* Headphone impedance probe: on a route change to a headset, open, start,
 * stop and close the HP_IMPEDANCE PCM before opening playback (SPEC.md 4).
 * The stock probe divides the link's buffer by its 16-bit frames
 * (NOTES-playback.md section 2.1); a period beyond the link's limit is refused
 * with -EINVAL, so the probe is skipped when the link answers nothing. */
static void hp_impedance_probe(audio_hal* h) {
    struct pcm_config cfg;
    struct link_caps caps;
    struct pcm* pcm;
    unsigned period;

    (void)h;
    if (AUDIO_PCM_HP_IMPEDANCE < 0) return; /* this kernel has no such link */
    memset(&cfg, 0, sizeof cfg);
    cfg.channels = 2;
    cfg.rate = 44100;
    cfg.period_count = 2;
    cfg.format = PCM_FORMAT_S16_LE;
    link_query(AUDIO_PCM_CARD, AUDIO_PCM_HP_IMPEDANCE, PCM_OUT, &caps);
    period = period_frames(caps.buffer_bytes, bytes_per_frame(&cfg), cfg.period_count);
    if (!period) {
        ALOGW("headset impedance link is not there");
        return;
    }
    cfg.period_size = period;
    pcm = pcm_open(AUDIO_PCM_CARD, AUDIO_PCM_HP_IMPEDANCE, PCM_OUT, &cfg);
    if (!pcm || !pcm_is_ready(pcm)) {
        ALOGW("headset impedance pcm did not open: %s", pcm ? pcm_get_error(pcm) : "no memory");
        if (pcm) pcm_close(pcm);
        return;
    }
    pcm_start(pcm);
    pcm_stop(pcm);
    pcm_close(pcm);
}

/* The path down: device turnoff sequence, PCM close, low-jitter off, clock
 * buffer off, in that order (SPEC.md section 5). */
static void out_path_off_locked(hal_stream_out* o) {
    audio_hal* h = o->hal;

    if (o->pcm_borrowed) {
        /* The voice link belongs to the call, not to this stream. */
        if (h->speech && o->call_signalled) speech_call_output_closed(h->speech);
        o->call_signalled = false;
        o->pcm = NULL;
        o->pcm_borrowed = false;
        o->running = false;
        return;
    }
    routes_output_off(h, o->device);
    if (o->pcm) {
        pcm_stop(o->pcm);
        pcm_close(o->pcm);
        o->pcm = NULL;
    }
    if (h->mode == AUDIO_MODE_IN_CALL)
        set_enum_named(h->mixer, AUDIO_CTL_SPEECH_MD_USAGE, AUDIO_ENUM_OFF);
    if (o->hd_audio) {
        set_hd_audio(h, false);
        o->hd_audio = false;
    }
    routes_aud_clk_buf(h->mixer, false);
    o->running = false;
}

/* The path up: clock buffer, [impedance], PCM, the device's turnon sequence,
 * the gains, the period.  Returns non-zero if the PCM did not open. */
static int out_path_on_locked(hal_stream_out* o, bool hp_probe) {
    audio_hal* h = o->hal;
    bool headset = o->device == AUDIO_DEVICE_OUT_WIRED_HEADSET ||
                   o->device == AUDIO_DEVICE_OUT_WIRED_HEADPHONE;

    if (h->mode == AUDIO_MODE_IN_CALL) {
        /* In a call the stream borrows the voice link PCM and writes no path
         * control (SPEC.md section 7). */
        if (!h->call_out || h->call_ending) return -ENODEV;
        o->pcm = h->call_out;
        o->pcm_borrowed = true;
        o->period_frames = stream_period_frames(o->cfg.rate);
        o->running = true;
        if (h->speech && !o->call_signalled) {
            speech_call_output_opened(h->speech);
            o->call_signalled = true;
        }
        return 0;
    }
    o->pcm_borrowed = false;
    routes_aud_clk_buf(h->mixer, true);
    o->hd_audio = hd_audio_wanted(&o->cfg);
    if (o->hd_audio) set_hd_audio(h, true);
    if (hp_probe && headset) hp_impedance_probe(h);
    if (out_open_pcm(o, &o->cfg)) {
        o->hd_audio = false;
        routes_aud_clk_buf(h->mixer, false);
        return -ENODEV;
    }
    o->period_frames = stream_period_frames(o->cfg.rate);
    routes_output_on(h, o->device);
    if (h->mode == AUDIO_MODE_IN_CALL)
        set_enum_named(h->mixer, AUDIO_CTL_SPEECH_MD_USAGE, AUDIO_ENUM_ON);
    if (h->speech) speech_set_route(h->speech, o->device);
    volume_apply_master(h, o->device, h->master_volume);
    routes_irq_period(h->mixer, out_irq_frames(o));
    o->running = true;
    return 0;
}

static int out_standby(struct audio_stream* s) {
    hal_stream_out* o = (hal_stream_out*)s;

    pthread_mutex_lock(&o->lock);
    if (o->pcm) {
        pthread_mutex_lock(&o->hal->lock);
        out_path_off_locked(o);
        pthread_mutex_unlock(&o->hal->lock);
    }
    o->running = false;
    pthread_mutex_unlock(&o->lock);
    return 0;
}

void hal_close_output_stream(audio_hal* h, struct audio_stream_out* s) {
    hal_stream_out* o = (hal_stream_out*)s;
    out_standby(&s->common);
    free(o->rs_buf);
    pthread_mutex_lock(&h->lock);
    for (hal_stream_out** pp = &h->outs; *pp; pp = &(*pp)->next) {
        if (*pp == o) {
            *pp = o->next;
            break;
        }
    }
    pthread_mutex_unlock(&h->lock);
    pthread_mutex_destroy(&o->lock);
    free(o);
}

/* -------------------------------------------------------------- capture */

static uint32_t in_get_sample_rate(const struct audio_stream* s) {
    return ((const hal_stream_in*)s)->client_rate;
}

static int in_set_sample_rate(struct audio_stream* s, uint32_t rate) {
    /* Accepts the call and keeps the rate, as the stock HAL does. */
    (void)s;
    (void)rate;
    return 0;
}

static size_t in_get_buffer_size(const struct audio_stream* s) {
    /* Reported in the client's 16-bit frames, as the stock HAL does: one 20 ms
     * period of the client's rate and channel count, which is 3840 bytes for
     * the phone's 48 kHz stereo input (SPEC.md section 4.2). */
    const hal_stream_in* i = (const hal_stream_in*)s;
    unsigned period = i->client_rate / 50;

    if (!period) period = 160;
    return (size_t)period * 2 * i->client_channels;
}

static audio_channel_mask_t in_get_channels(const struct audio_stream* s) {
    const hal_stream_in* i = (const hal_stream_in*)s;
    return i->client_channels == 1 ? AUDIO_CHANNEL_IN_MONO : AUDIO_CHANNEL_IN_STEREO;
}

static audio_format_t in_get_format(const struct audio_stream* s) {
    (void)s;
    return AUDIO_FORMAT_PCM_16_BIT;
}

static int in_set_format(struct audio_stream* s, audio_format_t format) {
    /* Accepts the call and keeps PCM_16_BIT, as the stock HAL does. */
    (void)s;
    (void)format;
    return 0;
}

static int in_standby(struct audio_stream* s);

static int in_dump(const struct audio_stream* s, int fd) {
    (void)s;
    (void)fd;
    return 0;
}

static void in_path_off_locked(hal_stream_in* i);
static int in_path_on_locked(hal_stream_in* i);

/* A capture route change through set_parameters("routing="), with the same
 * down-then-up structure as playback (SPEC.md section 4.2). */
static int in_set_parameters(struct audio_stream* s, const char* kv) {
    hal_stream_in* i = (hal_stream_in*)s;
    audio_hal* h = i->hal;
    audio_devices_t device;

    if (routing_from_params(kv, &device)) return 0;
    if (device == i->device || !device) return 0;
    pthread_mutex_lock(&i->lock);
    pthread_mutex_lock(&h->lock);
    in_path_off_locked(i);
    i->device = device;
    if (in_path_on_locked(i)) {
        pthread_mutex_unlock(&h->lock);
        pthread_mutex_unlock(&i->lock);
        return -ENODEV;
    }
    h->in_device = device;
    pthread_mutex_unlock(&h->lock);
    pthread_mutex_unlock(&i->lock);
    ALOGI("capture setParameters routing=%#x", device);
    return 0;
}

static char* in_get_parameters(const struct audio_stream* s, const char* keys) {
    (void)s;
    return parameters_reply(keys);
}

static int in_add_audio_effect(const struct audio_stream* s, effect_handle_t e) {
    (void)s;
    (void)e;
    return 0;
}

static int in_remove_audio_effect(const struct audio_stream* s, effect_handle_t e) {
    (void)s;
    (void)e;
    return 0;
}

static int in_set_gain(struct audio_stream_in* s, float gain) {
    (void)s;
    (void)gain;
    /* The stock set_gain() is a stub answering -ENOSYS; capture gain comes
     * from the capture path, not from this call (SPEC.md section 6). */
    return -ENOSYS;
}

/*
 * The microphone link: 24-bit samples in 32-bit words, one microphone on the
 * left channel.  The stock HAL takes the left channel for every client
 * channel, removes the ADC's DC offset and applies the digital part of the
 * microphone gain (SPEC.md section 4.2).  The offset is tracked with two
 * one-pole filters, 2^-9 per sample each: about 15 Hz at 48 kHz.
 *
 * After the ADC is switched on its offset jumps by a quarter of full scale and
 * then takes 300 ms to settle (measured on the CT07).  The first
 * MIC_SETTLE_MS are silence, the filters start from the value found at
 * MIC_PRIME_MS, and the second stage removes what the slope leaves in the first.
 */
#define MIC_DC_SHIFT 9
#define MIC_PRIME_MS 40
#define MIC_SETTLE_MS 100

static void mic_to_s16(hal_stream_in* i, size_t frames) {
    unsigned ch = i->cfg.channels;
    size_t prime = i->cfg.rate * MIC_PRIME_MS / 1000;
    size_t settle = i->cfg.rate * MIC_SETTLE_MS / 1000;
    size_t f;

    for (f = 0; f < frames; f++) {
        int64_t v = (int64_t)i->period_buf[f * ch] << 16;

        if (i->mic_frames <= prime) {
            i->mic_dc[0] = v;
            i->mic_dc[1] = 0;
        }
        i->mic_dc[0] += (v - i->mic_dc[0]) >> MIC_DC_SHIFT;
        v -= i->mic_dc[0];
        i->mic_dc[1] += (v - i->mic_dc[1]) >> MIC_DC_SHIFT;
        v -= i->mic_dc[1];
        v = ((v >> 16) * i->mic_gain) >> (16 + 8);
        if (v > INT16_MAX) v = INT16_MAX;
        if (v < INT16_MIN) v = INT16_MIN;
        if (i->mic_frames < settle) {
            i->mic_frames++;
            v = 0;
        }
        i->s16_buf[2 * f] = i->s16_buf[2 * f + 1] = (int16_t)v;
    }
}

/*
 * One period of the link, converted to what the client reads: 16-bit samples
 * (see mic_to_s16() for the microphone link; the others carry 16 bits), two
 * channels averaged when the client asked for mono, and the client's rate.
 * The stock HAL does the same in software after reading a period (SPEC.md
 * section 4.2); it uses libblisrc for the rate, this uses resample.c.
 */
static int in_fill_locked(hal_stream_in* i) {
    unsigned link_ch = i->cfg.channels;
    size_t frames = i->cfg.period_size;
    size_t in_bytes = frames * bytes_per_frame(&i->cfg);
    size_t got;
    size_t n, f;
    int rc;

    if (!frames) return -EIO;
    if (i->period_bytes < in_bytes) {
        int32_t* nb = realloc(i->period_buf, in_bytes);
        if (!nb) return -ENOMEM;
        i->period_buf = nb;
        i->period_bytes = in_bytes;
    }
    if (i->s16_frames < frames) {
        int16_t* nb = realloc(i->s16_buf, frames * 2 * sizeof(int16_t));
        if (!nb) return -ENOMEM;
        i->s16_buf = nb;
        i->s16_frames = frames;
    }
    rc = pcm_read(i->pcm, i->period_buf, in_bytes);
    if (rc) {
        /*
         * An underrun (EPIPE) leaves the stream stopped inside the kernel: it
         * has to be prepared again before the next read, which is what
         * tinyalsa's own pcm_read does for a blocking stream.  A dead
         * descriptor or a closed device is the end of this PCM.
         */
        ALOGE("pcm_read failed: %s (%d)", pcm_get_error(i->pcm), rc);
        if (rc == -EPIPE) {
            pcm_prepare(i->pcm);
        } else if (rc == -EBADFD || rc == -ENODEV) {
            pthread_mutex_lock(&i->hal->lock);
            in_path_off_locked(i);
            pthread_mutex_unlock(&i->hal->lock);
        }
        return -EIO;
    }
    /* The period as 16-bit stereo; a mono link feeds both slots. */
    if (i->cfg.format == PCM_FORMAT_S32_LE) {
        mic_to_s16(i, frames);
    } else {
        const int16_t* src = (const int16_t*)i->period_buf;

        for (f = 0; f < frames; f++)
            for (n = 0; n < 2; n++)
                i->s16_buf[2 * f + n] = src[f * link_ch + (n < link_ch ? n : link_ch - 1)];
    }
    /* Client-format frames: at the client's rate (resampled when the link runs
     * at another one) and channel count. */
    got = frames;
    if (i->cfg.rate != i->client_rate) {
        size_t cap = resample_capacity(&i->rs, frames);
        if (i->pend_cap < cap * 2) {
            int16_t* nb = realloc(i->pend, cap * 2 * sizeof(int16_t));
            if (!nb) return -ENOMEM;
            i->pend = nb;
            i->pend_cap = cap * 2;
        }
        got = resample_run(&i->rs, i->s16_buf, frames, i->pend, cap);
    } else {
        if (i->pend_cap < frames * 2) {
            int16_t* nb = realloc(i->pend, frames * 2 * sizeof(int16_t));
            if (!nb) return -ENOMEM;
            i->pend = nb;
            i->pend_cap = frames * 2;
        }
        memcpy(i->pend, i->s16_buf, frames * 2 * sizeof(int16_t));
    }
    if (i->client_channels == 1) {
        for (n = 0; n < got; n++)
            i->pend[n] = (int16_t)(((int32_t)i->pend[2 * n] >> 1) +
                                   ((int32_t)i->pend[2 * n + 1] >> 1));
        i->pend_frames = got;
    } else {
        i->pend_frames = got * 2;
    }
    i->pend_pos = 0;
    return 0;
}

static ssize_t in_read(struct audio_stream_in* s, void* buffer, size_t bytes) {
    hal_stream_in* i = (hal_stream_in*)s;
    size_t frames = bytes / (2 * i->client_channels);
    size_t done = 0;

    pthread_mutex_lock(&i->lock);
    if (!i->pcm) {
        /* A previous read found the PCM dead; reopen the path rather than
         * returning -ENODEV for the rest of the recording. */
        pthread_mutex_lock(&i->hal->lock);
        if (in_path_on_locked(i)) {
            pthread_mutex_unlock(&i->hal->lock);
            pthread_mutex_unlock(&i->lock);
            return -ENODEV;
        }
        pthread_mutex_unlock(&i->hal->lock);
    }
    if (i->pcm_borrowed) {
        /* In a call the speech path owns the uplink: read returns 0 bytes as
         * the stock HAL does (SPEC.md section 7). */
        pthread_mutex_unlock(&i->lock);
        return 0;
    }
    while (done < frames) {
        size_t avail, n;
        if (i->pend_pos >= i->pend_frames) {
            if (in_fill_locked(i)) {
                pthread_mutex_unlock(&i->lock);
                return -EIO;
            }
            if (!i->pend_frames) continue;
        }
        avail = (i->pend_frames - i->pend_pos) / i->client_channels;
        n = avail < frames - done ? avail : frames - done;
        memcpy((int16_t*)buffer + done * i->client_channels,
               i->pend + i->pend_pos, n * i->client_channels * sizeof(int16_t));
        i->pend_pos += n * i->client_channels;
        done += n;
    }
    pthread_mutex_unlock(&i->lock);
    return (ssize_t)bytes;
}

static uint32_t in_get_input_frames_lost(struct audio_stream_in* s) {
    (void)s;
    return 0;
}

static int in_get_capture_position(const struct audio_stream_in* s, int64_t* frames,
                                   int64_t* time) {
    (void)s;
    *frames = 0;
    *time = 0;
    /* The stock HAL leaves this member unset and the device tree sets
     * ro.audio.legacy_hal_no_capture_position=1 to match. */
    return -ENOSYS;
}

static int in_start(const struct audio_stream_in* s) {
    const hal_stream_in* i = (const hal_stream_in*)s;
    if (i->pcm) pcm_start(i->pcm);
    return 0;
}

static int in_stop(const struct audio_stream_in* s) {
    const hal_stream_in* i = (const hal_stream_in*)s;
    if (i->pcm) pcm_stop(i->pcm);
    return 0;
}

int hal_open_input_stream(audio_hal* h, audio_io_handle_t handle, audio_devices_t devices,
                          struct audio_config* config, audio_stream_in_t** in,
                          audio_input_flags_t flags, audio_source_t source) {
    hal_stream_in* i;
    unsigned channels = audio_channel_count_from_in_mask(config->channel_mask);

    (void)flags;
    if (!channels) channels = 1;

    i = calloc(1, sizeof(*i));
    if (!i) return -ENOMEM;
    pthread_mutex_init(&i->lock, NULL);
    i->hal = h;
    i->handle = handle;
    i->device = devices;
    i->source = source;
    i->client_channels = channels;
    i->client_rate = config->sample_rate ? config->sample_rate : AUDIO_PCM_CAPTURE_RATE;
    /* What the link is opened with depends on the device and is worked out in
     * in_path_on_locked(); the client's configuration is what it is converted
     * to (SPEC.md section 4.2). */
    i->cfg.channels = channels;
    i->cfg.rate = i->client_rate;
    i->cfg.period_count = CAPTURE_PERIOD_COUNT;
    i->cfg.format = PCM_FORMAT_S32_LE;

    i->stream.common.get_sample_rate = in_get_sample_rate;
    i->stream.common.set_sample_rate = in_set_sample_rate;
    i->stream.common.get_buffer_size = in_get_buffer_size;
    i->stream.common.get_channels = in_get_channels;
    i->stream.common.get_format = in_get_format;
    i->stream.common.set_format = in_set_format;
    i->stream.common.standby = in_standby;
    i->stream.common.dump = in_dump;
    i->stream.common.set_parameters = in_set_parameters;
    i->stream.common.get_parameters = in_get_parameters;
    i->stream.common.add_audio_effect = in_add_audio_effect;
    i->stream.common.remove_audio_effect = in_remove_audio_effect;
    i->stream.set_gain = in_set_gain;
    i->stream.read = in_read;
    i->stream.get_input_frames_lost = in_get_input_frames_lost;
    i->stream.get_capture_position = in_get_capture_position;
    i->stream.start = in_start;
    i->stream.stop = in_stop;

    pthread_mutex_lock(&h->lock);
    if (in_path_on_locked(i)) {
        pthread_mutex_unlock(&h->lock);
        pthread_mutex_destroy(&i->lock);
        free(i);
        return -ENODEV;
    }
    h->in_device = devices;
    i->next = h->ins;
    h->ins = i;
    pthread_mutex_unlock(&h->lock);

    *in = &i->stream;
    ALOGI("openInputStream devices=%#x rate=%u ch=%u source=%d", devices, i->client_rate,
          channels, source);
    return 0;
}

static int in_standby(struct audio_stream* s) {
    hal_stream_in* i = (hal_stream_in*)s;

    pthread_mutex_lock(&i->lock);
    if (i->pcm) {
        pthread_mutex_lock(&i->hal->lock);
        in_path_off_locked(i);
        pthread_mutex_unlock(&i->hal->lock);
    }
    i->running = false;
    pthread_mutex_unlock(&i->lock);
    return 0;
}

static void in_path_off_locked(hal_stream_in* i) {
    if (i->pcm_borrowed) {
        i->pcm = NULL;
        i->pcm_borrowed = false;
        if (i->hal->speech && i->call_signalled) speech_record_off(i->hal->speech);
        i->call_signalled = false;
        i->running = false;
        return;
    }
    routes_input_off(i->hal, i->device, i->source);
    if (i->pcm) {
        pcm_stop(i->pcm);
        pcm_close(i->pcm);
        i->pcm = NULL;
    }
    i->running = false;
}

/*
 * The configuration the capture link has to be opened with.  The stock capture
 * provider records at 48 kHz stereo whatever the client asked for and hands
 * the framework a resampled, downmixed copy (`PCM open card=0 device=1 dir=in
 * rate=48000 ch=2 fmt=1 period=960 count=4`, SPEC.md section 4.2); the FM I2S
 * capture link is opened at 48 kHz with sixteen-bit frames and eight periods
 * (`device=22 ... fmt=0 period=2048 count=8`, NOTES-playback.md section 10);
 * the BT DAI capture link takes the client's own rate and channel count.
 */
static void in_link_params(hal_stream_in* i, int dev, struct pcm_config* cfg) {
    struct link_caps caps;

    cfg->rate = i->client_rate;
    cfg->channels = i->client_channels;
    cfg->period_count = CAPTURE_PERIOD_COUNT;
    if (dev == AUDIO_PCM_UL1) {
        /* The client's frames come out of this one, so they are converted and
         * not asked for at the link's own rate and format. */
        link_query(AUDIO_PCM_CARD, dev, PCM_IN, &caps);
        cfg->rate = AUDIO_PCM_CAPTURE_RATE;
        cfg->channels = 2;
        cfg->format = caps.s32 ? PCM_FORMAT_S32_LE : PCM_FORMAT_S16_LE;
        /* A 20 ms period, as the capture provider asks for. */
        cfg->period_size = cfg->rate / 50;
        return;
    }
    if (dev == AUDIO_PCM_FM_I2S_CAPTURE) {
        cfg->rate = AUDIO_PCM_CAPTURE_RATE;
        cfg->channels = 2;
        cfg->period_count = FM_CAPTURE_PERIOD_COUNT;
    }
    link_query(AUDIO_PCM_CARD, dev, PCM_IN, &caps);
    cfg->format = caps.s32 ? PCM_FORMAT_S32_LE : PCM_FORMAT_S16_LE;
    cfg->period_size = period_frames(caps.buffer_bytes, bytes_per_frame(cfg), cfg->period_count);
}

static int in_path_on_locked(hal_stream_in* i) {
    audio_hal* h = i->hal;
    struct pcm* pcm;

    if (h->mode == AUDIO_MODE_IN_CALL) {
        /* A capture stream in a call borrows the voice link input and only
         * applies the ADC gain; its read returns 0 bytes (SPEC.md 7). */
        if (!h->call_in || h->call_ending) return -ENODEV;
        volume_apply_capture(h, i->device, i->source);
        i->pcm = h->call_in;
        i->pcm_borrowed = true;
        i->running = true;
        if (h->speech && !i->call_signalled) {
            speech_record_on(h->speech, hal_open_output_device(h));
            i->call_signalled = true;
        }
        return 0;
    }
    i->pcm_borrowed = false;
    in_link_params(i, in_pcm_device(i->device), &i->cfg);
    i->pend_pos = 0;
    i->pend_frames = 0;
    routes_input_on(h, i->device, i->source);
    pcm = pcm_open(AUDIO_PCM_CARD, in_pcm_device(i->device), PCM_IN, &i->cfg);
    if (!pcm || !pcm_is_ready(pcm)) {
        ALOGE("pcm_open(capture, device %d) failed: %s", in_pcm_device(i->device),
              pcm ? pcm_get_error(pcm) : "no memory");
        if (pcm) pcm_close(pcm);
        routes_input_off(h, i->device, i->source);
        return -ENODEV;
    }
    i->pcm = pcm;
    resample_init(&i->rs, i->cfg.rate, i->client_rate);
    i->mic_frames = 0;
    i->mic_gain =
            (int64_t)(65536.0 * pow(10.0, volume_capture_digital_gain(h, i->device, i->source) / 20.0));
    pcm_start(pcm);
    i->running = true;
    return 0;
}

void hal_close_input_stream(audio_hal* h, struct audio_stream_in* s) {
    hal_stream_in* i = (hal_stream_in*)s;
    in_standby(&s->common);
    free(i->period_buf);
    free(i->s16_buf);
    free(i->pend);
    pthread_mutex_lock(&h->lock);
    for (hal_stream_in** pp = &h->ins; *pp; pp = &(*pp)->next) {
        if (*pp == i) {
            *pp = i->next;
            break;
        }
    }
    pthread_mutex_unlock(&h->lock);
    pthread_mutex_destroy(&i->lock);
    free(i);
}

/*
 * The call is over: take the voice link away from the streams that borrowed it
 * before it is closed, so none of them keeps a closed PCM.  Called without
 * h->lock, because a stream's own lock comes first; h->call_ending keeps a
 * stream from borrowing the link again meanwhile.
 */
void hal_release_call_links(audio_hal* h) {
    pthread_mutex_lock(&h->lock);
    h->call_ending = true;
    for (;;) {
        hal_stream_out* o = h->outs;
        hal_stream_in* i = h->ins;

        while (o && !o->pcm_borrowed) o = o->next;
        while (i && !i->pcm_borrowed) i = i->next;
        if (!o && !i) break;
        pthread_mutex_unlock(&h->lock);
        if (o) pthread_mutex_lock(&o->lock);
        if (i) pthread_mutex_lock(&i->lock);
        pthread_mutex_lock(&h->lock);
        if (o && o->pcm_borrowed) out_path_off_locked(o);
        if (i && i->pcm_borrowed) in_path_off_locked(i);
        if (i) pthread_mutex_unlock(&i->lock);
        if (o) pthread_mutex_unlock(&o->lock);
    }
    pthread_mutex_unlock(&h->lock);
}

/* The device of the open output stream, none without one: what the stock HAL
 * chooses the microphone gain by. */
audio_devices_t hal_open_output_device(const audio_hal* h) {
    return h->outs ? h->outs->device : AUDIO_DEVICE_NONE;
}

audio_devices_t hal_suspend_outputs_for_call(audio_hal* h) {
    audio_devices_t dev = AUDIO_DEVICE_NONE;
    for (hal_stream_out* o = h->outs; o; o = o->next) {
        if (!o->pcm || o->pcm_borrowed) continue;
        dev |= o->device;
        out_path_off_locked(o);
    }
    return dev;
}

/*
 * Device-level patch routing (AudioFlinger API 3.0): apply the same path
 * change the stream's set_parameters("routing=") would do, to the stream
 * whose I/O handle the patch names.
 */
int hal_patch_route_output(audio_hal* h, audio_io_handle_t handle, audio_devices_t device) {
    hal_stream_out* o = NULL;
    int rc = 0;

    if (!device) return 0;
    pthread_mutex_lock(&h->lock);
    for (hal_stream_out* p = h->outs; p; p = p->next)
        if (p->handle == handle) {
            o = p;
            break;
        }
    pthread_mutex_unlock(&h->lock);
    if (!o) return 0;

    pthread_mutex_lock(&o->lock);
    pthread_mutex_lock(&h->lock);
    if (o->device == device) {
        pthread_mutex_unlock(&h->lock);
        pthread_mutex_unlock(&o->lock);
        return 0;
    }
    volume_apply_master(h, device, h->master_volume);
    out_path_off_locked(o);
    o->device = device;
    if (out_path_on_locked(o, true)) {
        rc = -ENODEV;
    } else {
        h->out_device = device;
        ALOGI("createAudioPatch routing=%#x", device);
    }
    pthread_mutex_unlock(&h->lock);
    pthread_mutex_unlock(&o->lock);
    return rc;
}

int hal_patch_route_input(audio_hal* h, audio_io_handle_t handle, audio_devices_t device,
                          audio_source_t source) {
    hal_stream_in* i = NULL;
    int rc = 0;

    if (!device) return 0;
    pthread_mutex_lock(&h->lock);
    for (hal_stream_in* p = h->ins; p; p = p->next)
        if (p->handle == handle) {
            i = p;
            break;
        }
    pthread_mutex_unlock(&h->lock);
    if (!i) return 0;

    pthread_mutex_lock(&i->lock);
    pthread_mutex_lock(&h->lock);
    if (i->device == device && i->source == source) {
        pthread_mutex_unlock(&h->lock);
        pthread_mutex_unlock(&i->lock);
        return 0;
    }
    in_path_off_locked(i);
    i->device = device;
    i->source = source;
    if (in_path_on_locked(i))
        rc = -ENODEV;
    else
        h->in_device = device;
    pthread_mutex_unlock(&h->lock);
    pthread_mutex_unlock(&i->lock);
    return rc;
}
