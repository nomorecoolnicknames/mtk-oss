// SPDX-License-Identifier: Apache-2.0
/*
 * LD_PRELOAD recorder used by the differential audio HAL test.
 * It stands in for the phone's tinyalsa (mixer and PCM), its character
 * devices, properties and /proc and /sys files, and the stock HAL's
 * AudioSystem voice-unlock stubs.  Every call is appended to $HALREC_LOG so
 * the stock module and the replacement can be compared.
 */
#define _GNU_SOURCE
#include <math.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/poll.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include "audio_ccci.h"
#include "audio_fm.h"
#include "audio_pcm.h"
#include "audio_test.h"

/* ------------------------------------------------------------------ trace */

static int g_log = -1;
static int g_timefd = -1;
static __thread int g_logging;

/* Raw syscalls: this shim interposes open/write/close/stat, so the logging path
 * must not come back through them (it would take the stdio lock twice and
 * deadlock), and bionic opens files before the environment is usable, so
 * nothing here may latch a failed getenv(). */
static void rec_init(void) {
    const char* p;
    long fd;
    if (g_log >= 0) return;
    p = getenv("HALREC_LOG");
    if (!p || !p[0]) return;
    fd = syscall(__NR_openat, AT_FDCWD, p, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) return;
    g_log = (int)fd;
    p = getenv("HALREC_TIME");
    if (p && p[0] && p[0] != '0') {
        char buf[1024];
        snprintf(buf, sizeof buf, "%s.time", getenv("HALREC_LOG"));
        fd = syscall(__NR_openat, AT_FDCWD, buf, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd >= 0) g_timefd = (int)fd;
    }
}

static unsigned long long now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000000ull + ts.tv_nsec / 1000ull;
}

void rec(const char* fmt, ...) {
    va_list ap;
    char line[1200];
    int n;
    if (g_logging) return;
    rec_init();
    if (g_log < 0) return;
    g_logging = 1;
    va_start(ap, fmt);
    n = vsnprintf(line, sizeof line - 1, fmt, ap);
    va_end(ap);
    if (n < 0) n = 0;
    if (n > (int)sizeof line - 2) n = (int)sizeof line - 2;
    line[n++] = '\n';
    syscall(__NR_write, g_log, line, (size_t)n);
    if (g_timefd >= 0) {
        char tbuf[1300];
        int m = snprintf(tbuf, sizeof tbuf, "%llu ", now_us());
        if (m > 0 && m < (int)sizeof tbuf - 1) {
            memcpy(tbuf + m, line, (size_t)n);
            syscall(__NR_write, g_timefd, tbuf, (size_t)(m + n));
        }
    }
    g_logging = 0;
}

/* ----------------------------------------------------------- properties */

/* The phone has a property service; the emulated one serves audio_test_props
 * from the device layer.  Unknown keys return the caller's default, as the
 * property service does; every read is logged (SPEC.md section 2.3). */
#define PROP_MAX 32
struct prop {
    const char* key;
    char value[128];
};

static struct prop g_props[PROP_MAX];
static int g_props_ready;

static void props_init(void) {
    int i;
    if (g_props_ready) return;
    for (i = 0; i < (int)(sizeof(audio_test_props) / sizeof(audio_test_props[0])) && i < PROP_MAX;
         i++) {
        g_props[i].key = audio_test_props[i].key;
        snprintf(g_props[i].value, sizeof g_props[i].value, "%s", audio_test_props[i].value);
    }
    g_props_ready = 1;
}

int property_get(const char* key, char* value, const char* default_value) {
    int i;
    rec_init();
    props_init();
    for (i = 0; i < PROP_MAX && g_props[i].key; i++) {
        if (!strcmp(g_props[i].key, key)) {
            strcpy(value, g_props[i].value);
            rec("PROP get %s -> \"%s\"", key, value);
            return (int)strlen(value);
        }
    }
    if (default_value)
        strcpy(value, default_value);
    else
        value[0] = 0;
    rec("PROP get %s -> default \"%s\"", key, value);
    return 0;
}

int property_set(const char* key, const char* value) {
    int i;
    rec_init();
    for (i = 0; i < PROP_MAX && g_props[i].key; i++) {
        if (!strcmp(g_props[i].key, key)) {
            snprintf(g_props[i].value, sizeof g_props[i].value, "%s", value);
            rec("PROP set %s = \"%s\"", key, value);
            return 0;
        }
    }
    rec("PROP set %s = \"%s\" (no slot, ignored)", key, value);
    return 0;
}

/* ------------------------------------------------ filesystem: the phone's */

/*
 * The stock NVRAM libraries address /data/nvram, /nvdata, /nvram, /misc,
 * /proinfo and the raw partition nodes by absolute path, and the test host has
 * none of them (and no permission to create /data).  They are rewritten into $HALREC_NVRAM, which
 * tests/setup_nvram.sh builds to look like the phone's storage; the /proc and
 * /sys text files come from $HALREC_FS as before.
 */
static const char* const g_nv_prefixes[] = {
        "/data",         "/nvdata",           "/nvram",      "/misc",
        "/proinfo",      "/dev/block",        "/dev/nvram",  "/dev/misc",
        "/dev/pro_info", "/dev/mtk-adc-cali", "/mnt/vendor", NULL};

/* 1 = rewritten into the NVRAM tree, 2 = served from the fake /proc,/sys tree,
 * 0 = leave the path alone. */
static int xlate(const char* path, char* out, size_t n) {
    const char* root;
    int i;

    if (!path) return 0;
    if (!strncmp(path, "/proc/", 6) || !strncmp(path, "/sys/", 5)) {
        struct stat st;
        root = getenv("HALREC_FS");
        if (!root || !root[0]) return 0;
        snprintf(out, n, "%s/%s", root, path + 1);
        /* Only the files the fake tree has: /proc/sys/vm/... and the rest of
         * the real directory stay reachable, as they are on the phone. */
        if (syscall(__NR_fstatat64, AT_FDCWD, out, &st, 0) != 0) return 0;
        return 2;
    }
    root = getenv("HALREC_NVRAM");
    if (!root || !root[0]) return 0;
    for (i = 0; g_nv_prefixes[i]; i++) {
        size_t len = strlen(g_nv_prefixes[i]);
        if (!strncmp(path, g_nv_prefixes[i], len) && (path[len] == 0 || path[len] == '/')) {
            snprintf(out, n, "%s%s", root, path);
            return 1;
        }
    }
    return 0;
}

/* Device nodes that are emulated: a descriptor on /dev/null, whose writes and
 * reads are traced instead of reaching a driver. */
#define MAX_EMU 16
static struct {
    int fd;
    char node[32];
    int flags;
} g_emu[MAX_EMU];
static int g_emu_live;

static void emu_add(int fd, const char* node, int flags) {
    int i;
    if (fd < 0) return;
    for (i = 0; i < MAX_EMU; i++) {
        if (g_emu[i].fd == fd || g_emu[i].fd == 0) {
            g_emu[i].fd = fd;
            g_emu[i].flags = flags;
            snprintf(g_emu[i].node, sizeof g_emu[i].node, "%s", node ? node : "");
            g_emu_live++;
            return;
        }
    }
}

static int emu_flags(int fd) {
    int i;
    for (i = 0; i < MAX_EMU; i++)
        if (fd >= 0 && g_emu[i].fd == fd && g_emu[i].node[0]) return g_emu[i].flags;
    return 0;
}

