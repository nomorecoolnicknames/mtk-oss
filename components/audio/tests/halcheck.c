// SPDX-License-Identifier: Apache-2.0
/*
 * halcheck: differential driver for the audio HAL.
 * Loads a module by path, opens the device and runs one named scenario in the
 * same sequence AudioFlinger uses.  tests/run.sh compares its step log and the
 * trace from halrec.c between the stock module and the replacement.
 *
 * usage: halcheck <module.so> <scenario>
 */
#define _GNU_SOURCE
#include <math.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <hardware/audio.h>
#include <hardware/hardware.h>
#include <system/audio.h>

static void say(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    putchar('\n');
    fflush(stdout);
}

static const char* dev_name(uint32_t d) {
    static char buf[64];
    switch (d & ~AUDIO_DEVICE_BIT_IN) {
        case AUDIO_DEVICE_OUT_EARPIECE:
            return "EARPIECE";
        case AUDIO_DEVICE_OUT_SPEAKER:
            return "SPEAKER";
        case AUDIO_DEVICE_OUT_WIRED_HEADSET:
            return "WIRED_HEADSET";
        case AUDIO_DEVICE_OUT_WIRED_HEADPHONE:
            return "WIRED_HEADPHONE";
        case AUDIO_DEVICE_OUT_BLUETOOTH_SCO:
            return "BT_SCO";
        case AUDIO_DEVICE_OUT_BLUETOOTH_SCO_HEADSET:
            return "BT_SCO_HEADSET";
        case AUDIO_DEVICE_OUT_BLUETOOTH_SCO_CARKIT:
            return "BT_SCO_CARKIT";
        case AUDIO_DEVICE_OUT_FM:
            return "FM";
        case AUDIO_DEVICE_OUT_TELEPHONY_TX:
            return "TELEPHONY_TX";
        case AUDIO_DEVICE_IN_BUILTIN_MIC:
            return "BUILTIN_MIC";
        case AUDIO_DEVICE_IN_WIRED_HEADSET:
            return "HEADSET_MIC";
        case AUDIO_DEVICE_IN_BACK_MIC:
            return "BACK_MIC";
        case AUDIO_DEVICE_IN_VOICE_CALL:
            return "VOICE_CALL";
        case AUDIO_DEVICE_IN_FM_TUNER:
            return "FM_TUNER";
        case AUDIO_DEVICE_IN_BLUETOOTH_SCO_HEADSET:
            return "BT_SCO_MIC";
    }
    snprintf(buf, sizeof(buf), "%#x", d);
    return buf;
}

static audio_hw_device_t* g_dev;

static int open_stream_out(uint32_t devices, uint32_t rate, uint32_t chans, audio_format_t fmt,
                           audio_output_flags_t flags, audio_stream_out_t** out) {
    struct audio_config cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.sample_rate = rate;
    cfg.channel_mask = audio_channel_out_mask_from_count(chans);
    cfg.format = fmt;
    int rc = g_dev->open_output_stream(g_dev, 0, devices, flags, &cfg, out, NULL);
    say("OPEN_OUT %s rate=%u ch=%u fmt=%#x flags=%#x -> rc=%d rate=%u ch=%#x fmt=%#x",
        dev_name(devices), rate, chans, fmt, flags, rc, cfg.sample_rate, cfg.channel_mask,
        cfg.format);
    return rc;
}

static int open_stream_in(uint32_t devices, uint32_t rate, uint32_t chans, audio_format_t fmt,
                          audio_input_flags_t flags, audio_source_t source,
                          audio_stream_in_t** in) {
    struct audio_config cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.sample_rate = rate;
    cfg.channel_mask = audio_channel_in_mask_from_count(chans);
    cfg.format = fmt;
    int rc = g_dev->open_input_stream(g_dev, 0, devices, &cfg, in, flags, NULL, source);
    say("OPEN_IN %s rate=%u ch=%u fmt=%#x flags=%#x src=%d -> rc=%d rate=%u ch=%#x fmt=%#x",
        dev_name(devices), rate, chans, fmt, flags, source, rc, cfg.sample_rate, cfg.channel_mask,
        cfg.format);
    return rc;
}

static void write_silence(audio_stream_out_t* out, unsigned bytes, unsigned reps) {
    static unsigned char buf[16384];
    for (unsigned r = 0; r < reps; r++) {
        memset(buf, r, sizeof(buf));
        ssize_t n = out->write(out, buf, bytes);
        say("WRITE bytes=%u -> %zd", bytes, n);
    }
}

static void read_frames(audio_stream_in_t* in, unsigned bytes, unsigned reps) {
    static unsigned char buf[16384];
    for (unsigned r = 0; r < reps; r++) {
        ssize_t n = in->read(in, buf, bytes);
        say("READ bytes=%u -> %zd first=%02x", bytes, n, buf[0]);
    }
}

static void read_frames_noval(audio_stream_in_t* in, unsigned bytes, unsigned reps) {
    static unsigned char buf[16384];
    for (unsigned r = 0; r < reps; r++) {
        ssize_t n = in->read(in, buf, bytes);
        say("READ bytes=%u -> %zd", bytes, n);
    }
}

/* A route change on a running stream the way AudioFlinger sends it:
 * set_parameters("routing=<device type>").  The stock HAL's streams leave
 * set_device and get_device NULL (SPEC.md section 4.1). */
static int stream_route(audio_stream_t* s, uint32_t device) {
    char kv[32];
    int rc;
    snprintf(kv, sizeof kv, "routing=%u", (unsigned)device);
    rc = s->set_parameters(s, kv);
    say("set_parameters(\"%s\") -> %d", kv, rc);
    return rc;
}

/* Stream members AudioFlinger can find; NULL is a value here. */
static void say_out_members(const audio_stream_out_t* out, const char* what) {
    say("%s members: get_device=%d set_device=%d set_parameters=%d dump=%d "
        "add_effect=%d set_volume=%d write=%d",
        what, !!out->common.get_device, !!out->common.set_device, !!out->common.set_parameters,
        !!out->common.dump, !!out->common.add_audio_effect, !!out->set_volume, !!out->write);
}

static void say_in_members(const audio_stream_in_t* in, const char* what) {
    say("%s members: get_device=%d set_device=%d set_parameters=%d dump=%d "
        "add_effect=%d set_gain=%d read=%d",
        what, !!in->common.get_device, !!in->common.set_device, !!in->common.set_parameters,
        !!in->common.dump, !!in->common.add_audio_effect, !!in->set_gain, !!in->read);
}

/* -------------------------------------------------------------- full API */
static void say_all_members(const char* side, audio_stream_out_t* o) {
    say("%s out common: get_sample_rate=%d set_sample_rate=%d get_buffer_size=%d "
        "get_channels=%d get_format=%d set_format=%d standby=%d dump=%d "
        "set_parameters=%d get_parameters=%d add_effect=%d remove_effect=%d "
        "get_device=%d set_device=%d",
        side, !!o->common.get_sample_rate, !!o->common.set_sample_rate, !!o->common.get_buffer_size,
        !!o->common.get_channels, !!o->common.get_format, !!o->common.set_format,
        !!o->common.standby, !!o->common.dump, !!o->common.set_parameters,
        !!o->common.get_parameters, !!o->common.add_audio_effect, !!o->common.remove_audio_effect,
        !!o->common.get_device, !!o->common.set_device);
    say("%s out: get_latency=%d set_volume=%d write=%d get_render_position=%d "
        "get_next_write_timestamp=%d get_presentation_position=%d "
        "pause=%d resume=%d flush=%d drain=%d set_callback=%d",
        side, !!o->get_latency, !!o->set_volume, !!o->write, !!o->get_render_position,
        !!o->get_next_write_timestamp, !!o->get_presentation_position, !!o->pause, !!o->resume,
        !!o->flush, !!o->drain, !!o->set_callback);
}

