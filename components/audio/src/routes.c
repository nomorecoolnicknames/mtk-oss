// SPDX-License-Identifier: Apache-2.0
/*
 * Device routing for the audio HAL: the audio_device.xml sequence database,
 * the mixer reset and the per-device input and output sequences.
 * Kernel control names come from platform/<family>-k<kernel>/audio_mixer.h,
 * the XML format tokens from audio_framework.h and the sequence names from
 * the run-time configuration; SPEC.md sections 3 and 5 describe the order.
 */
#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio_config.h"
#include "audio_defaults.h"
#include "audio_framework.h"
#include "audio_mixer.h"
#include "hal.h"

/* --------------------------------------------------------------- logging */

void hal_log(int prio, const char* fmt, ...) {
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    __android_log_print(prio, LOG_TAG, "%s", msg);
}

/* ---------------------------------------------------------- xml database */

#define MAX_KCTL 16

struct kc {
    char ctl[64];
    char val[32];
};

struct seq {
    char name[48];
    int n;
    struct kc kc[MAX_KCTL];
};

struct devcfg {
    struct seq seq[96];
    int n;
};

static const char* find_tag_value(const char* p, const char* end, const char* attr) {
    /* p points just after the tag name; look for attr="..." before '>' */
    char pat[32];
    snprintf(pat, sizeof(pat), "%s=\"", attr);
    while (p < end) {
        if (*p == '>') return NULL;
        if (end - p >= (long)strlen(pat) && !strncmp(p, pat, strlen(pat))) {
            p += strlen(pat);
            return p;
        }
        p++;
    }
    return NULL;
}