static const char* emu_node(int fd) {
    int i;
    for (i = 0; i < MAX_EMU; i++)
        if (fd >= 0 && g_emu[i].fd == fd && g_emu[i].node[0]) return g_emu[i].node;
    return NULL;
}

static void emu_del(int fd) {
    int i;
    for (i = 0; i < MAX_EMU; i++)
        if (g_emu[i].fd == fd && g_emu[i].node[0]) {
            g_emu[i].fd = 0;
            g_emu[i].node[0] = 0;
            g_emu_live--;
        }
}

/* ------------------------------------------------------- tinyalsa: mixer */

/*
 * Control table generated from the phone kernel's
 * sound driver (tests/kernel_audio_dir.sh) by tests/gen_mixer_table.py: name, type,
 * number of enum values, enum values, min, max.  Types follow tinyalsa's MIXER_CTL_TYPE_*
 * numbering.
 */
#include "mixer_table.h"

#define MIXER_CTL_TYPE_BOOL 0
#define MIXER_CTL_TYPE_INT 1
#define MIXER_CTL_TYPE_ENUM 2
#define MIXER_CTL_TYPE_BYTE 3

struct mixer {
    int dummy;
};

struct mixer_ctl {
    const struct rec_ctl* def;
    int value;
    char text[REC_MAX_ENUM][REC_STR];
};

static struct mixer g_mixer;
static struct mixer_ctl g_ctls[REC_NUM_CTLS];
static int g_ctls_ready;

static void ctls_init(void) {
    int i;
    if (g_ctls_ready) return;
    for (i = 0; i < REC_NUM_CTLS; i++) g_ctls[i].def = &rec_ctls[i];
    g_ctls_ready = 1;
}

struct mixer* mixer_open(unsigned int card) {
    ctls_init();
    rec("MIXER open card=%u", card);
    return &g_mixer;
}

void mixer_close(struct mixer* m) {
    (void)m;
    rec("MIXER close");
}

const char* mixer_get_name(struct mixer* m) {
    (void)m;
    return "mt-snd-card";
}

unsigned int mixer_get_num_ctls(struct mixer* m) {
    (void)m;
    return REC_NUM_CTLS;
}

struct mixer_ctl* mixer_get_ctl(struct mixer* m, unsigned int id) {
    (void)m;
    ctls_init();
    if (id >= REC_NUM_CTLS) return NULL;
    return &g_ctls[id];
}

struct mixer_ctl* mixer_get_ctl_by_name(struct mixer* m, const char* name) {
    int i;
    (void)m;
    ctls_init();
    for (i = 0; i < REC_NUM_CTLS; i++) {
        if (!strcmp(rec_ctls[i].name, name)) {
            rec("MIXER ctl \"%s\" -> ok", name);
            return &g_ctls[i];
        }
    }
    rec("MIXER ctl \"%s\" -> NULL", name);
    return NULL;
}

const char* mixer_ctl_get_name(struct mixer_ctl* c) {
    return c ? c->def->name : "";
}

unsigned int mixer_ctl_get_num_values(struct mixer_ctl* c) {
    return c ? 1 : 0;
}

unsigned int mixer_ctl_get_num_enums(struct mixer_ctl* c) {
    return c ? c->def->num_enums : 0;
}

int mixer_ctl_get_type(struct mixer_ctl* c) {
    return c ? c->def->type : -1;
}

const char* mixer_ctl_get_type_string(struct mixer_ctl* c) {
    if (!c) return "";
    switch (c->def->type) {
        case MIXER_CTL_TYPE_BOOL:
            return "BOOL";
        case MIXER_CTL_TYPE_INT:
            return "INT";
        case MIXER_CTL_TYPE_ENUM:
            return "ENUM";
        case MIXER_CTL_TYPE_BYTE:
            return "BYTE";
    }
    return "?";
}

int mixer_ctl_get_value(struct mixer_ctl* c, unsigned int id) {
    (void)id;
    if (!c) return -1;
    rec("MIXER get \"%s\" -> %d", c->def->name, c->value);
    return c->value;
}

const char* mixer_ctl_get_enum_string(struct mixer_ctl* c, unsigned int id) {
    if (!c || c->def->type != MIXER_CTL_TYPE_ENUM) return NULL;
    if (c->value < 0 || c->value >= c->def->num_enums) return NULL;
    (void)id;
    return c->def->enums[c->value];
}

int mixer_ctl_set_value(struct mixer_ctl* c, unsigned int id, int v) {
    (void)id;
    if (!c) return -1;
    rec("MIXER set \"%s\" = %d", c->def->name, v);
    c->value = v;
    return 0;
}

int mixer_ctl_set_enum_by_string(struct mixer_ctl* c, const char* string) {
    int i;
    if (!c) return -1;
    if (c->def->type != MIXER_CTL_TYPE_ENUM) {
        rec("MIXER set \"%s\" = \"%s\" -> EINVAL (not an enum)", c->def->name, string);
        return -EINVAL;
    }
    for (i = 0; i < c->def->num_enums; i++) {
        if (!strcmp(c->def->enums[i], string)) {
            rec("MIXER set \"%s\" = \"%s\"", c->def->name, string);
            c->value = i;
            return 0;
        }
    }
    rec("MIXER set \"%s\" = \"%s\" -> EINVAL (no such enum value)", c->def->name, string);
    return -EINVAL;
}

int mixer_ctl_update(struct mixer_ctl* c) {
    (void)c;
    return 0;
}

int mixer_ctl_get_range_min(struct mixer_ctl* c) {
    return c ? c->def->min : 0;
}

int mixer_ctl_get_range_max(struct mixer_ctl* c) {
    return c ? c->def->max : 0;
}

/* -------------------------------------------------------- tinyalsa: pcm */

struct pcm_config_rec {
    unsigned int channels;
    unsigned int rate;
    unsigned int period_size;
    unsigned int period_count;
    unsigned int format;
    unsigned int start_threshold;
    unsigned int stop_threshold;
    unsigned int silence_threshold;
};

struct pcm {
    int open;
    int card;
    int device;
    unsigned int flags;
    struct pcm_config_rec cfg;
    int prepared;
    int running;
    int took_sram;
    const char* err;
    unsigned char last[16];
    unsigned int frames_in;
};

#define PCM_OUT 0x00000000
#define PCM_IN 0x10000000

static struct pcm g_pcms[8];
static int g_pcm_used;
static int g_pcm_open_live;
static int g_pcm_opens;

/* The leak check is done by tests/run.sh, which counts "PCM open" against
 * "PCM close" in the trace: a destructor in an LD_PRELOAD library is not run
 * reliably by bionic's exit path, so nothing here depends on one. */

int pcm_format_to_bits(unsigned int format) {
    /* PCM_FORMAT_S16_LE = 0 -> 16 bits; the HAL only asks for that here. */
    return format == 0 ? 16 : (format == 2 ? 8 : 32);
}

int pcm_bytes_to_frames(struct pcm* p, unsigned int bytes) {
    unsigned int frame =
            (unsigned int)pcm_format_to_bits(p ? p->cfg.format : 0) / 8 * (p ? p->cfg.channels : 1);
    if (!frame) frame = 2;
    return (int)(bytes / frame);
}