static void say_all_in_members(const char* side, audio_stream_in_t* i) {
    say("%s in common: get_sample_rate=%d set_sample_rate=%d get_buffer_size=%d "
        "get_channels=%d get_format=%d set_format=%d standby=%d dump=%d "
        "set_parameters=%d get_parameters=%d add_effect=%d remove_effect=%d "
        "get_device=%d set_device=%d",
        side, !!i->common.get_sample_rate, !!i->common.set_sample_rate, !!i->common.get_buffer_size,
        !!i->common.get_channels, !!i->common.get_format, !!i->common.set_format,
        !!i->common.standby, !!i->common.dump, !!i->common.set_parameters,
        !!i->common.get_parameters, !!i->common.add_audio_effect, !!i->common.remove_audio_effect,
        !!i->common.get_device, !!i->common.set_device);
    say("%s in: set_gain=%d read=%d get_input_frames_lost=%d", side, !!i->set_gain, !!i->read,
        !!i->get_input_frames_lost);
}

static void sc_api(void) {
    static const struct {
        uint32_t rate;
        uint32_t ch;
        const char* what;
    } cfgs[] = {
            {8000, 1, "8k-mono"},     {8000, 2, "8k-stereo"},     {16000, 1, "16k-mono"},
            {16000, 2, "16k-stereo"}, {44100, 2, "44k-stereo"},   {48000, 2, "48k-stereo"},
            {96000, 2, "96k-stereo"}, {192000, 2, "192k-stereo"},
    };
    audio_stream_out_t* out = NULL;
    audio_stream_in_t* in = NULL;

    /* get_input_buffer_size for each configuration AudioFlinger can ask. */
    for (unsigned k = 0; k < sizeof(cfgs) / sizeof(cfgs[0]); k++) {
        struct audio_config cfg;
        memset(&cfg, 0, sizeof cfg);
        cfg.sample_rate = cfgs[k].rate;
        cfg.channel_mask = audio_channel_in_mask_from_count(cfgs[k].ch);
        cfg.format = AUDIO_FORMAT_PCM_16_BIT;
        say("in_buf %s -> %zu", cfgs[k].what, g_dev->get_input_buffer_size(g_dev, &cfg));
    }

    /* get_microphones (the framework queries the mic characteristics). */
    {
        struct audio_microphone_characteristic_t mics[4];
        size_t n = 4;
        memset(mics, 0, sizeof mics);
        int rc = g_dev->get_microphones ? g_dev->get_microphones(g_dev, mics, &n) : -999;
        say("get_microphones -> rc=%d n=%zu", rc, n);
    }

    /* Audio port / patch queries as AudioPolicyManager makes them. */
    {
        struct audio_port port;
        memset(&port, 0, sizeof port);
        port.id = 1;
        port.role = AUDIO_PORT_ROLE_SINK;
        port.type = AUDIO_PORT_TYPE_DEVICE;
        port.ext.device.hw_module = 0;
        port.ext.device.type = AUDIO_DEVICE_OUT_SPEAKER;
        int rc = g_dev->get_audio_port ? g_dev->get_audio_port(g_dev, &port) : -999;
        say("get_audio_port(device speaker) -> rc=%d name=%s nrates=%u", rc, port.name,
            port.num_sample_rates);
    }
    {
        struct audio_port_config cfg;
        memset(&cfg, 0, sizeof cfg);
        cfg.id = 1;
        cfg.role = AUDIO_PORT_ROLE_SINK;
        cfg.type = AUDIO_PORT_TYPE_DEVICE;
        cfg.config_mask = AUDIO_PORT_CONFIG_GAIN;
        cfg.ext.device.hw_module = 0;
        cfg.ext.device.type = AUDIO_DEVICE_OUT_SPEAKER;
        cfg.gain.mode = AUDIO_GAIN_MODE_JOINT;
        cfg.gain.index = 0;
        cfg.gain.values[0] = 0;
        int rc = g_dev->set_audio_port_config ? g_dev->set_audio_port_config(g_dev, &cfg) : -999;
        say("set_audio_port_config(speaker) -> rc=%d", rc);
    }

    /* Stream member tables of the API AudioFlinger sees. */
    if (open_stream_out(AUDIO_DEVICE_OUT_SPEAKER, 44100, 2, AUDIO_FORMAT_PCM_16_BIT,
                        AUDIO_OUTPUT_FLAG_PRIMARY, &out) == 0 &&
        out) {
        say_all_members("OUT", out);
        if (out->get_render_position) {
            uint32_t frames = 123;
            int rc = out->get_render_position(out, &frames);
            say("get_render_position -> rc=%d frames=%u", rc, frames);
        }
        if (out->get_next_write_timestamp) {
            int64_t ts = 123;
            int rc = out->get_next_write_timestamp(out, &ts);
            say("get_next_write_timestamp -> rc=%d ts=%lld", rc, (long long)ts);
        }
        if (out->get_presentation_position) {
            uint64_t frames = 123;
            struct timespec ts = {77, 88};
            int rc = out->get_presentation_position(out, &frames, &ts);
            say("get_presentation_position -> rc=%d frames=%llu ts=%ld.%09ld", rc,
                (unsigned long long)frames, (long)ts.tv_sec, ts.tv_nsec);
        }
        write_silence(out, 1764, 1);
        if (out->pause) say("out pause -> %d", out->pause(out));
        if (out->drain) say("out drain -> %d", out->drain(out, AUDIO_DRAIN_ALL));
        if (out->flush) say("out flush -> %d", out->flush(out));
        if (out->resume) say("out resume -> %d", out->resume(out));
        say("out set_format(16) -> %d",
            out->common.set_format(&out->common, AUDIO_FORMAT_PCM_16_BIT));
        say("out set_format(8) -> %d",
            out->common.set_format(&out->common, AUDIO_FORMAT_PCM_8_BIT));
        say("out set_format(24) -> %d",
            out->common.set_format(&out->common, AUDIO_FORMAT_PCM_24_BIT_PACKED));
        say("out set_sample_rate(48000) -> %d", out->common.set_sample_rate(&out->common, 48000));
        say("out get_format after -> %#x rate -> %u", out->common.get_format(&out->common),
            out->common.get_sample_rate(&out->common));
        {
            static const char* const keys[] = {"routing", "foo", "a=1;b=2"};
            for (unsigned k = 0; k < sizeof(keys) / sizeof(keys[0]); k++) {
                char* v = out->common.get_parameters(&out->common, keys[k]);
                say("out get_parameters(%s) -> \"%s\"", keys[k], v ? v : "(null)");
                free(v);
            }
        }
        say("standby -> %d", out->common.standby(&out->common));
        g_dev->close_output_stream(g_dev, out);
        say("CLOSE_OUT");
    }
    (void)in;
}

/* Output patch as AudioFlinger's PlaybackThread::createAudioPatch_l() sends it:
 * one mix source and one device sink, no stream set_parameters("routing="). */