static void copy_until(char* dst, size_t dstsz, const char* src, char terminator) {
    size_t i = 0;
    while (src[i] && src[i] != terminator && i + 1 < dstsz) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

struct devcfg* devcfg_load(const char* path) {
    FILE* f = fopen(path, "r");
    struct devcfg* d;
    char* buf;
    long len;
    const char *p, *end;

    if (!f) {
        ALOGE("devcfg: cannot open %s: %s", path, strerror(errno));
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = malloc(len + 1);
    if (!buf || fread(buf, 1, len, f) != (size_t)len) {
        free(buf);
        fclose(f);
        return NULL;
    }
    buf[len] = 0;
    fclose(f);

    d = calloc(1, sizeof(*d));
    p = buf;
    end = buf + len;

    /* <path name="X" value="..."> <kctl name="A" value="B" /> ... </path> */
    while ((p = strstr(p, "<path ")) != NULL && d->n < (int)(sizeof(d->seq) / sizeof(d->seq[0]))) {
        const char *name, *value, *block_end;
        struct seq* s;
        size_t nlen;

        name = find_tag_value(p, end, "name");
        if (!name) break;
        value = find_tag_value(p + 6, end, "value");
        if (!value) break;
        s = &d->seq[d->n];
        copy_until(s->name, sizeof(s->name), name, '"');
        nlen = strlen(s->name);
        if (value) {
            /* key the sequence by "name:value" so turnon and turnoff coexist */
            s->name[nlen] = ':';
            copy_until(s->name + nlen + 1, sizeof(s->name) - nlen - 1, value, '"');
        }
        block_end = strstr(p, "</path>");
        if (block_end) {
            const char* q = p;
            while ((q = strstr(q, "<kctl ")) != NULL && q < block_end && s->n < MAX_KCTL) {
                const char* kn = find_tag_value(q, block_end, "name");
                const char* kv = find_tag_value(q + 6, block_end, "value");
                if (kn && kv) {
                    copy_until(s->kc[s->n].ctl, sizeof(s->kc[s->n].ctl), kn, '"');
                    copy_until(s->kc[s->n].val, sizeof(s->kc[s->n].val), kv, '"');
                    s->n++;
                }
                q += 6;
            }
        }
        d->n++;
        p += 6;
    }

    free(buf);
    ALOGI("devcfg: %d sequences from %s", d->n, path);
    return d;
}

void devcfg_free(struct devcfg* d) {
    free(d);
}

static struct seq* devcfg_find(struct devcfg* d, const char* name, const char* value) {
    char key[64];
    int i;
    if (!d) return NULL;
    snprintf(key, sizeof(key), "%s:%s", name, value);
    for (i = 0; i < d->n; i++)
        if (!strcmp(d->seq[i].name, key)) return &d->seq[i];
    ALOGW("devcfg: no sequence \"%s\" for \"%s\"", name, value);
    return NULL;
}

int devcfg_apply(struct devcfg* d, struct mixer* m, const char* name, const char* value) {
    struct seq* s = devcfg_find(d, name, value);
    int i, rc = 0;

    if (!s || !m) return -ENOENT;
    for (i = 0; i < s->n; i++) {
        struct mixer_ctl* c = mixer_get_ctl_by_name(m, s->kc[i].ctl);
        if (!c) {
            ALOGW("devcfg: control \"%s\" not in kernel", s->kc[i].ctl);
            rc = -ENODEV;
            continue;
        }
        if (mixer_ctl_get_type(c) == MIXER_CTL_TYPE_ENUM) {
            if (mixer_ctl_set_enum_by_string(c, s->kc[i].val)) rc = -EINVAL;
        } else {
            if (mixer_ctl_set_value(c, 0, atoi(s->kc[i].val))) rc = -EINVAL;
        }
        ALOGD("devcfg: %s.%s %s = %s", name, value, s->kc[i].ctl, s->kc[i].val);
    }
    return rc;
}

/* ------------------------------------------------------------- mixer */

struct mixer* routes_mixer_open(void) {
    struct mixer* m = mixer_open(AUDIO_PCM_CARD);
    if (!m) ALOGE("mixer_open(card %d) failed", AUDIO_PCM_CARD);
    return m;
}

void routes_mixer_close(struct mixer* m) {
    if (m) mixer_close(m);
}

void set_enum_named(struct mixer* m, const char* name, const char* val) {
    struct mixer_ctl* c;
    if (!m) return;
    c = mixer_get_ctl_by_name(m, name);
    if (!c) {
        ALOGW("control \"%s\" missing", name);
        return;
    }
    if (mixer_ctl_set_enum_by_string(c, val)) ALOGW("control \"%s\" rejects \"%s\"", name, val);
}

/* ResetDevice(): the eight switches turned off at device open (SPEC.md 3). */
void routes_reset(audio_hal* h) {
    struct mixer* m = h->mixer;

    set_enum_named(m, AUDIO_CTL_AMP_R_SWITCH, AUDIO_ENUM_OFF);
    set_enum_named(m, AUDIO_CTL_AMP_L_SWITCH, AUDIO_ENUM_OFF);
    set_enum_named(m, AUDIO_CTL_VOICE_AMP_SWITCH, AUDIO_ENUM_OFF);
    set_enum_named(m, AUDIO_CTL_SPEAKER_AMP_SWITCH, AUDIO_ENUM_OFF);
    set_enum_named(m, AUDIO_CTL_HEADSET_SPEAKER_AMP_SWITCH, AUDIO_ENUM_OFF);
    set_enum_named(m, AUDIO_CTL_EXT_SPEAKER_AMP_SWITCH, AUDIO_ENUM_OFF);
    set_enum_named(m, AUDIO_CTL_ADC_1_SWITCH, AUDIO_ENUM_OFF);
    set_enum_named(m, AUDIO_CTL_ADC_2_SWITCH, AUDIO_ENUM_OFF);

    /* Read the headphone DC offsets; without a calibration value the stock
     * HAL only reads them here (SPEC.md 3). */
    if (m) {
        struct mixer_ctl* c = mixer_get_ctl_by_name(m, AUDIO_CTL_HPL_OFFSET);
        if (c && mixer_ctl_get_type(c) == MIXER_CTL_TYPE_INT)
            ALOGD("HPL offset %d", mixer_ctl_get_value(c, 0));
        c = mixer_get_ctl_by_name(m, AUDIO_CTL_HPR_OFFSET);
        if (c && mixer_ctl_get_type(c) == MIXER_CTL_TYPE_INT)
            ALOGD("HPR offset %d", mixer_ctl_get_value(c, 0));
    }

    /* setMicType(): ACC bias for all four microphone inputs (SPEC.md 3). */
    devcfg_apply(h->cfg, m, audio_hal_config_seq(h->config, AUDIO_SEQ_MIC1_TYPE_ACC),
                 AUDIO_FRAMEWORK_XML_SETTING);
    devcfg_apply(h->cfg, m, audio_hal_config_seq(h->config, AUDIO_SEQ_MIC2_TYPE_ACC),
                 AUDIO_FRAMEWORK_XML_SETTING);
    devcfg_apply(h->cfg, m, audio_hal_config_seq(h->config, AUDIO_SEQ_MIC3_TYPE_ACC),
                 AUDIO_FRAMEWORK_XML_SETTING);
    devcfg_apply(h->cfg, m, audio_hal_config_seq(h->config, AUDIO_SEQ_MIC4_TYPE_ACC),
                 AUDIO_FRAMEWORK_XML_SETTING);
}

/* The stock HAL programs the voice-wakeup block at device open even though
 * this kernel has no VOW driver; the three values are part of its start-up
 * trace (SPEC.md 3). */
void routes_vow_init(audio_hal* h) {
    struct mixer* m = h->mixer;
    struct mixer_ctl* c;

    if (!m) return;
    c = mixer_get_ctl_by_name(m, AUDIO_CTL_VOWCFG2_DATA);
    if (c)
        mixer_ctl_set_value(c, 0, h->config ? h->config->vowcfg2 : AUDIO_DEFAULT_VOWCFG2_DATA);
    c = mixer_get_ctl_by_name(m, AUDIO_CTL_VOWCFG3_DATA);
    if (c)
        mixer_ctl_set_value(c, 0, h->config ? h->config->vowcfg3 : AUDIO_DEFAULT_VOWCFG3_DATA);
    c = mixer_get_ctl_by_name(m, AUDIO_CTL_VOWCFG4_DATA);
    if (c)
        mixer_ctl_set_value(c, 0, h->config ? h->config->vowcfg4 : AUDIO_DEFAULT_VOWCFG4_DATA);
}

void routes_aud_clk_buf(struct mixer* m, bool on) {
    set_enum_named(m, AUDIO_CTL_AUD_CLK_BUF_SWITCH, on ? AUDIO_ENUM_ON : AUDIO_ENUM_OFF);
}

void routes_irq_period(struct mixer* m, unsigned frames) {
    struct mixer_ctl* c;
    if (!m) return;
    c = mixer_get_ctl_by_name(m, AUDIO_CTL_IRQ1_CNT);
    if (!c) {
        ALOGW("control \"%s\" missing", AUDIO_CTL_IRQ1_CNT);
        return;
    }
    if (mixer_ctl_set_value(c, 0, (int)frames)) ALOGW("%s rejects %u", AUDIO_CTL_IRQ1_CNT, frames);
}

/* --------------------------------------------------------- output paths */

/*
 * Which audio_device.xml sequences a device needs; the names come from the
 * stock HAL's Open*Path() functions (SPEC.md section 5).
 */
struct out_route {
    audio_devices_t device;
    enum audio_seq on[3];
    enum audio_seq off[3];
};

static const struct out_route out_routes[] = {
        /* The speaker runs through the headphone amplifier plus the external
         * speaker amplifier. */
        {AUDIO_DEVICE_OUT_SPEAKER,
         {AUDIO_SEQ_HEADPHONE_OUTPUT, AUDIO_SEQ_EXT_SPEAKER_OUTPUT, AUDIO_SEQ_NONE},
         {AUDIO_SEQ_EXT_SPEAKER_OUTPUT, AUDIO_SEQ_HEADPHONE_OUTPUT, AUDIO_SEQ_NONE}},
        {AUDIO_DEVICE_OUT_WIRED_HEADSET,
         {AUDIO_SEQ_HEADPHONE_OUTPUT, AUDIO_SEQ_NONE, AUDIO_SEQ_NONE},
         {AUDIO_SEQ_HEADPHONE_OUTPUT, AUDIO_SEQ_NONE, AUDIO_SEQ_NONE}},
        {AUDIO_DEVICE_OUT_WIRED_HEADPHONE,
         {AUDIO_SEQ_HEADPHONE_OUTPUT, AUDIO_SEQ_NONE, AUDIO_SEQ_NONE},
         {AUDIO_SEQ_HEADPHONE_OUTPUT, AUDIO_SEQ_NONE, AUDIO_SEQ_NONE}},
        {AUDIO_DEVICE_OUT_EARPIECE,
         {AUDIO_SEQ_RECEIVER_OUTPUT, AUDIO_SEQ_NONE, AUDIO_SEQ_NONE},
         {AUDIO_SEQ_RECEIVER_OUTPUT, AUDIO_SEQ_NONE, AUDIO_SEQ_NONE}},
};

static const struct out_route* find_out_route(audio_devices_t device) {
    for (unsigned i = 0; i < sizeof(out_routes) / sizeof(out_routes[0]); i++)
        if (out_routes[i].device == device) return &out_routes[i];
    return NULL;
}

/* The stock HAL counts clients per device; the switch goes off only when the
 * last stream that wanted it has gone (SPEC.md section 5). */
static struct hal_dev_ref* dev_ref_get(struct hal_dev_ref* tab, size_t n, audio_devices_t device,
                                       bool create) {
    for (size_t i = 0; i < n; i++)
        if (tab[i].device == device && tab[i].count) return &tab[i];
    if (!create) return NULL;
    for (size_t i = 0; i < n; i++)
        if (!tab[i].count) {
            tab[i].device = device;
            return &tab[i];
        }
    return NULL;
}

int routes_output_on(audio_hal* h, audio_devices_t device) {
    const struct out_route* r = find_out_route(device);
    struct hal_dev_ref* ref = dev_ref_get(h->out_devs, 8, device, true);
    int count = ref ? ++ref->count : 1;

    if (!r) {
        ALOGW("output device %#x: no route", device);
        return count;
    }
    if (count > 1) return count; /* already on */

    for (int i = 0; r->on[i] != AUDIO_SEQ_NONE; i++)
        devcfg_apply(h->cfg, h->mixer, audio_hal_config_seq(h->config, r->on[i]),
                     AUDIO_FRAMEWORK_XML_TURNON);
    return count ? count : 1;
}

int routes_output_off(audio_hal* h, audio_devices_t device) {
    const struct out_route* r = find_out_route(device);
    struct hal_dev_ref* ref = dev_ref_get(h->out_devs, 8, device, false);
    int count = ref ? --ref->count : 0;

    if (ref && ref->count == 0) ref->device = 0;
    if (!r || count > 0) return count;

    for (int i = 0; r->off[i] != AUDIO_SEQ_NONE; i++)
        devcfg_apply(h->cfg, h->mixer, audio_hal_config_seq(h->config, r->off[i]),
                     AUDIO_FRAMEWORK_XML_TURNOFF);
    return 0;
}

/* ---------------------------------------------------------- input paths */

/* Input sequences and the XML names the stock HAL applies for each capture
 * device (SPEC.md section 5). */
struct in_route {
    audio_devices_t device;
    enum audio_seq on;
    enum audio_seq off;
};

static const struct in_route in_routes[] = {
        {AUDIO_DEVICE_IN_BUILTIN_MIC, AUDIO_SEQ_BUILTIN_MIC, AUDIO_SEQ_BUILTIN_MIC},
        {AUDIO_DEVICE_IN_BACK_MIC, AUDIO_SEQ_BACK_MIC, AUDIO_SEQ_BACK_MIC},
        {AUDIO_DEVICE_IN_WIRED_HEADSET, AUDIO_SEQ_HEADSET_MIC, AUDIO_SEQ_HEADSET_MIC},
};

/*
 * Starting an input device writes the ADC gains, then the microphone mode of
 * MIC1 and MIC2, then the device sequence (SPEC.md section 5).  The mode is
 * DCCECMSINGLEMODE for the voice/headset sources and DCCMODE otherwise.
 */
static const char* input_mic_mode_name(audio_source_t source) {
    bool phonemic = source == AUDIO_SOURCE_MIC || source == AUDIO_SOURCE_VOICE_RECOGNITION ||
                    source == AUDIO_SOURCE_VOICE_COMMUNICATION || source == AUDIO_SOURCE_VOICE_CALL;
    return phonemic ? AUDIO_MIC_MODE_DCCECM : AUDIO_MIC_MODE_DCC;
}

static void input_mic_mode(audio_hal* h, audio_source_t source) {
    const char* mode = input_mic_mode_name(source);

    volume_apply_capture(h);
    set_enum_named(h->mixer, AUDIO_CTL_MIC1_MODE_SELECT, mode);
    set_enum_named(h->mixer, AUDIO_CTL_MIC2_MODE_SELECT, mode);
}

/* The call's own input path, applied on entering IN_CALL: both mic modes and
 * the builtin mic sequence, without ADC gains (SPEC.md 5). */
void routes_call_input_on(audio_hal* h) {
    set_enum_named(h->mixer, AUDIO_CTL_MIC1_MODE_SELECT, AUDIO_MIC_MODE_DCC);
    set_enum_named(h->mixer, AUDIO_CTL_MIC2_MODE_SELECT, AUDIO_MIC_MODE_DCC);
    devcfg_apply(h->cfg, h->mixer, audio_hal_config_seq(h->config, AUDIO_SEQ_BUILTIN_MIC),
                 AUDIO_FRAMEWORK_XML_TURNON);
}

/* Leaving the call sets MIC1's mode again before the turn-off sequence, as
 * stopping a capture device does (SPEC.md 5). */
void routes_call_input_off(audio_hal* h) {
    set_enum_named(h->mixer, AUDIO_CTL_MIC1_MODE_SELECT, AUDIO_MIC_MODE_DCC);
    devcfg_apply(h->cfg, h->mixer, audio_hal_config_seq(h->config, AUDIO_SEQ_BUILTIN_MIC),
                 AUDIO_FRAMEWORK_XML_TURNOFF);
}

int routes_input_on(audio_hal* h, audio_devices_t device, audio_source_t source) {
    struct hal_dev_ref* ref = dev_ref_get(h->in_devs, 8, device, true);
    int count = ref ? ++ref->count : 1;
    const struct in_route* r = NULL;

    for (unsigned i = 0; i < sizeof(in_routes) / sizeof(in_routes[0]); i++)
        if (in_routes[i].device == device) r = &in_routes[i];

    if (!r) {
        ALOGW("input device %#x: no route", device);
        return count;
    }
    if (count > 1) return count;
    input_mic_mode(h, source);
    devcfg_apply(h->cfg, h->mixer, audio_hal_config_seq(h->config, r->on),
                 AUDIO_FRAMEWORK_XML_TURNON);
    return 1;
}

int routes_input_off(audio_hal* h, audio_devices_t device, audio_source_t source) {
    struct hal_dev_ref* ref = dev_ref_get(h->in_devs, 8, device, false);
    int count = ref ? --ref->count : 0;
    const struct in_route* r = NULL;

    if (ref && ref->count == 0) ref->device = 0;
    for (unsigned i = 0; i < sizeof(in_routes) / sizeof(in_routes[0]); i++)
        if (in_routes[i].device == device) r = &in_routes[i];

    if (!r || count > 0) return count;
    /* Stop sets MIC1's mode again before the turnoff sequence (SPEC.md
     * section 5). */
    set_enum_named(h->mixer, AUDIO_CTL_MIC1_MODE_SELECT, input_mic_mode_name(source));
    devcfg_apply(h->cfg, h->mixer, audio_hal_config_seq(h->config, r->off),
                 AUDIO_FRAMEWORK_XML_TURNOFF);
    return 0;
}