/*
 * The PCM links of this kernel.  tests/gen_pcm_limits.py reads them out of the
 * phone's kernel source at build time (the dai_link order in mt_soc_machine.c,
 * each link's snd_pcm_hardware, the sample-rate list its open() adds and the
 * directions its CPU and codec DAIs give), so the emulated kernel refuses what
 * this kernel refuses; the header names the file and line of every number.
 */
#define LINK_OUT PCM_LINK_OUT
#define LINK_IN PCM_LINK_IN

struct pcm_link {
    unsigned int dir;
    const unsigned int* rates;
    unsigned int nrates;
    unsigned int buffer_bytes_max; /* 0: follows the playback/capture SRAM */
    unsigned int period_bytes_max;
    unsigned int periods_max;
    unsigned int channels_min;
    unsigned int channels_max;
    unsigned int formats;
};

#include "pcm_limits.h"

/* Playback streams that have taken the internal SRAM (SRAM_STATE_FREE in the
 * driver), i.e. what makes the next one's buffer_bytes_max 36864. */
static int g_sram_taken;

static const struct pcm_link* link_of(unsigned int device) {
    const struct pcm_link* l;
    if (device >= PCM_LINK_COUNT) return NULL;
    l = &pcm_links[device];
    return l->dir ? l : NULL;
}

static unsigned int link_buffer_bytes(const struct pcm_link* l) {
    return l->buffer_bytes_max ? l->buffer_bytes_max
                               : (g_sram_taken ? PCM_DRAM_BYTES : PCM_SRAM_BYTES);
}

static int link_has_rate(const struct pcm_link* l, unsigned int rate) {
    for (unsigned int i = 0; i < l->nrates; i++)
        if (l->rates[i] == rate) return 1;
    return 0;
}

/* Why the kernel would refuse these parameters, or NULL if it takes them:
 * snd_pcm_hw_refine() intersects the request with the link's intervals and
 * fails with -EINVAL as soon as one is empty (sound/core/pcm_native.c:306-309),
 * with PERIOD_BYTES derived from PERIOD_SIZE (pcm_native.c:2099-2101) and
 * bounded by period_bytes_max (pcm_native.c:2163-2165), BUFFER_BYTES bounded
 * by buffer_bytes_max (pcm_native.c:2173-2175) and the rate taken from the
 * link's constraint list (pcm_native.c:1976-1983). */
static const char* link_reason(const struct pcm_link* l, unsigned int flags,
                               const struct pcm_config_rec* cfg) {
    unsigned int dir = (flags & PCM_IN) ? LINK_IN : LINK_OUT;
    unsigned int frame_bytes, period_bytes, buffer_bytes;

    if (!(l->dir & dir)) return "no such stream";
    if (!cfg->rate || !cfg->channels || !cfg->period_size || !cfg->period_count)
        return "cannot set hw params";
    if (!link_has_rate(l, cfg->rate)) return "cannot set hw params";
    if (cfg->channels < l->channels_min || cfg->channels > l->channels_max)
        return "cannot set hw params";
    if (!(l->formats & PCM_FMT_ADV) &&
        (unsigned int)pcm_format_to_bits(cfg->format) > 16)
        return "cannot set hw params";
    if (cfg->period_count > l->periods_max) return "cannot set hw params";
    frame_bytes = (unsigned int)pcm_format_to_bits(cfg->format) / 8 * cfg->channels;
    if (!frame_bytes) return "cannot set hw params";
    period_bytes = cfg->period_size * frame_bytes;
    buffer_bytes = period_bytes * cfg->period_count;
    if (period_bytes > l->period_bytes_max) return "cannot set hw params";
    if (buffer_bytes > link_buffer_bytes(l)) return "cannot set hw params";
    return NULL;
}

/* A failed open still returns a pcm object, as tinyalsa's bad_pcm does, so the
 * caller's pcm_is_ready()/pcm_get_error()/pcm_close() see what the phone gives
 * them (external/tinyalsa/pcm.c:884-950). */
static struct pcm* pcm_failed(unsigned int card, unsigned int device, unsigned int flags,
                              const struct pcm_config_rec* cfg, const char* err) {
    struct pcm* p;
    if (g_pcm_used >= (int)(sizeof(g_pcms) / sizeof(g_pcms[0]))) return NULL;
    p = &g_pcms[g_pcm_used++];
    memset(p, 0, sizeof(*p));
    p->card = (int)card;
    p->device = (int)device;
    p->flags = flags;
    if (cfg) p->cfg = *cfg;
    p->err = err;
    return p;
}

struct pcm* pcm_open(unsigned int card, unsigned int device, unsigned int flags,
                     const struct pcm_config_rec* config) {
    struct pcm* p;
    const struct pcm_link* l = card == AUDIO_PCM_CARD ? link_of(device) : NULL;
    const char* why;
    unsigned arg_period = 0;
    unsigned arg_count = 0;
    if (config) {
        arg_period = config->period_size;
        arg_count = config->period_count;
    }
    if (!l) {
        rec("PCM open card=%u device=%u -> ENODEV (this kernel has no such PCM)",
            card, device);
        return pcm_failed(card, device, flags, config, "cannot open device");
    }
    why = config ? link_reason(l, flags, config) : "cannot set hw params";
    if (why) {
        rec("PCM open card=%u device=%u dir=%s rate=%u ch=%u fmt=%u period=%u count=%u -> %s",
            card, device, (flags & PCM_IN) ? "in" : "out", config ? config->rate : 0,
            config ? config->channels : 0, config ? config->format : 0, arg_period, arg_count, why);
        return pcm_failed(card, device, flags, config, why);
    }
    if (g_pcm_used >= (int)(sizeof(g_pcms) / sizeof(g_pcms[0]))) {
        rec("PCM open card=%u device=%u -> ENOSPC (all %d slots in use)", card, device, 8);
        return NULL;
    }
    p = &g_pcms[g_pcm_used++];
    memset(p, 0, sizeof(*p));
    p->open = 1;
    p->card = (int)card;
    p->device = (int)device;
    p->flags = flags;
    p->took_sram = l->buffer_bytes_max == 0;
    if (p->took_sram) g_sram_taken++;
    p->cfg = *config;
    /* The kernel refines the period size from the requested minimum up and
     * writes the result back into the caller's config
     * (external/tinyalsa/pcm.c:921,953-956); the request that produced it is
     * what the two sides are compared on, so both numbers are in the trace. */
    rec("PCM open card=%u device=%u dir=%s rate=%u ch=%u fmt=%u period=%u count=%u start=%u "
        "stop=%u silence=%u",
        card, device, (flags & PCM_IN) ? "in" : "out", p->cfg.rate, p->cfg.channels, p->cfg.format,
        arg_period, arg_count, p->cfg.start_threshold, p->cfg.stop_threshold,
        p->cfg.silence_threshold);
    if (p->cfg.period_size != arg_period)
        rec("PCM period negotiated card=%u device=%u asked=%u got=%u", card, device, arg_period,
            p->cfg.period_size);
    g_pcm_opens++;
    g_pcm_open_live++;
    return p;
}

void pcm_close(struct pcm* p) {
    if (!p) return;
    rec("PCM close card=%d device=%d", p->card, p->device);
    if (p->open) {
        g_pcm_open_live--;
        if (p->took_sram && g_sram_taken) g_sram_taken--;
    }
    p->open = 0;
}

int pcm_is_ready(struct pcm* p) {
    return p != NULL && p->open;
}