static void make_out_patch(struct audio_patch* p, audio_patch_handle_t* handle, uint32_t device) {
    memset(p, 0, sizeof *p);
    p->id = *handle;
    p->num_sources = 1;
    p->sources[0].id = 1;
    p->sources[0].role = AUDIO_PORT_ROLE_SOURCE;
    p->sources[0].type = AUDIO_PORT_TYPE_MIX;
    p->sources[0].config_mask = AUDIO_PORT_CONFIG_ALL;
    p->sources[0].sample_rate = 44100;
    p->sources[0].channel_mask = AUDIO_CHANNEL_OUT_STEREO;
    p->sources[0].format = AUDIO_FORMAT_PCM_16_BIT;
    p->sources[0].ext.mix.hw_module = 0;
    p->sources[0].ext.mix.handle = 0;
    p->sources[0].ext.mix.usecase.stream = AUDIO_STREAM_MUSIC;
    p->num_sinks = 1;
    p->sinks[0].id = 2;
    p->sinks[0].role = AUDIO_PORT_ROLE_SINK;
    p->sinks[0].type = AUDIO_PORT_TYPE_DEVICE;
    p->sinks[0].config_mask = AUDIO_PORT_CONFIG_ALL;
    p->sinks[0].sample_rate = 44100;
    p->sinks[0].channel_mask = AUDIO_CHANNEL_OUT_STEREO;
    p->sinks[0].format = AUDIO_FORMAT_PCM_16_BIT;
    p->sinks[0].ext.device.hw_module = 0;
    p->sinks[0].ext.device.type = device;
    p->sinks[0].ext.device.address[0] = 0;
}

static void sc_a11_patch(void) {
    audio_stream_out_t* out = NULL;
    struct audio_patch p;
    audio_patch_handle_t h = AUDIO_PATCH_HANDLE_NONE;
    if (open_stream_out(AUDIO_DEVICE_OUT_SPEAKER, 44100, 2, AUDIO_FORMAT_PCM_16_BIT,
                        AUDIO_OUTPUT_FLAG_PRIMARY, &out) ||
        !out)
        return;
    write_silence(out, 1764, 1);
    make_out_patch(&p, &h, AUDIO_DEVICE_OUT_WIRED_HEADSET);
    say("createAudioPatch(speaker->headset) -> %d handle=%d",
        g_dev->create_audio_patch(g_dev, p.num_sources, p.sources, p.num_sinks, p.sinks, &h), h);
    write_silence(out, 1764, 1);
    {
        audio_patch_handle_t h2 = AUDIO_PATCH_HANDLE_NONE;
        make_out_patch(&p, &h2, AUDIO_DEVICE_OUT_SPEAKER);
        say("createAudioPatch(headset->speaker) -> %d handle=%d",
            g_dev->create_audio_patch(g_dev, p.num_sources, p.sources, p.num_sinks, p.sinks, &h2),
            h2);
        write_silence(out, 1764, 1);
        say("releaseAudioPatch(%d) -> %d", h2, g_dev->release_audio_patch(g_dev, h2));
    }
    say("releaseAudioPatch(%d) -> %d", h, g_dev->release_audio_patch(g_dev, h));
    say("standby -> %d", out->common.standby(&out->common));
    g_dev->close_output_stream(g_dev, out);
    say("CLOSE_OUT");
}

/* ------------------------------------------------------------------ scenarios */

static void sc_device(void) {
    if (g_dev->init_check)
        say("init_check -> %d", g_dev->init_check(g_dev));
    else
        say("init_check -> NULL");
    if (g_dev->get_supported_devices)
        say("get_supported_devices -> %#x", g_dev->get_supported_devices(g_dev));
    else
        say("get_supported_devices -> NULL");
    if (g_dev->dump)
        say("dump -> %d", g_dev->dump(g_dev, 2));
    else
        say("dump -> NULL");
}

static void sc_play_speaker(void) {
    audio_stream_out_t* out = NULL;
    if (open_stream_out(AUDIO_DEVICE_OUT_SPEAKER, 44100, 2, AUDIO_FORMAT_PCM_16_BIT,
                        AUDIO_OUTPUT_FLAG_PRIMARY, &out) ||
        !out)
        return;
    say("out rate=%u buf=%zu ch=%#x fmt=%#x latency=%u", out->common.get_sample_rate(&out->common),
        out->common.get_buffer_size(&out->common), out->common.get_channels(&out->common),
        out->common.get_format(&out->common), out->get_latency(out));
    if (out->set_volume)
        say("set_volume(0.5,0.5) -> %d", out->set_volume(out, 0.5f, 0.5f));
    else
        say("set_volume -> NULL");
    write_silence(out, 1764, 2);
    say("standby -> %d", out->common.standby(&out->common));
    g_dev->close_output_stream(g_dev, out);
    say("CLOSE_OUT");
}

static void sc_play_headset(void) {
    audio_stream_out_t* out = NULL;
    if (open_stream_out(AUDIO_DEVICE_OUT_WIRED_HEADSET, 48000, 2, AUDIO_FORMAT_PCM_16_BIT,
                        AUDIO_OUTPUT_FLAG_PRIMARY, &out) ||
        !out)
        return;
    say("out rate=%u buf=%zu latency=%u", out->common.get_sample_rate(&out->common),
        out->common.get_buffer_size(&out->common), out->get_latency(out));
    write_silence(out, 1920, 2);
    say("standby -> %d", out->common.standby(&out->common));
    g_dev->close_output_stream(g_dev, out);
    say("CLOSE_OUT");
}

static void sc_capture(void) {
    audio_stream_in_t* in = NULL;
    if (open_stream_in(AUDIO_DEVICE_IN_BUILTIN_MIC, 8000, 1, AUDIO_FORMAT_PCM_16_BIT, 0,
                       AUDIO_SOURCE_DEFAULT, &in) == 0 &&
        in) {
        say_in_members(in, "in");
        say("in buf=%zu ch=%#x fmt=%#x", in->common.get_buffer_size(&in->common),
            in->common.get_channels(&in->common), in->common.get_format(&in->common));
        read_frames(in, 320, 2);
        say("in get_input_frames_lost -> %d", in->get_input_frames_lost(in));
        say("in set_gain(0.5) -> %d", in->set_gain(in, 0.5f));
        say("in set_format(16) -> %d", in->common.set_format(&in->common, AUDIO_FORMAT_PCM_16_BIT));
        say("in set_format(8) -> %d", in->common.set_format(&in->common, AUDIO_FORMAT_PCM_8_BIT));
        say("in set_format(24) -> %d",
            in->common.set_format(&in->common, AUDIO_FORMAT_PCM_24_BIT_PACKED));
        say("in set_sample_rate(48000) -> %d", in->common.set_sample_rate(&in->common, 48000));
        say("in get_format after -> %#x rate -> %u", in->common.get_format(&in->common),
            in->common.get_sample_rate(&in->common));
        {
            static const char* const keys[] = {"routing", "foo"};
            for (unsigned k = 0; k < sizeof(keys) / sizeof(keys[0]); k++) {
                char* v = in->common.get_parameters(&in->common, keys[k]);
                say("in get_parameters(%s) -> \"%s\"", keys[k], v ? v : "(null)");
                free(v);
            }
        }
        /* AudioFlinger stands a stream by before closing it; the stock HAL's
         * device teardown hangs off standby, not close. */
        say("standby -> %d", in->common.standby(&in->common));
        g_dev->close_input_stream(g_dev, in);
        say("CLOSE_IN");
    }
    in = NULL;
    if (open_stream_in(AUDIO_DEVICE_IN_WIRED_HEADSET, 16000, 1, AUDIO_FORMAT_PCM_16_BIT, 0,
                       AUDIO_SOURCE_MIC, &in) == 0 &&
        in) {
        read_frames(in, 640, 2);
        say("standby -> %d", in->common.standby(&in->common));
        g_dev->close_input_stream(g_dev, in);
        say("CLOSE_IN");
    }
}

static void sc_volume(void) {
    static const float steps[] = {0.0f, 0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f, 0.9f, 1.0f};
    for (unsigned i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        if (g_dev->set_master_volume)
            say("set_master_volume(%.1f) -> %d", steps[i],
                g_dev->set_master_volume(g_dev, steps[i]));
        else
            say("set_master_volume -> NULL");
    }
    if (g_dev->get_master_volume) {
        float v = -1;
        int rc = g_dev->get_master_volume(g_dev, &v);
        say("get_master_volume -> rc=%d v=%.3f", rc, v);
    } else {
        say("get_master_volume -> NULL");
    }
    if (g_dev->set_master_mute)
        say("set_master_mute(1) -> %d", g_dev->set_master_mute(g_dev, true));
    else
        say("set_master_mute -> NULL");
}

static void sc_mode(void) {
    static const struct {
        audio_mode_t mode;
        const char* what;
    } modes[] = {
            {AUDIO_MODE_NORMAL, "NORMAL"},   {AUDIO_MODE_RINGTONE, "RINGTONE"},
            {AUDIO_MODE_IN_CALL, "IN_CALL"}, {AUDIO_MODE_IN_COMMUNICATION, "IN_COMMUNICATION"},
            {AUDIO_MODE_NORMAL, "NORMAL"},
    };
    for (unsigned i = 0; i < sizeof(modes) / sizeof(modes[0]); i++)
        say("set_mode(%s) -> %d", modes[i].what, g_dev->set_mode(g_dev, modes[i].mode));
}

static void sc_params(void) {
    static const char* const keys[] = {
            "screen_state=on",      "screen_state=off",   "tty_mode=0",  "HACSetting=OFF",
            "A2dpSuspended=false",  "bt_headset_nrec=on", "BT_SCO=on",   "bt_samplerate=8000",
            "hfp_volume=8",         "routing=0",          "fm_volume=5", "bessound_hd_mtk=0",
            "BessLoudnessStatus=0", "Volume=0.5",
    };
    for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
        say("set_parameters(\"%s\") -> %d", keys[i], g_dev->set_parameters(g_dev, keys[i]));
    if (g_dev->get_parameters) {
        char* s = g_dev->get_parameters(g_dev, "tty_mode");
        say("get_parameters(tty_mode) -> %s", s ? s : "(null)");
        free(s);
    }
}

static void sc_play_fm(void) {
    audio_stream_out_t* out = NULL;
    if (open_stream_out(AUDIO_DEVICE_OUT_FM, 48000, 2, AUDIO_FORMAT_PCM_16_BIT,
                        AUDIO_OUTPUT_FLAG_DIRECT, &out) == 0 &&
        out) {
        write_silence(out, 1920, 2);
        say("standby -> %d", out->common.standby(&out->common));
        g_dev->close_output_stream(g_dev, out);
        say("CLOSE_OUT");
    }
    audio_stream_in_t* in = NULL;
    if (open_stream_in(AUDIO_DEVICE_IN_FM_TUNER, 48000, 2, AUDIO_FORMAT_PCM_16_BIT, 0,
                       AUDIO_SOURCE_FM_TUNER, &in) == 0 &&
        in) {
        read_frames(in, 1920, 2);
        say("standby -> %d", in->common.standby(&in->common));
        g_dev->close_input_stream(g_dev, in);
        say("CLOSE_IN");
    }
}

static void sc_play_bt(void) {
    audio_stream_out_t* out = NULL;
    if (open_stream_out(AUDIO_DEVICE_OUT_BLUETOOTH_SCO_HEADSET, 8000, 1, AUDIO_FORMAT_PCM_16_BIT,
                        AUDIO_OUTPUT_FLAG_DIRECT, &out) == 0 &&
        out) {
        write_silence(out, 160, 2);
        say("standby -> %d", out->common.standby(&out->common));
        g_dev->close_output_stream(g_dev, out);
        say("CLOSE_OUT");
    }
    audio_stream_in_t* in = NULL;
    if (open_stream_in(AUDIO_DEVICE_IN_BLUETOOTH_SCO_HEADSET, 8000, 1, AUDIO_FORMAT_PCM_16_BIT, 0,
                       AUDIO_SOURCE_VOICE_COMMUNICATION, &in) == 0 &&
        in) {
        read_frames(in, 160, 2);
        say("standby -> %d", in->common.standby(&in->common));
        g_dev->close_input_stream(g_dev, in);
        say("CLOSE_IN");
    }
}

static void sc_call(void) {
    say("set_mode(IN_CALL) -> %d", g_dev->set_mode(g_dev, AUDIO_MODE_IN_CALL));
    if (g_dev->set_voice_volume) {
        for (int i = 0; i <= 10; i++)
            say("set_voice_volume(%.1f) -> %d", i / 10.0f,
                g_dev->set_voice_volume(g_dev, i / 10.0f));
    }
    if (g_dev->set_mic_mute) {
        bool st = false;
        say("set_mic_mute(1) -> %d", g_dev->set_mic_mute(g_dev, true));
        if (g_dev->get_mic_mute)
            say("get_mic_mute -> %d state=%d", g_dev->get_mic_mute(g_dev, &st), st);
        say("set_mic_mute(0) -> %d", g_dev->set_mic_mute(g_dev, false));
    }
    audio_stream_out_t* out = NULL;
    /* The stream a call uses: 16 kHz stereo; the stock HAL refuses 8000 Hz
     * mono with -EINVAL (scenario call_reject). */
    if (open_stream_out(AUDIO_DEVICE_OUT_EARPIECE, 16000, 2, AUDIO_FORMAT_PCM_16_BIT,
                        AUDIO_OUTPUT_FLAG_DIRECT, &out) == 0 &&
        out) {
        write_silence(out, 640, 2);
        say("standby -> %d", out->common.standby(&out->common));
        g_dev->close_output_stream(g_dev, out);
        say("CLOSE_OUT");
    }
    audio_stream_in_t* in = NULL;
    if (open_stream_in(AUDIO_DEVICE_IN_VOICE_CALL, 8000, 1, AUDIO_FORMAT_PCM_16_BIT, 0,
                       AUDIO_SOURCE_VOICE_CALL, &in) == 0 &&
        in) {
        read_frames(in, 320, 2);
        say("standby -> %d", in->common.standby(&in->common));
        g_dev->close_input_stream(g_dev, in);
        say("CLOSE_IN");
    }
    say("set_mode(NORMAL) -> %d", g_dev->set_mode(g_dev, AUDIO_MODE_NORMAL));
}

/* ------------------------------------------------------- volume and gain */

/*
 * The device-level volume.  AudioFlinger sends 0.0..1.0 in its own steps; the
 * sweep is fine enough (1/100) to show every distinct gain the HAL selects, so
 * the two sides can be compared value for value, not just at 0.1 steps.
 */
static void sc_master_sweep(void) {
    for (int i = 0; i <= 100; i++) {
        if (!g_dev->set_master_volume) break;
        say("set_master_volume(%.2f) -> %d", i / 100.0f,
            g_dev->set_master_volume(g_dev, i / 100.0f));
    }
}

/* The master volume with a stream open on one device: the mapping is per
 * device, and the HAL uses the device of the current stream. */
static void master_sweep_dev(uint32_t dev, const char* what) {
    audio_stream_out_t* out = NULL;
    if (open_stream_out(dev, 44100, 2, AUDIO_FORMAT_PCM_16_BIT, AUDIO_OUTPUT_FLAG_PRIMARY, &out) ||
        !out) {
        say("no stream on %s", what);
        return;
    }
    write_silence(out, 1764, 1);
    for (int i = 0; i <= 100; i++) {
        if (!g_dev->set_master_volume) break;
        say("set_master_volume(%s, %.2f) -> %d", what, i / 100.0f,
            g_dev->set_master_volume(g_dev, i / 100.0f));
    }
    say("standby -> %d", out->common.standby(&out->common));
    g_dev->close_output_stream(g_dev, out);
    say("CLOSE_OUT %s", what);
}