const char* pcm_get_error(struct pcm* p) {
    return p && p->err ? p->err : "recorder";
}

int pcm_prepare(struct pcm* p) {
    if (!p) return -1;
    p->prepared = 1;
    rec("PCM prepare card=%d device=%d", p->card, p->device);
    return 0;
}

int pcm_start(struct pcm* p) {
    if (!p) return -1;
    p->running = 1;
    rec("PCM start card=%d device=%d", p->card, p->device);
    return 0;
}

int pcm_stop(struct pcm* p) {
    if (!p) return -1;
    p->running = 0;
    rec("PCM stop card=%d device=%d", p->card, p->device);
    return 0;
}

/*
 * Fault injection: a real hw_params/pcm_write can fail (the HDMI or voice link
 * is taken, the DSP restarts, the card is suspended).  $HALREC_FAULT_WRITE /
 * $HALREC_FAULT_READ name the call count and the errno to return, e.g.
 * "1:EPIPE,3:EBADFD" fails the first write with EPIPE and the third with
 * EBADFD.  The counter is per process, so both sides see the same failures.
 */
static int fault_hit(const char* spec, int* counter, const char** name) {
    char buf[128], *p, *comma, *colon;
    int n;
    if (!spec || !spec[0]) return 0;
    snprintf(buf, sizeof buf, "%s", spec);
    (*counter)++;
    for (p = buf; p && *p; p = comma ? comma + 1 : NULL) {
        comma = strchr(p, ',');
        if (comma) *comma = 0;
        colon = strchr(p, ':');
        n = atoi(p);
        if (n == *counter) {
            if (colon) *name = colon + 1;
            return 1;
        }
        if (!comma) break;
    }
    return 0;
}

static int errno_by_name(const char* n) {
    if (!n || !n[0]) return EIO;
    if (!strncmp(n, "EPIPE", 5)) return EPIPE;
    if (!strncmp(n, "EBADFD", 6)) return EBADFD;
    if (!strncmp(n, "EIO", 3)) return EIO;
    if (!strncmp(n, "ENODEV", 6)) return ENODEV;
    if (!strncmp(n, "EAGAIN", 6)) return EAGAIN;
    if (!strncmp(n, "ETXTBSY", 7)) return ETXTBSY;
    if (!strncmp(n, "ESTRPIPE", 8)) return -1;
    return EIO;
}

int pcm_write(struct pcm* p, const void* data, unsigned int count) {
    const unsigned char* b = (const unsigned char*)data;
    static int writes;
    const char* fault = NULL;
    if (!p) return -EINVAL;
    if (fault_hit(getenv("HALREC_FAULT_WRITE"), &writes, &fault)) {
        int e = errno_by_name(fault);
        rec("PCM write card=%d device=%d bytes=%u -> %s (fault %d)", p->card, p->device, count,
            fault, writes);
        /* tinyalsa's pcm_write() consumes EPIPE itself: it clears running,
         * prepares the stream and retries the write (pcm.c:540-551).  The
         * HAL sees success.  Other errors return to the HAL. */
        if (e == EPIPE) {
            rec("PCM write card=%d device=%d bytes=%u retried after EPIPE", p->card, p->device,
                count);
        } else {
            return e == -1 ? -EPIPE : -e;
        }
    }
    {
        /* The payload is the audio: hash it so the two sides are compared on
         * every sample, not just the first four bytes.  FNV-1a, 32 bit. */
        unsigned int h = 2166136261u, i;
        for (i = 0; i < count; i++) h = (h ^ b[i]) * 16777619u;
        rec("PCM write card=%d device=%d bytes=%u first=%02x%02x%02x%02x hash=%08x", p->card,
            p->device, count, b[0], b[1], b[2], b[3], h);
    }
    return 0;
}

int pcm_read(struct pcm* p, void* data, unsigned int count) {
    unsigned char* b = (unsigned char*)data;
    if (!p) return -1;
    static int reads;
    const char* fault = NULL;
    if (fault_hit(getenv("HALREC_FAULT_READ"), &reads, &fault)) {
        int e = errno_by_name(fault);
        rec("PCM read card=%d device=%d bytes=%u -> %s (fault %d)", p->card, p->device, count,
            fault, reads);
        /* tinyalsa's pcm_read() restarts on EPIPE and retries (pcm.c:576-583). */
        if (e == EPIPE) {
            rec("PCM read card=%d device=%d bytes=%u retried after EPIPE", p->card, p->device,
                count);
        } else {
            return e == -1 ? -EPIPE : -e;
        }
    }
    if (p->cfg.format == 1 && p->cfg.channels == 2) {
        /*
         * The microphone link as the kernel fills it: 24-bit samples in 32-bit
         * words (AFE_WLEN_32_BIT_ALIGN_8BIT_0_24BIT_DATA, mt_soc_pcm_capture.c),
         * one microphone on the left channel, nothing on the right, and the
         * DC offset the phone's ADC has: it jumps after 20 ms and settles for
         * 300 ms.  The signal is a 1 kHz tone at
         * -50 dB of full scale, one period of it from a table: a slow read
         * would move the stock HAL's capture thread against its writes.
         */
        static int32_t tone[48];
        static unsigned int phase;
        if (!tone[0])
            for (unsigned int k = 0; k < 48; k++)
                tone[k] = 58000 + (int32_t)(26500.0 * sin(2 * M_PI * k / 48));
        int32_t* s32 = (int32_t*)data;
        for (unsigned int f = 0; f < count / 8; f++, phase++) {
            s32[2 * f] = tone[phase % 48];
            if (p->frames_in >= 960 && p->frames_in < 15360)
                s32[2 * f] -= (int32_t)(2000000LL * (15360 - p->frames_in) / 14400);
            p->frames_in++;
            s32[2 * f + 1] = 0;
        }
    } else {
        unsigned int frame = count / 8; /* two 4-byte channels per frame */
        int32_t* s32 = (int32_t*)data;
        for (unsigned int f = 0; f < frame; f++) {
            int32_t v = (int32_t)(((f % 512) - 256) << 21);
            s32[2 * f] = v;
            s32[2 * f + 1] = -v;
        }
    }
    rec("PCM read card=%d device=%d bytes=%u", p->card, p->device, count);
    return 0;
}

int pcm_get_htimestamp(struct pcm* p, unsigned int* avail, struct timespec* tstamp) {
    if (avail) *avail = p ? p->cfg.period_size : 0;
    if (tstamp) {
        tstamp->tv_sec = 1;
        tstamp->tv_nsec = 0;
    }
    return 0;
}

struct pcm_params {
    unsigned int rate_min, rate_max;
    unsigned int ch_min, ch_max;
    unsigned int buffer_bytes_max;
    unsigned int period_bytes_max;
    unsigned int periods_max;
    unsigned int formats;
};

static struct pcm_params g_params;

/*
 * What the link reports through SNDRV_PCM_IOCTL_HW_REFINE, which is what
 * tinyalsa's pcm_params_get() hands back to the HAL
 * (external/tinyalsa/pcm.c:597-630): the rate and channel intervals of the
 * link's snd_pcm_hardware, and the same buffer/period limits pcm_open()
 * enforces.  A device with no link has no PCM node at all and gets a NULL
 * from pcm_params_get(), as tinyalsa's open() of /dev/snd/pcmC?D? does.
 */
struct pcm_params* pcm_params_get(unsigned int card, unsigned int device, unsigned int flags) {
    const struct pcm_link* l = card == AUDIO_PCM_CARD ? link_of(device) : NULL;
    unsigned int dir = (flags & PCM_IN) ? LINK_IN : LINK_OUT;

    rec("PCM params_get card=%u device=%u dir=%s", card, device, (flags & PCM_IN) ? "in" : "out");
    if (!l || !(l->dir & dir)) return NULL;
    g_params.rate_min = l->rates[0];
    g_params.rate_max = l->rates[l->nrates - 1];
    g_params.ch_min = AUDIO_PCM_CHANNELS_MIN;
    g_params.ch_max = AUDIO_PCM_CHANNELS_MAX;
    g_params.period_bytes_max = l->period_bytes_max;
    g_params.periods_max = l->periods_max;
    g_params.buffer_bytes_max = link_buffer_bytes(l);
    g_params.formats = l->formats;
    return &g_params;
}

void pcm_params_free(struct pcm_params* p) {
    (void)p;
}

/* Parameter numbers are tinyalsa's (external/tinyalsa/include/tinyalsa/
 * asoundlib.h:124-139): CHANNELS is 5, RATE is 6, PERIOD_SIZE 8, PERIODS 10,
 * BUFFER_BYTES 13. */
#define REC_PARAM_CHANNELS 5
#define REC_PARAM_RATE 6
#define REC_PARAM_PERIOD_SIZE 8
#define REC_PARAM_PERIODS 10
#define REC_PARAM_BUFFER_BYTES 13

unsigned int pcm_params_get_min(struct pcm_params* p, int param) {
    if (!p) return 0;
    switch (param) {
        case REC_PARAM_CHANNELS: return p->ch_min;
        case REC_PARAM_RATE: return p->rate_min;
        case REC_PARAM_PERIODS: return 1;
        default: return 0;
    }
}

unsigned int pcm_params_get_max(struct pcm_params* p, int param) {
    if (!p) return 0;
    switch (param) {
        case REC_PARAM_CHANNELS: return p->ch_max;
        case REC_PARAM_RATE: return p->rate_max;
        case REC_PARAM_PERIODS: return p->periods_max;
        case REC_PARAM_BUFFER_BYTES: return p->buffer_bytes_max;
        default: return 0xffffffffu;
    }
}

/*
 * Whether the link takes a frame format.  The kernel's hw->formats mask is
 * SND_SOC_STD_MT_FMTS (16-bit) or SND_SOC_ADV_MT_FMTS (16/24/32-bit,
 * mt_soc_pcm_common.h:155-171), which is what pcm_open() enforces below;
 * this answer has to agree with that one, and check_world() compares both.
 */
int pcm_params_format_test(struct pcm_params* p, int format) {
    /* tinyalsa's enum pcm_format: S16_LE 0, S32_LE 1, S8 2, S24_LE 3. */
    if (!p) return 0;
    switch (format) {
        case 0: return 1;
        case 2: return 0;
        default: return (p->formats & PCM_FMT_ADV) ? 1 : 0;
    }
}

/* ---------------------------------------- device nodes and /proc, /sys */

static const char* const g_dev_nodes[] = {
        AUDIO_FM_DEVICE,
        "/dev/vow",
        "/dev/accdet",
        "/dev/ebc",
        "/dev/offloadservice",
        AUDIO_CCCI_AUD_DEV,
        AUDIO_CCCI_AUD_DEV_2,
        AUDIO_CCCI_AUD_DEV_3,
        "/dev/eemcs_aud",
        "/dev/ccci_pcm_rx",
        "/dev/ccci_pcm_tx",
        "/dev/ccci_ioctl0",
        "/dev/ccci_ioctl1",
        "/dev/ccci_ioctl2",
        "/dev/ccci_ioctl3",
        "/dev/ccci_ioctl4",
        "/dev/ccci_fs",
        "/dev/ccci2_fs",
        "/dev/ccci_rpc",
        "/dev/ccci_monitor",
        "/dev/ccci_md_log_ctrl",
        "/dev/ttyC0",
        "/dev/ttyC1",
        "/dev/ttyC2",
        "/dev/ttyC3",
        "/dev/ccci_ipc_2",
        "/dev/ccci_ipc_4",
        "/dev/ccci_imsa",
        "/dev/ccci_imsc",
        "/dev/ccci_imsv",
        "/dev/ccci_imsdc",
        "/dev/ccci_uem_rx",
        "/dev/ccci_uem_tx",
        "/dev/emd_ctl0",
        "/dev/emd_cfifo1",
        "/dev/ccci_mdl_monitor",
        "/dev/ccci_md_log_rx",
        "/dev/ccci_md_log_tx",
        "/dev/ccci2_ioctl0",
        "/dev/ccci2_ioctl1",
};

/* Nodes the phone's kernel does not create; HALREC_ABSENT (filled from the
 * device's test_world.conf) makes open() fail for them. */
static const char* g_absent_default = "";

static int is_absent(const char* path) {
    const char* list = getenv("HALREC_ABSENT");
    size_t n = strlen(path);
    const char* p;
    if (!list) list = g_absent_default;
    for (p = list; *p;) {
        const char* end = strchr(p, ':');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if (len == n && !strncmp(path, p, len)) return 1;
        if (!end) break;
        p = end + 1;
    }
    return 0;
}

static int is_dev_node(const char* path) {
    for (unsigned int i = 0; i < sizeof(g_dev_nodes) / sizeof(g_dev_nodes[0]); i++)
        if (!strcmp(path, g_dev_nodes[i])) return 1;
    return 0;
}

int open(const char* path, int flags, ...) {
    mode_t mode = 0;
    va_list ap;
    char xbuf[1024];
    const char* use = path;
    int x, fd;

    if (flags & O_CREAT) {
        va_start(ap, flags);
        mode = va_arg(ap, mode_t);
        va_end(ap);
    }
    if (path && is_absent(path)) {
        rec("DEV open %s flags=%#x -> ENOENT (this kernel has no such node)", path, flags);
        errno = ENOENT;
        return -1;
    }
    if (path && is_dev_node(path)) {
        fd = (int)syscall(__NR_openat, AT_FDCWD, "/dev/null", O_RDWR, 0);
        rec("DEV open %s flags=%#x -> fd=%d (emulated)", path, flags, fd);
        emu_add(fd, path, flags);
        return fd;
    }
    if (path && (!strncmp(path, "/dev/snd/", 9) || !strncmp(path, "/dev/msbc", 9))) {
        rec("DEV open %s flags=%#x -> ENOENT (the HAL should not reach this)", path, flags);
        errno = ENOENT;
        return -1;
    }
    x = xlate(path, xbuf, sizeof xbuf);
    if (x) {
        use = xbuf;
        /* The host's overlay filesystem makes every O_SYNC write wait for a
         * host-wide sync (about 0.6 s here) and libnvram creates its records
         * with O_SYNC; the phone's eMMC does not stall the test.  The file
         * contents are identical either way. */
        if (x == 1) flags &= ~(O_SYNC | O_DSYNC);
    }
    fd = (int)syscall(__NR_openat, AT_FDCWD, use, flags, mode);
    if (x) rec("open %s flags=%#x -> %s fd=%d", path, flags, use, fd);
    return fd;
}

int open64(const char* path, int flags, ...) __attribute__((alias("open")));