static void sc_master_speaker(void) {
    master_sweep_dev(AUDIO_DEVICE_OUT_SPEAKER, "SPEAKER");
}
static void sc_master_headset(void) {
    master_sweep_dev(AUDIO_DEVICE_OUT_WIRED_HEADSET, "HEADSET");
}
static void sc_master_earpiece(void) {
    master_sweep_dev(AUDIO_DEVICE_OUT_EARPIECE, "EARPIECE");
}

/* The voice volume, with a stream open on the device whose gain it changes:
 * the mapping is per-device, so the device has to be the current one. */
static void voice_sweep(uint32_t dev, const char* what) {
    audio_stream_out_t* out = NULL;

    say("set_mode(IN_CALL) -> %d", g_dev->set_mode(g_dev, AUDIO_MODE_IN_CALL));
    /* A call stream is 16000 Hz stereo; the sweep compares gains rather than
     * the rejected 8000 Hz mono open (scenario call_reject). */
    if (open_stream_out(dev, 16000, 2, AUDIO_FORMAT_PCM_16_BIT, AUDIO_OUTPUT_FLAG_DIRECT, &out) ||
        !out) {
        say("no stream on %s", what);
    } else {
        write_silence(out, 640, 1);
        for (int i = 0; i <= 100; i++) {
            if (!g_dev->set_voice_volume) break;
            say("set_voice_volume(%s, %.2f) -> %d", what, i / 100.0f,
                g_dev->set_voice_volume(g_dev, i / 100.0f));
        }
        /* And the same sweep again after a standby, which tears the path down
         * and must not leave a louder gain behind. */
        say("standby -> %d", out->common.standby(&out->common));
        say("set_voice_volume(%s, 1.00) after standby -> %d", what,
            g_dev->set_voice_volume(g_dev, 1.0f));
        g_dev->close_output_stream(g_dev, out);
    }
    say("set_mode(NORMAL) -> %d", g_dev->set_mode(g_dev, AUDIO_MODE_NORMAL));
}

static void sc_voice_earpiece(void) {
    voice_sweep(AUDIO_DEVICE_OUT_EARPIECE, "EARPIECE");
}
static void sc_voice_speaker(void) {
    voice_sweep(AUDIO_DEVICE_OUT_SPEAKER, "SPEAKER");
}
static void sc_voice_headset(void) {
    voice_sweep(AUDIO_DEVICE_OUT_WIRED_HEADSET, "HEADSET");
}

/* The microphone gain: SetCaptureGain depends on mode and source, so the same
 * stream is opened with each source the ROM uses, plus the per-stream set_gain
 * AudioFlinger calls for AGC. */
static void mic_case(uint32_t dev, audio_source_t source, const char* what, bool gain) {
    audio_stream_in_t* in = NULL;
    if (open_stream_in(dev, 16000, 1, AUDIO_FORMAT_PCM_16_BIT, 0, source, &in) || !in) {
        say("no input on %s", what);
        return;
    }
    read_frames(in, 320, 1);
    if (gain && in->set_gain) {
        for (int i = 0; i <= 10; i++)
            say("set_gain(%s, %.1f) -> %d", what, i / 10.0f, in->set_gain(in, i / 10.0f));
    }
    say("standby -> %d", in->common.standby(&in->common));
    g_dev->close_input_stream(g_dev, in);
    say("CLOSE_IN %s", what);
}

/* What a client gets from the microphone: the level of the tone the emulated
 * link carries, per channel, once the stream has settled. */
static void level_case(uint32_t dev, unsigned rate, unsigned chans, audio_source_t source,
                       const char* what) {
    static int16_t buf[8192];
    audio_stream_in_t* in = NULL;
    double re[2] = {0, 0}, im[2] = {0, 0}, sum[2] = {0, 0};
    unsigned total = rate, done = 0, n = 0;
    int peak = 0;

    if (open_stream_in(dev, rate, chans, AUDIO_FORMAT_PCM_16_BIT, 0, source, &in) || !in) return;
    while (done < total) {
        ssize_t got = in->read(in, buf, rate / 50 * chans * 2);
        if (got <= 0) break;
        for (unsigned f = 0; f < got / 2 / chans; f++, done++) {
            if (done < total / 2) {
                int v = abs(buf[f * chans]);
                if (v > peak) peak = v;
                continue;
            }
            for (unsigned c = 0; c < chans; c++) {
                double v = buf[f * chans + c];
                re[c] += v * cos(2 * M_PI * 1000.0 * done / rate);
                im[c] += v * sin(2 * M_PI * 1000.0 * done / rate);
                sum[c] += v;
            }
            n++;
        }
    }
    for (unsigned c = 0; c < chans && n; c++)
        say("LEVEL %s ch%u tone=%.1f dc=%.0f", what, c,
            20 * log10((2 * hypot(re[c], im[c]) / n + 0.01) / 32768), sum[c] / n);
    say("START %s peak=%d", what, peak);
    say("standby -> %d", in->common.standby(&in->common));
    g_dev->close_input_stream(g_dev, in);
    say("CLOSE_IN %s", what);
}

static void sc_capture_level(void) {
    level_case(AUDIO_DEVICE_IN_BUILTIN_MIC, 48000, 2, AUDIO_SOURCE_MIC, "MIC/48000/2");
    level_case(AUDIO_DEVICE_IN_BUILTIN_MIC, 44100, 1, AUDIO_SOURCE_MIC, "MIC/44100/1");
    level_case(AUDIO_DEVICE_IN_BUILTIN_MIC, 16000, 1, AUDIO_SOURCE_VOICE_RECOGNITION, "RECOG/16000/1");
    level_case(AUDIO_DEVICE_IN_BUILTIN_MIC, 48000, 1, AUDIO_SOURCE_CAMCORDER, "CAMCORDER/48000/1");
    level_case(AUDIO_DEVICE_IN_WIRED_HEADSET, 16000, 1, AUDIO_SOURCE_MIC, "HEADSET/16000/1");
}

static void sc_mic_gain(void) {
    mic_case(AUDIO_DEVICE_IN_BUILTIN_MIC, AUDIO_SOURCE_DEFAULT, "BUILTIN/DEFAULT", true);
    mic_case(AUDIO_DEVICE_IN_BUILTIN_MIC, AUDIO_SOURCE_MIC, "BUILTIN/MIC", false);
    mic_case(AUDIO_DEVICE_IN_WIRED_HEADSET, AUDIO_SOURCE_MIC, "HEADSET_MIC/MIC", false);
    mic_case(AUDIO_DEVICE_IN_BUILTIN_MIC, AUDIO_SOURCE_VOICE_COMMUNICATION, "BUILTIN/VOIP", false);
    mic_case(AUDIO_DEVICE_IN_BACK_MIC, AUDIO_SOURCE_CAMCORDER, "BACK_MIC/CAMCORDER", false);
    say("set_mode(IN_CALL) -> %d", g_dev->set_mode(g_dev, AUDIO_MODE_IN_CALL));
    mic_case(AUDIO_DEVICE_IN_VOICE_CALL, AUDIO_SOURCE_VOICE_CALL, "VOICE_CALL", false);
    mic_case(AUDIO_DEVICE_IN_BUILTIN_MIC, AUDIO_SOURCE_DEFAULT, "BUILTIN/IN_CALL", false);
    say("set_mode(NORMAL) -> %d", g_dev->set_mode(g_dev, AUDIO_MODE_NORMAL));
}

/* ------------------------------------------------------------ route change */

/*
 * A route change on a running stream: what AudioFlinger does on a headset
 * plug-in and on a plug-out.  The order of the amplifier write, the path write
 * and the PCM operation is what decides whether a pop is audible, so the
 * recorder keeps the order and the timestamps.
 */