int __open_2(const char* path, int flags) {
    return open(path, flags, 0);
}

int openat(int dirfd, const char* path, int flags, ...) {
    mode_t mode = 0;
    va_list ap;
    char xbuf[1024];
    const char* use = path;
    int x, fd;

    if (flags & O_CREAT) {
        va_start(ap, flags);
        mode = va_arg(ap, mode_t);
        va_end(ap);
    }
    x = xlate(path, xbuf, sizeof xbuf);
    if (x) {
        use = xbuf;
        if (x == 1) flags &= ~(O_SYNC | O_DSYNC);
    }
    fd = (int)syscall(__NR_openat, dirfd, use, flags, mode);
    if (x) rec("openat %s flags=%#x -> %s fd=%d", path, flags, use, fd);
    return fd;
}

int __openat_2(int dirfd, const char* path, int flags) {
    return openat(dirfd, path, flags, 0);
}

int close(int fd) {
    const char* node = emu_node(fd);
    if (node) rec("DEV close %s fd=%d", node, fd);
    emu_del(fd);
    return (int)syscall(__NR_close, fd);
}

/* The modem behind the CCCI speech port.  The stock HAL writes 16-byte
 * headers (plus payloads) and serialises on acknowledgements for the ids its
 * ack table covers.  $HALREC_ACK selects a healthy modem, none, or late:<ms>;
 * $HALREC_CCCI_ERR=<n>:<errno> makes write n and later fail like a reset. */
#define CCCI_PORT_PREFIX AUDIO_CCCI_NODE_PREFIX
#define CCCI_ACK_MAX 16
#define CCCI_ACK_NONE 1
#define CCCI_ACK_LATE 2
static struct {
    int count;
    unsigned char bytes[CCCI_ACK_MAX][16];
    unsigned long long due_us[CCCI_ACK_MAX]; /* when the modem answers it */
} g_ack;
static int g_ack_read;
static int g_ack_mode;
static unsigned g_ack_delay_ms;
static int g_ccci_writes;
static int g_ccci_err_from;
static int g_ccci_err_errno;

static int g_ccci_configured;

static void ccci_modem_config(void) {
    const char* mode = getenv("HALREC_ACK");
    const char* err = getenv("HALREC_CCCI_ERR");

    if (g_ccci_configured) return;
    g_ccci_configured = 1;
    if (mode && !strcmp(mode, "none")) {
        g_ack_mode = CCCI_ACK_NONE;
    } else if (mode && !strncmp(mode, "late:", 5)) {
        g_ack_mode = CCCI_ACK_LATE;
        g_ack_delay_ms = (unsigned)atoi(mode + 5);
    }
    if (err && err[0]) {
        g_ccci_err_from = atoi(err);
        const char* c = strchr(err, ':');
        g_ccci_err_errno = (c && c[1]) ? errno_by_name(c + 1) : EIO;
    }
}

/* Has the modem reset?  Everything after the configured write fails. */
static int ccci_modem_gone(void) {
    return g_ccci_err_from && g_ccci_writes >= g_ccci_err_from;
}

/* id and param of a written packet, from either header form. */
static void ccci_parse(const unsigned char* b, size_t n, unsigned int* id, unsigned int* param,
                       unsigned int* channel) {
    uint32_t d0, d1, d2, d3;
    if (n < 16) {
        *id = *param = *channel = 0;
        return;
    }
    memcpy(&d0, b, 4);
    memcpy(&d1, b + 4, 4);
    memcpy(&d2, b + 8, 4);
    memcpy(&d3, b + 12, 4);
    *channel = d2 & 0xffff;
    if (d0 == 0xffffffffu) { /* form A: no payload */
        *id = (d1 >> 16) & 0xffff;
        *param = d1 & 0xffff;
    } else { /* form B: payload behind the header */
        *id = (d3 >> 16) & 0xffff;
        *param = d3 & 0xffff;
    }
}

/* Message ids the modem acknowledges: the set the stock HAL waits for
 * (messenger init, speech on/off/mode, enhancement mask, parameter blocks).
 * Acking others can crash the stock HAL's reader thread. */
static int ccci_wants_ack(unsigned int id) {
    switch (id) {
        case 0x2f20: /* speech on */
        case 0x2f21: /* speech off */
        case 0x2f22: /* set speech mode */
        case 0x2f24: /* enhancement mask */
        case 0x2f71: /* NB speech parameters */
        case 0x2f73: /* WB speech parameters */
        case 0x2f76: /* messenger init */
        case 0x2f77: /* HAC parameters */
            return 1;
    }
    return 0;
}

static void ccci_ack(int fd, const unsigned char* b, size_t n) {
    unsigned int id, param, channel;
    unsigned char* a;
    uint32_t zero = 0, size = 16, ch, word;

    ccci_modem_config();
    ccci_parse(b, n, &id, &param, &channel);
    if (g_ack_mode == CCCI_ACK_NONE || ccci_modem_gone()) return;
    if (!ccci_wants_ack(id) || g_ack.count >= CCCI_ACK_MAX) return;
    a = g_ack.bytes[g_ack.count];
    g_ack.due_us[g_ack.count] = now_us() + (unsigned long long)g_ack_delay_ms * 1000ull;
    g_ack.count++;
    ch = channel & 0xffff;
    word = ((uint32_t)id << 16) | (param & 0xffff);
    memset(a, 0, 16);
    memcpy(a + 0, &zero, 4); /* data[0]: not 0xffffffff, i.e. "with payload" */
    memcpy(a + 4, &size, 4); /* data[1]: length including the header */
    memcpy(a + 8, &ch, 4);
    memcpy(a + 12, &word, 4);
    rec("DEVA %s ack id=%#x param=%#x%s", emu_node(fd), id, param & 0xffff,
        g_ack_delay_ms ? " (late)" : "");
}

/*
 * $HALREC_PACKETS=/path dumps every CCCI frame in full, one line per frame:
 * id, param and the bytes in hex.  The trace itself compares a hash of the
 * whole frame, which is enough for a verdict but unreadable when the two sides
 * differ and one wants to know where; this is the debugging end of that.
 */
static void dump_packet(const unsigned char* b, size_t n) {
    static int fd = -2;
    char line[2 * 4096 + 64];
    size_t i, o;

    if (fd == -2) {
        const char* p = getenv("HALREC_PACKETS");
        fd = (p && p[0])
                     ? (int)syscall(__NR_openat, AT_FDCWD, p, O_WRONLY | O_CREAT | O_APPEND, 0644)
                     : -1;
    }
    if (fd < 0 || n < 16 || n > 4096) return;
    o = (size_t)snprintf(line, sizeof line, "len=%zu", n);
    for (i = 0; i < n && o + 3 < sizeof line; i++)
        o += (size_t)snprintf(line + o, sizeof line - o, "%02x", b[i]);
    line[o++] = '\n';
    syscall(__NR_write, fd, line, o);
}

/* Writes to an emulated device node are traced and accepted: the packet bytes
 * are the whole point of comparing the speech path. */
ssize_t write(int fd, const void* buf, size_t count) {
    const char* node = emu_node(fd);
    if (node) {
        const unsigned char* b = (const unsigned char*)buf;
        char hex[3 * 33 + 1];
        unsigned int h = 2166136261u, i;
        size_t n = count < 32 ? count : 32;
        hex[0] = 0;
        for (i = 0; i < n; i++) sprintf(hex + i * 3, "%02x ", b[i]);
        if (n) hex[n * 3 - 1] = 0;
        for (i = 0; i < count; i++) h = (h ^ b[i]) * 16777619u;
        if (!strncmp(node, CCCI_PORT_PREFIX, sizeof CCCI_PORT_PREFIX - 1)) {
            ccci_modem_config();
            g_ccci_writes++;
            if (ccci_modem_gone()) {
                rec("DEVW %s fd=%d len=%zu -> %s (the modem is gone)", node, fd, count,
                    strerror(g_ccci_err_errno));
                errno = g_ccci_err_errno;
                return -1;
            }
        }
        rec("DEVW %s fd=%d len=%zu hash=%08x first=%s", node, fd, count, h, hex);
        if (!strncmp(node, CCCI_PORT_PREFIX, sizeof CCCI_PORT_PREFIX - 1)) {
            dump_packet(b, count);
            ccci_ack(fd, b, count);
        }
        return (ssize_t)count;
    }
    return (ssize_t)syscall(__NR_write, fd, buf, count);
}

/* The modem never answers here; report "nothing yet" so a reader thread polls
 * instead of spinning on EOF, and trace the attempt. */
ssize_t read(int fd, void* buf, size_t count) {
    const char* node = emu_node(fd);
    if (node) {
        int ccci = !strncmp(node, CCCI_PORT_PREFIX, sizeof CCCI_PORT_PREFIX - 1);
        if (ccci) {
            int nonblock = emu_flags(fd) & O_NONBLOCK;
            ccci_modem_config();
            for (;;) {
                if (ccci_modem_gone()) {
                    rec("DEVR %s fd=%d len=%zu -> %s (the modem is gone)", node, fd, count,
                        strerror(g_ccci_err_errno));
                    errno = g_ccci_err_errno;
                    return -1;
                }
                /* The kernel blocks a blocking read on port->rx_wq until a
                 * packet is queued; a late modem's answer is queued only at
                 * its due time. */
                if (g_ack_read < g_ack.count && count >= 16 &&
                    now_us() >= g_ack.due_us[g_ack_read]) {
                    memcpy(buf, g_ack.bytes[g_ack_read], 16);
                    g_ack_read++;
                    rec("DEVR %s fd=%d len=%zu -> ack %02x%02x%02x%02x", node, fd, count,
                        ((unsigned char*)buf)[12], ((unsigned char*)buf)[13],
                        ((unsigned char*)buf)[14], ((unsigned char*)buf)[15]);
                    return 16;
                }
                if (nonblock) {
                    rec("DEVR %s fd=%d len=%zu -> EAGAIN", node, fd, count);
                    errno = EAGAIN;
                    return -1;
                }
                usleep(1000);
            }
        }
        rec("DEVR %s fd=%d len=%zu -> EAGAIN", node, fd, count);
        errno = EAGAIN;
        return -1;
    }
    return (ssize_t)syscall(__NR_read, fd, buf, count);
}

/*
 * poll() on a CCCI port has the kernel's dev_char_poll() answer: POLLIN only
 * when an answer is queued in port->rx_req_list (at its due time here),
 * POLLOUT while the modem has write room (port_char.c:946-...).  The emulated
 * node is a /dev/null descriptor, whose own poll() is always ready and would
 * make a waiting HAL busy-loop over read() -> EAGAIN.
 */
int poll(struct pollfd* fds, nfds_t nfds, int timeout) {
    static int (*real_poll)(struct pollfd*, nfds_t, int);
    unsigned long long deadline = 0;
    if (!real_poll) real_poll = dlsym(RTLD_NEXT, "poll");
    ccci_modem_config();
    if (timeout > 0) deadline = now_us() + (unsigned long long)timeout * 1000ull;
    for (;;) {
        int ready = 0, others = 0, wait_ms = 5;
        for (nfds_t i = 0; i < nfds; i++) {
            const char* node = emu_node(fds[i].fd);
            fds[i].revents = 0;
            if (node && !strncmp(node, CCCI_PORT_PREFIX, sizeof CCCI_PORT_PREFIX - 1)) {
                if (!ccci_modem_gone() && (fds[i].events & POLLOUT)) fds[i].revents |= POLLOUT;
                if (g_ack_read < g_ack.count) {
                    unsigned long long due = g_ack.due_us[g_ack_read];
                    unsigned long long now = now_us();
                    if (now >= due)
                        fds[i].revents |= POLLIN;
                    else {
                        unsigned long long d = (due - now) / 1000ull;
                        if (d < (unsigned long long)wait_ms) wait_ms = (int)(d ? d : 1);
                    }
                }
                if (fds[i].revents) ready++;
            } else {
                others = 1;
            }
        }
        if (ready) return ready;
        if (timeout == 0) return 0;
        if (others && real_poll) {
            int r = real_poll(fds, nfds, 0);
            if (r > 0) return r;
        }
        if (timeout > 0) {
            unsigned long long now = now_us();
            if (now >= deadline) return 0;
            {
                unsigned long long rem = (deadline - now) / 1000ull;
                if (rem < (unsigned long long)wait_ms) wait_ms = (int)(rem ? rem : 1);
            }
        }
        usleep((useconds_t)wait_ms * 1000);
    }
}

/* metadata calls on the sandboxed paths */
int stat(const char* path, struct stat* st) {
    char xbuf[1024];
    const char* use = path;
    int x = xlate(path, xbuf, sizeof xbuf);
    int rc;
    if (x) use = xbuf;
    rc = (int)syscall(__NR_fstatat64, AT_FDCWD, use, st, 0);
    rec("stat %s -> %s rc=%d size=%lld", path, use, rc, rc == 0 ? (long long)st->st_size : -1LL);
    return rc;
}

int lstat(const char* path, struct stat* st) {
    char xbuf[1024];
    const char* use = path;
    int x = xlate(path, xbuf, sizeof xbuf);
    if (x) use = xbuf;
    return (int)syscall(__NR_fstatat64, AT_FDCWD, use, st, AT_SYMLINK_NOFOLLOW);
}

int access(const char* path, int amode) {
    char xbuf[1024];
    const char* use = path;
    int x = xlate(path, xbuf, sizeof xbuf);
    if (x) use = xbuf;
    if (x) rec("access %s -> %s", path, use);
    return (int)syscall(__NR_faccessat, AT_FDCWD, use, amode, 0);
}

int mkdir(const char* path, mode_t mode) {
    char xbuf[1024];
    const char* use = path;
    int x = xlate(path, xbuf, sizeof xbuf);
    int rc;
    if (x) use = xbuf;
    rc = (int)syscall(__NR_mkdirat, AT_FDCWD, use, mode);
    if (x) rec("mkdir %s -> %s rc=%d", path, use, rc);
    return rc;
}

int unlink(const char* path) {
    char xbuf[1024];
    const char* use = path;
    int x = xlate(path, xbuf, sizeof xbuf);
    int rc;
    if (x) use = xbuf;
    rc = (int)syscall(__NR_unlinkat, AT_FDCWD, use, 0);
    if (x) rec("unlink %s -> %s rc=%d", path, use, rc);
    return rc;
}