static void sc_route_change(void) {
    audio_stream_out_t* out = NULL;
    if (open_stream_out(AUDIO_DEVICE_OUT_SPEAKER, 44100, 2, AUDIO_FORMAT_PCM_16_BIT,
                        AUDIO_OUTPUT_FLAG_PRIMARY, &out) ||
        !out)
        return;
    say_out_members(out, "out");
    write_silence(out, 1764, 2);
    stream_route(&out->common, AUDIO_DEVICE_OUT_WIRED_HEADSET);
    write_silence(out, 1764, 1);
    stream_route(&out->common, AUDIO_DEVICE_OUT_SPEAKER);
    write_silence(out, 1764, 1);
    stream_route(&out->common, AUDIO_DEVICE_OUT_EARPIECE);
    write_silence(out, 1764, 1);
    /* "routing=0" is what AudioFlinger sends when it releases the patch
     * (Threads.cpp:4313). */
    stream_route(&out->common, 0);
    say("standby -> %d", out->common.standby(&out->common));
    g_dev->close_output_stream(g_dev, out);
    say("CLOSE_OUT");
}

/* --------------------------------------------------------- several clients */

static void sc_two_streams(void) {
    audio_stream_out_t *a = NULL, *b = NULL;
    if (open_stream_out(AUDIO_DEVICE_OUT_SPEAKER, 44100, 2, AUDIO_FORMAT_PCM_16_BIT,
                        AUDIO_OUTPUT_FLAG_PRIMARY, &a) ||
        !a)
        return;
    if (open_stream_out(AUDIO_DEVICE_OUT_WIRED_HEADSET, 48000, 2, AUDIO_FORMAT_PCM_16_BIT,
                        AUDIO_OUTPUT_FLAG_PRIMARY, &b) ||
        !b) {
        g_dev->close_output_stream(g_dev, a);
        return;
    }
    write_silence(a, 1764, 1);
    write_silence(b, 1920, 1);
    say("close b");
    g_dev->close_output_stream(g_dev, b);
    write_silence(a, 1764, 1);
    say("standby a -> %d", a->common.standby(&a->common));
    g_dev->close_output_stream(g_dev, a);
    say("CLOSE_OUT");
}

/* capture while playback runs: two PCM devices at once, the case where a HAL
 * that keeps one global path switches the speaker off under the recorder. */
static void sc_capture_playback(void) {
    audio_stream_out_t* out = NULL;
    audio_stream_in_t* in = NULL;
    if (open_stream_out(AUDIO_DEVICE_OUT_SPEAKER, 44100, 2, AUDIO_FORMAT_PCM_16_BIT,
                        AUDIO_OUTPUT_FLAG_PRIMARY, &out) ||
        !out)
        return;
    if (open_stream_in(AUDIO_DEVICE_IN_BUILTIN_MIC, 16000, 1, AUDIO_FORMAT_PCM_16_BIT, 0,
                       AUDIO_SOURCE_CAMCORDER, &in) ||
        !in) {
        g_dev->close_output_stream(g_dev, out);
        return;
    }
    for (int i = 0; i < 3; i++) {
        write_silence(out, 1764, 1);
        read_frames(in, 640, 1);
    }
    say("standby -> %d", in->common.standby(&in->common));
    g_dev->close_input_stream(g_dev, in);
    say("CLOSE_IN");
    write_silence(out, 1764, 1);
    g_dev->close_output_stream(g_dev, out);
    say("CLOSE_OUT");
}

/* ------------------------------------------------------------- error paths */

/*
 * pcm_write/pcm_read fail: $HALREC_FAULT_WRITE / $HALREC_FAULT_READ make the
 * recorder return EPIPE (underrun, as tinyalsa reports a broken pipe) or
 * EBADFD (the stream was stopped underneath us) at a chosen call.  A HAL that
 * carries on writing to a dead stream, or that returns 0 for a failed write,
 * shows up here, and the recorder's exit line counts PCMs left open.
 */
static void sc_faults(void) {
    audio_stream_out_t* out = NULL;
    if (open_stream_out(AUDIO_DEVICE_OUT_SPEAKER, 44100, 2, AUDIO_FORMAT_PCM_16_BIT,
                        AUDIO_OUTPUT_FLAG_PRIMARY, &out) ||
        !out)
        return;
    write_silence(out, 1764, 6); /* 2nd EPIPE, 4th EBADFD, then recovery */
    say("standby -> %d", out->common.standby(&out->common));
    g_dev->close_output_stream(g_dev, out);
    say("CLOSE_OUT");

    audio_stream_in_t* in = NULL;
    if (open_stream_in(AUDIO_DEVICE_IN_BUILTIN_MIC, 16000, 1, AUDIO_FORMAT_PCM_16_BIT, 0,
                       AUDIO_SOURCE_DEFAULT, &in) ||
        !in)
        return;
    read_frames_noval(in, 320, 5); /* 1st EBADFD, 3rd EPIPE, then recovery */
    say("standby -> %d", in->common.standby(&in->common));
    g_dev->close_input_stream(g_dev, in);
    say("CLOSE_IN");
}

/*
 * standby() from one thread while another is writing: AudioFlinger does this
 * on a suspend.  The point is that neither call deadlocks and that the write
 * that was in flight neither writes to a closed PCM nor leaks it.
 */
static pthread_mutex_t g_writer_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_writer_cond = PTHREAD_COND_INITIALIZER;
static int g_writes_done;

static void* writer_thread(void* arg) {
    audio_stream_out_t* out = arg;
    unsigned char buf[1764];
    memset(buf, 0x5a, sizeof buf);
    for (int i = 0; i < 200; i++) {
        ssize_t n = out->write(out, buf, sizeof buf);
        if (n < 0) say("  writer write -> %zd (stopped)", n);
        pthread_mutex_lock(&g_writer_lock);
        g_writes_done++;
        pthread_cond_broadcast(&g_writer_cond);
        pthread_mutex_unlock(&g_writer_lock);
    }
    return NULL;
}

/*
 * Calibration for the wall-clock limit on a call: qemu on a loaded machine
 * slows down all guest CPU work, so the harness measures its own wall/CPU
 * ratio over a fixed CPU-bound loop and scales the limit by it.  On a quiet
 * machine the ratio is ~1 and the 10 s behaviour limit is unchanged; a real
 * regression that waits too long still fails on a quiet run.
 */
static void sc_calibrate(void) {
    struct timespec w0, w1, c0, c1;
    volatile unsigned long x = 0;
    long long wall_us, cpu_us;
    long factor;

    clock_gettime(CLOCK_MONOTONIC, &w0);
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c0);
    do {
        for (unsigned long i = 0; i < 2000000; i++) x = x * 1664525u + 1013904223u;
        clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c1);
        cpu_us =
                (long long)(c1.tv_sec - c0.tv_sec) * 1000000LL + (c1.tv_nsec - c0.tv_nsec) / 1000LL;
    } while (cpu_us < 100000);
    (void)x;
    clock_gettime(CLOCK_MONOTONIC, &w1);
    wall_us = (long long)(w1.tv_sec - w0.tv_sec) * 1000000LL + (w1.tv_nsec - w0.tv_nsec) / 1000LL;
    factor = (long)((wall_us * 100 + cpu_us - 1) / cpu_us);
    if (factor < 100) factor = 100;
    say("CAL_FACTOR %ld", factor);
    say("CAL_WALL_US %lld CAL_CPU_US %lld", wall_us, cpu_us);
}

/* A call whose modem misbehaves, then playback: the call must end and
 * ordinary playback work afterwards.  $HALREC_ACK and $HALREC_CCCI_ERR choose
 * the modem behaviour (tests/halrec.c). */