int rename(const char* from, const char* to) {
    char fb[1024], tb[1024];
    const char *fu = from, *tu = to;
    int xf = xlate(from, fb, sizeof fb), xt = xlate(to, tb, sizeof tb);
    int rc;
    if (xf) fu = fb;
    if (xt) tu = tb;
    rc = (int)syscall(__NR_renameat, AT_FDCWD, fu, AT_FDCWD, tu);
    if (xf || xt) rec("rename %s %s -> %s %s rc=%d", from, to, fu, tu, rc);
    return rc;
}

static int fd_is_emulated(int fd) {
    return emu_node(fd) != NULL;
}

/*
 * The raw NVRAM partition is a file here.  libnvram asks the MTD layer for its
 * geometry (MEMGETINFO) and erases ranges (MEMERASE); the layouts are the
 * kernel's (uapi/mtd/mtd-abi.h, struct mtd_info_user / erase_info_user), the
 * answers come from the file's size and a 0xFF fill, like NAND erase.
 */
struct mtd_info_user_s {
    unsigned char type;
    unsigned int flags;
    unsigned int size;
    unsigned int erasesize;
    unsigned int writesize;
    unsigned int oobsize;
    unsigned long long padding;
};
struct erase_info_user_s {
    unsigned int start;
    unsigned int length;
};
#define MEMGETINFO_S 0x80204d01UL
#define MEMERASE_S 0x40084d02UL

static int mtd_ioctl(int fd, unsigned long req, void* arg) {
    if (req == MEMGETINFO_S) {
        struct stat st;
        struct mtd_info_user_s info;
        if (syscall(__NR_fstat64, fd, &st) != 0) return -1;
        memset(&info, 0, sizeof info);
        info.type = 4;  /* MTD_NANDFLASH, as the dumchar driver reports */
        info.flags = 2; /* MTD_WRITEABLE */
        info.size = (unsigned int)st.st_size;
        info.erasesize = 128 * 1024;
        info.writesize = 512;
        memcpy(arg, &info, sizeof info);
        rec("IOCTL MEMGETINFO fd=%d -> size=%u erasesize=131072", fd, info.size);
        return 0;
    }
    if (req == MEMERASE_S) {
        struct erase_info_user_s e;
        unsigned char* buf;
        ssize_t w;
        memcpy(&e, arg, sizeof e);
        buf = malloc(e.length);
        if (!buf) {
            errno = ENOMEM;
            return -1;
        }
        memset(buf, 0xFF, e.length);
        w = (ssize_t)syscall(__NR_pwrite64, fd, buf, e.length, (long)e.start);
        free(buf);
        rec("IOCTL MEMERASE fd=%d start=%u len=%u -> %zd", fd, e.start, e.length, w);
        return 0;
    }
    return 1; /* not ours */
}

/*
 * The speech path's ioctl: CCCI_IOC_GET_MD_STATE, _IOR('C', 1, uint)
 * (drivers/misc/mediatek/include/mt-plat/mt_ccci_common.h).  The HAL wants
 * MD_STATE_READY == 2; the modem is absent here, so the recorder reports a
 * ready modem and everything after it is compared on the HAL's own terms.
 */
#define CCCI_IOC_GET_MD_STATE AUDIO_CCCI_IOC_GET_MD_STATE

int ioctl(int fd, int req, ...) {
    void* arg;
    va_list ap;
    int r;

    va_start(ap, req);
    arg = va_arg(ap, void*);
    va_end(ap);
    r = mtd_ioctl(fd, (unsigned long)(unsigned int)req, arg);
    if (r != 1) return r;
    if (fd >= 0 && fd_is_emulated(fd)) {
        unsigned long word = (unsigned long)arg;
        if (req == (int)CCCI_IOC_GET_MD_STATE && word) {
            *(uint32_t*)word = AUDIO_CCCI_MD_STATE_READY;
            rec("IOCTL fd=%d req=%#x -> MD_STATE_READY", fd, (unsigned)req);
            return 0;
        }
        rec("IOCTL fd=%d req=%#x arg=%#lx", fd, (unsigned)req, word);
        /* The kernel is absent: answer every request with ENOTTY so that the
         * HAL takes its error path, which is part of the comparison. */
        errno = ENOTTY;
        return -1;
    }
    return (int)syscall(__NR_ioctl, fd, req, arg);
}

/* Text files under /proc and /sys are served from $HALREC_FS. */
static FILE* fake_fopen(const char* path, const char* mode) {
    const char* root = getenv("HALREC_FS");
    char buf[512];
    FILE* f;
    size_t i;
    if (!root) return NULL;
    snprintf(buf, sizeof(buf), "%s/%s", root, path[0] == '/' ? path + 1 : path);
    for (i = 0; buf[i]; i++)
        if (buf[i] == '/')
            ;
    f = fopen(buf, mode);
    rec("FILE open %s -> %s", path, f ? buf : "(missing)");
    return f;
}

FILE* fopen(const char* path, const char* mode) {
    static FILE* (*real_fopen)(const char*, const char*);
    if (!real_fopen) real_fopen = dlsym(RTLD_NEXT, "fopen");
    if (path && (!strncmp(path, "/proc/", 6) || !strncmp(path, "/sys/", 5))) {
        FILE* f = fake_fopen(path, mode);
        if (f) return f;
    }
    return real_fopen(path, mode);
}

FILE* fopen64(const char* path, const char* mode) __attribute__((alias("fopen")));

/* The HAL logs through __android_log_print; with no logd here, catch it and
 * put it in the trace.  MTK's XLOG lines name the function they come from. */
int __android_log_print(int prio, const char* tag, const char* fmt, ...) {
    char msg[800];
    va_list ap;
    (void)prio;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    rec("LOG %s: %s", tag ? tag : "?", msg);
    return 0;
}

int __android_log_write(int prio, const char* tag, const char* text) {
    (void)prio;
    rec("LOG %s: %s", tag ? tag : "?", text ? text : "");
    return 0;
}

/* ------------------------------------ AudioSystem voice-unlock shims */

#define VU_STUB(ret, name, mangled, params, retval) \
    ret name params __asm__(mangled);               \
    ret name params { return retval; }
#define U __attribute__((unused))

VU_STUB(int, vu_ReadRefFromRing, "_ZN7android11AudioSystem15ReadRefFromRingEPvjS1_",
        (void* a U, uint32_t b U, void* c U), 0)
VU_STUB(int, vu_SetVoiceUnlockSRC, "_ZN7android11AudioSystem17SetVoiceUnlockSRCEjj",
        (uint32_t a U, uint32_t b U), 0)
VU_STUB(int, vu_stopVoiceUnlockDL, "_ZN7android11AudioSystem17stopVoiceUnlockDLEv", (void), 0)
VU_STUB(int, vu_startVoiceUnlockDL, "_ZN7android11AudioSystem18startVoiceUnlockDLEv", (void), 0)
VU_STUB(int, vu_GetVoiceUnlockULTime, "_ZN7android11AudioSystem20GetVoiceUnlockULTimeEPv",
        (void* a U), 0)
VU_STUB(int, vu_GetVoiceUnlockDLLatency, "_ZN7android11AudioSystem23GetVoiceUnlockDLLatencyEv",
        (void), 0)
VU_STUB(void*, vu_getVoiceUnlockDLInstance, "_ZN7android11AudioSystem24getVoiceUnlockDLInstanceEv",
        (void), NULL)
VU_STUB(int, vu_freeVoiceUnlockDLInstance, "_ZN7android11AudioSystem25freeVoiceUnlockDLInstanceEv",
        (void), 0)