static void sc_ack_play(void) {
    struct timespec t0, t1;
    audio_stream_out_t* out = NULL;
    long ms;

    clock_gettime(CLOCK_MONOTONIC, &t0);
    say("set_mode(IN_CALL) -> %d", g_dev->set_mode(g_dev, AUDIO_MODE_IN_CALL));
    if (open_stream_out(AUDIO_DEVICE_OUT_EARPIECE, 16000, 2, AUDIO_FORMAT_PCM_16_BIT,
                        AUDIO_OUTPUT_FLAG_DIRECT, &out) == 0 &&
        out) {
        write_silence(out, 640, 1);
        g_dev->close_output_stream(g_dev, out);
    }
    say("set_mode(NORMAL) -> %d", g_dev->set_mode(g_dev, AUDIO_MODE_NORMAL));
    clock_gettime(CLOCK_MONOTONIC, &t1);
    ms = (t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000;
    say("CALL_MS %ld", ms);
    /* And then a plain speaker stream: if a stuck speech port left the lock
     * held or the path half on, this is where it shows. */
    if (open_stream_out(AUDIO_DEVICE_OUT_SPEAKER, 44100, 2, AUDIO_FORMAT_PCM_16_BIT,
                        AUDIO_OUTPUT_FLAG_PRIMARY, &out) == 0 &&
        out) {
        write_silence(out, 1764, 2);
        g_dev->close_output_stream(g_dev, out);
        say("CLOSE_OUT");
    }
}

static void sc_standby_write(void) {
    audio_stream_out_t* out = NULL;
    pthread_t th;
    int done;

    if (open_stream_out(AUDIO_DEVICE_OUT_SPEAKER, 44100, 2, AUDIO_FORMAT_PCM_16_BIT,
                        AUDIO_OUTPUT_FLAG_PRIMARY, &out) ||
        !out)
        return;
    write_silence(out, 1764, 1);
    pthread_mutex_lock(&g_writer_lock);
    g_writes_done = 0;
    pthread_mutex_unlock(&g_writer_lock);
    if (pthread_create(&th, NULL, writer_thread, out)) {
        say("no thread");
        g_dev->close_output_stream(g_dev, out);
        return;
    }
    /* Wait until the writer is actually running instead of sleeping for a
     * fixed time: on a loaded machine 20 ms can expire before the writer
     * thread is scheduled, and then the two sides do not test the same
     * interleaving. */
    pthread_mutex_lock(&g_writer_lock);
    while (g_writes_done < 1) pthread_cond_wait(&g_writer_cond, &g_writer_lock);
    pthread_mutex_unlock(&g_writer_lock);
    say("standby -> %d", out->common.standby(&out->common));
    /* The stock AudioALSAStreamOut::write() retries while standby() holds the
     * stream lock (blob log "write, free CPU, mLockCount 1, tryCount N";
     * SPEC.md section 5), so whether its remaining
     * writes land before or after the standby is the scheduler's choice; every
     * write is the same buffer.  Let the writer finish, then one explicit
     * write brings the path up before the second standby, so that teardown is
     * not racing a reopen. */
    pthread_join(th, NULL);
    pthread_mutex_lock(&g_writer_lock);
    done = g_writes_done;
    pthread_mutex_unlock(&g_writer_lock);
    say("writes done=%d", done);
    write_silence(out, 1764, 1);
    say("standby again -> %d", out->common.standby(&out->common));
    for (int i = 0; i < 5; i++) write_silence(out, 1764, 1);
    g_dev->close_output_stream(g_dev, out);
    say("CLOSE_OUT");
}

/* ---------------------------------------------------------------- call */

/*
 * A call in the ways AudioFlinger uses it: enter, route changes while the call
 * runs, voice volume, mic mute, leave.  Every CCCI packet and every mixer
 * write is in the trace, in order.
 */
static void sc_call_route(void) {
    audio_stream_out_t* out = NULL;

    say("set_mode(IN_CALL) -> %d", g_dev->set_mode(g_dev, AUDIO_MODE_IN_CALL));
    say("set_voice_volume(0.5) -> %d", g_dev->set_voice_volume(g_dev, 0.5f));
    say("set_mic_mute(1) -> %d", g_dev->set_mic_mute(g_dev, true));
    say("set_mic_mute(0) -> %d", g_dev->set_mic_mute(g_dev, false));
    if (open_stream_out(AUDIO_DEVICE_OUT_EARPIECE, 8000, 1, AUDIO_FORMAT_PCM_16_BIT,
                        AUDIO_OUTPUT_FLAG_DIRECT, &out) == 0 &&
        out) {
        write_silence(out, 320, 1);
        stream_route(&out->common, AUDIO_DEVICE_OUT_SPEAKER);
        write_silence(out, 320, 1);
        stream_route(&out->common, AUDIO_DEVICE_OUT_WIRED_HEADSET);
        write_silence(out, 320, 1);
        stream_route(&out->common, AUDIO_DEVICE_OUT_EARPIECE);
        say("set_voice_volume(1.0) -> %d", g_dev->set_voice_volume(g_dev, 1.0f));
        say("set_voice_volume(0.0) -> %d", g_dev->set_voice_volume(g_dev, 0.0f));
        g_dev->close_output_stream(g_dev, out);
        say("CLOSE_OUT");
    }
    say("set_mode(NORMAL) -> %d", g_dev->set_mode(g_dev, AUDIO_MODE_NORMAL));
    /* Leave time for the stock speech queue to drain after the mode change. */
    usleep(300 * 1000);
}

/* The call in the shape AudioFlinger drives it: enter, route changes, volume,
 * mic mute, leave; the trace holds every CCCI packet in order. */
/* The stream shape the stock HAL refuses in a call: it answers -EINVAL to an
 * 8000 Hz mono stream in MODE_IN_CALL, while the replacement accepts it and
 * forces the voice configuration (SPEC.md deliberate differences). */
static void sc_call_reject(void) {
    audio_stream_out_t* out = NULL;

    say("set_mode(IN_CALL) -> %d", g_dev->set_mode(g_dev, AUDIO_MODE_IN_CALL));
    if (open_stream_out(AUDIO_DEVICE_OUT_EARPIECE, 8000, 1, AUDIO_FORMAT_PCM_16_BIT,
                        AUDIO_OUTPUT_FLAG_DIRECT, &out) == 0 &&
        out) {
        write_silence(out, 320, 1);
        g_dev->close_output_stream(g_dev, out);
        say("CLOSE_OUT");
    }
    say("set_mode(NORMAL) -> %d", g_dev->set_mode(g_dev, AUDIO_MODE_NORMAL));
    usleep(300 * 1000);
}

/* A call started while a music stream is already open and playing. */
static void sc_call_over_music(void) {
    audio_stream_out_t* out = NULL;
    if (open_stream_out(AUDIO_DEVICE_OUT_SPEAKER, 44100, 2, AUDIO_FORMAT_PCM_16_BIT,
                        AUDIO_OUTPUT_FLAG_PRIMARY, &out) ||
        !out)
        return;
    write_silence(out, 1764, 2);
    say("set_mode(IN_CALL) -> %d", g_dev->set_mode(g_dev, AUDIO_MODE_IN_CALL));
    say("set_voice_volume(0.5) -> %d", g_dev->set_voice_volume(g_dev, 0.5f));
    write_silence(out, 1764, 1);
    say("set_mode(NORMAL) -> %d", g_dev->set_mode(g_dev, AUDIO_MODE_NORMAL));
    write_silence(out, 1764, 1);
    say("standby -> %d", out->common.standby(&out->common));
    g_dev->close_output_stream(g_dev, out);
    say("CLOSE_OUT");
    usleep(300 * 1000);
}

/*
 * Two calls in the same HAL instance.  The stock HAL opens the speech port
 * once at device open and keeps its messenger alive across the call; the
 * second call sends its messages on that same port.  A HAL that closes the
 * port at the end of the first call has to open it and wait for the modem
 * again inside setMode() on the second.
 */
static void sc_two_calls(void) {
    for (int c = 1; c <= 2; c++) {
        say("call %d set_mode(IN_CALL) -> %d", c, g_dev->set_mode(g_dev, AUDIO_MODE_IN_CALL));
        say("call %d set_voice_volume(0.5) -> %d", c, g_dev->set_voice_volume(g_dev, 0.5f));
        say("call %d set_mode(NORMAL) -> %d", c, g_dev->set_mode(g_dev, AUDIO_MODE_NORMAL));
    }
    usleep(300 * 1000);
}

static void sc_call_ccci(void) {
    audio_stream_out_t* out = NULL;
    static const struct {
        uint32_t device;
        const char* name;
    } routes[] = {
            {AUDIO_DEVICE_OUT_EARPIECE, "EARPIECE"},
            {AUDIO_DEVICE_OUT_SPEAKER, "SPEAKER"},
            {AUDIO_DEVICE_OUT_WIRED_HEADSET, "HEADSET"},
            {AUDIO_DEVICE_OUT_EARPIECE, "EARPIECE"},
    };

    say("set_mode(IN_CALL) -> %d", g_dev->set_mode(g_dev, AUDIO_MODE_IN_CALL));
    /*
     * Route changes in a call are close-and-reopen here, which is what
     * AudioFlinger does when the output patch changes in a call; the same
     * stream rerouted in place is the `call_route` scenario, through
     * set_parameters("routing="), the way the framework sends it.
     */
    for (unsigned r = 0; r < sizeof(routes) / sizeof(routes[0]); r++) {
        out = NULL;
        if (open_stream_out(routes[r].device, 16000, 2, AUDIO_FORMAT_PCM_16_BIT, 0, &out) || !out)
            continue;
        write_silence(out, 320, 1);
        if (r == 0) {
            say("set_voice_volume(0.5) -> %d", g_dev->set_voice_volume(g_dev, 0.5f));
            say("set_mic_mute(1) -> %d", g_dev->set_mic_mute(g_dev, true));
            say("set_mic_mute(0) -> %d", g_dev->set_mic_mute(g_dev, false));
        }
        say("standby(%s) -> %d", routes[r].name, out->common.standby(&out->common));
        g_dev->close_output_stream(g_dev, out);
        say("CLOSE_OUT %s", routes[r].name);
    }
    say("set_mode(NORMAL) -> %d", g_dev->set_mode(g_dev, AUDIO_MODE_NORMAL));
}

int main(int argc, char** argv) {
    if (argc == 2 && !strcmp(argv[1], "--calibrate")) {
        sc_calibrate();
        return 0;
    }
    if (argc < 3) {
        fprintf(stderr, "usage: %s <module.so> <scenario>\n", argv[0]);
        return 2;
    }
    void* h = dlopen(argv[1], RTLD_NOW);
    if (!h) {
        say("dlopen %s failed: %s", argv[1], dlerror());
        return 1;
    }
    struct hw_module_t* mod = (struct hw_module_t*)dlsym(h, "HMI");
    if (!mod) {
        say("no HAL_MODULE_INFO_SYM in %s", argv[1]);
        return 1;
    }
    say("module tag=%#x api_version=%u.%u id=%s name=%s author=%s", mod->tag,
        mod->module_api_version >> 8, mod->module_api_version & 0xff, mod->id, mod->name,
        mod->author);

    int rc = audio_hw_device_open(mod, &g_dev);
    say("audio_hw_device_open -> rc=%d", rc);
    if (rc || !g_dev) return 1;
    say("device version=%#x", g_dev->common.version);

    /* Read the member table through A11's audio.h, not the stock module. */
    say("members: get_supported=%d init_check=%d voice_vol=%d master_vol=%d get_master_vol=%d",
        !!g_dev->get_supported_devices, !!g_dev->init_check, !!g_dev->set_voice_volume,
        !!g_dev->set_master_volume, !!g_dev->get_master_volume);
    say("members: set_mode=%d mic_mute=%d get_mic_mute=%d set_par=%d get_par=%d in_buf=%d",
        !!g_dev->set_mode, !!g_dev->set_mic_mute, !!g_dev->get_mic_mute, !!g_dev->set_parameters,
        !!g_dev->get_parameters, !!g_dev->get_input_buffer_size);
    say("members: out=%d close_out=%d in=%d close_in=%d mics=%d dump=%d master_mute=%d "
        "get_master_mute=%d",
        !!g_dev->open_output_stream, !!g_dev->close_output_stream, !!g_dev->open_input_stream,
        !!g_dev->close_input_stream, !!g_dev->get_microphones, !!g_dev->dump,
        !!g_dev->set_master_mute, !!g_dev->get_master_mute);
    say("members: patch=%d release_patch=%d get_port=%d set_port_cfg=%d",
        !!g_dev->create_audio_patch, !!g_dev->release_audio_patch, !!g_dev->get_audio_port,
        !!g_dev->set_audio_port_config);

    const char* sc = argv[2];
    if (!strcmp(sc, "device"))
        sc_device();
    else if (!strcmp(sc, "play_speaker"))
        sc_play_speaker();
    else if (!strcmp(sc, "play_headset"))
        sc_play_headset();
    else if (!strcmp(sc, "capture_level"))
        sc_capture_level();
    else if (!strcmp(sc, "capture"))
        sc_capture();
    else if (!strcmp(sc, "volume"))
        sc_volume();
    else if (!strcmp(sc, "mode"))
        sc_mode();
    else if (!strcmp(sc, "params"))
        sc_params();
    else if (!strcmp(sc, "play_fm"))
        sc_play_fm();
    else if (!strcmp(sc, "play_bt"))
        sc_play_bt();
    else if (!strcmp(sc, "call"))
        sc_call();
    else if (!strcmp(sc, "master_sweep"))
        sc_master_sweep();
    else if (!strcmp(sc, "master_speaker"))
        sc_master_speaker();
    else if (!strcmp(sc, "master_headset"))
        sc_master_headset();
    else if (!strcmp(sc, "master_earpiece"))
        sc_master_earpiece();
    else if (!strcmp(sc, "voice_earpiece"))
        sc_voice_earpiece();
    else if (!strcmp(sc, "voice_speaker"))
        sc_voice_speaker();
    else if (!strcmp(sc, "voice_headset"))
        sc_voice_headset();
    else if (!strcmp(sc, "mic_gain"))
        sc_mic_gain();
    else if (!strcmp(sc, "route_change"))
        sc_route_change();
    else if (!strcmp(sc, "two_streams"))
        sc_two_streams();
    else if (!strcmp(sc, "capture_playback"))
        sc_capture_playback();
    else if (!strcmp(sc, "faults"))
        sc_faults();
    else if (!strcmp(sc, "standby_write"))
        sc_standby_write();
    else if (!strcmp(sc, "call_route"))
        sc_call_route();
    else if (!strcmp(sc, "call_ccci"))
        sc_call_ccci();
    else if (!strcmp(sc, "call_reject"))
        sc_call_reject();
    else if (!strcmp(sc, "two_calls"))
        sc_two_calls();
    else if (!strcmp(sc, "call_over_music"))
        sc_call_over_music();
    else if (!strcmp(sc, "api"))
        sc_api();
    else if (!strcmp(sc, "a11_patch"))
        sc_a11_patch();
    else if (!strcmp(sc, "ack_play"))
        sc_ack_play();
    else {
        fprintf(stderr, "unknown scenario %s\n", sc);
        return 2;
    }

    audio_hw_device_close(g_dev);
    say("CLOSE_DEV");
    return 0;
}
