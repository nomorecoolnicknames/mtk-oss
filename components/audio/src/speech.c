// SPDX-License-Identifier: Apache-2.0
/*
 * Modem side of a voice call: the CCCI speech port, the speech parameter
 * records and the call control messages.  Kernel ABI values come from
 * platform/<family>-k<kernel>/audio_*.h, framework names from
 * audio_framework.h and tuning values from the run-time configuration;
 * SPEC.md section 7 has the protocol and the evidence.
 */
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

/* libcutils: the stock HAL reads the enhancement mask from a property. */
int property_get(const char* key, char* value, const char* default_value);

#include "audio_ccci.h"
#include "audio_config.h"
#include "audio_defaults.h"
#include "audio_framework.h"
#include "audio_generated.h"
#include "hal.h"

/* Message ids the AP sends (SPEC.md section 7). */
enum ccci_msg {
    MSG_SET_DL_GAIN = 0x2f00,
    MSG_SET_UL_GAIN = 0x2f01,
    MSG_SET_UL_MUTE = 0x2f02,
    MSG_SET_DL_MUTE = 0x2f03,
    MSG_SET_SIDETONE_GAIN = 0x2f04,
    MSG_SET_ENH1_DL_GAIN = 0x2f05,
    MSG_SET_MODEM_SAMPLING_RATE = 0x2f10,
    MSG_SPEECH_ON = 0x2f20,
    MSG_SPEECH_OFF = 0x2f21,
    MSG_SET_SPEECH_MODE = 0x2f22,
    MSG_SET_SPEECH_ENHANCEMENT_MASK = 0x2f24,
    MSG_RECORD_ON = 0x2f3c,
    MSG_RECORD_OFF = 0x2f3d,
    MSG_BGSOUND_ON = 0x2f43,
    MSG_BGSOUND_OFF = 0x2f44,
    MSG_BGSOUND_CONFIG = 0x2f45,
    MSG_SET_NB_PARAM = 0x2f71,
    MSG_SET_WB_PARAM = 0x2f73,
    MSG_MESSENGER_INIT = 0x2f76,
    MSG_SET_HAC_PARAM = 0x2f77,
};

/*
 * The three speech parameter blocks carry NVRAM records behind a six-byte
 * header: 0xa2a2, a type (7 for NB and WB, 17 for HAC), a 16-bit length, then
 * the record.  The LIDs and record sizes come from the generated stock table;
 * the HAC block sends the first speech_hac_send_len bytes (SPEC.md 7).
 * Records are read through libnvram's NVM_GetFileDesc/NVM_CloseFileDesc; if
 * libnvram is unavailable or the read fails, the block is not sent and the
 * reason is logged.
 */

typedef struct {
    int fd;
    int lid;
    bool is_read;
} nvram_fid;

typedef nvram_fid (*nvram_get_file_desc_fn)(int lid, int* rec_size, int* rec_num, bool is_read);
typedef bool (*nvram_close_file_desc_fn)(nvram_fid fid);

/* Speech mode numbers per output device (SPEC.md section 7). */
enum speech_mode {
    SPEECH_MODE_EARPIECE = 0,
    SPEECH_MODE_HEADSET = 1,
    SPEECH_MODE_SPEAKER = 2,
    SPEECH_MODE_BT = 3,
};

struct speech_driver {
    const struct audio_hal_config* config;
    int fd;
    int modem;
    audio_mode_t mode;
    audio_devices_t device;
    bool mic_mute_set;
    bool mic_mute;
    bool modem_away;     /* the port failed under us and has to be reopened */
    int acks_lost;       /* messages the modem never acknowledged */
    bool blocks_sent;    /* the parameter blocks went out for this call */
    bool speech_running;
    int dl_gain;       /* what the modem was last told, GAIN_UNSET when nothing */
    int enh1_dl_gain;
    int ul_gain;
    int sidetone_gain;
};

/* libnvram, resolved once: two symbols, and the library is only opened when a
 * call actually needs a record. */
static void* g_nvram;
static bool g_nvram_tried;
static nvram_get_file_desc_fn g_nvram_getfd;
static nvram_close_file_desc_fn g_nvram_closefd;

static bool nvram_open(void) {
    if (g_nvram_tried) return g_nvram != NULL;
    g_nvram_tried = true;
    g_nvram = dlopen("libnvram.so", RTLD_NOW);
    if (!g_nvram) {
        ALOGE("ccci: libnvram is not available (%s); no speech parameters", dlerror());
        return false;
    }
    g_nvram_getfd = (nvram_get_file_desc_fn)dlsym(g_nvram, "NVM_GetFileDesc");
    g_nvram_closefd = (nvram_close_file_desc_fn)dlsym(g_nvram, "NVM_CloseFileDesc");
    if (!g_nvram_getfd || !g_nvram_closefd) {
        ALOGE("ccci: libnvram has no NVM_GetFileDesc/NVM_CloseFileDesc");
        dlclose(g_nvram);
        g_nvram = NULL;
        return false;
    }
    return true;
}

/* Read one record into buf, at most len bytes of it.  Returns the number of
 * bytes read, or a negative errno. */
static int nvram_read_record(int lid, unsigned char* buf, int len) {
    nvram_fid fid;
    int rec_size = 0, rec_num = 0;
    ssize_t got;
    int rc;

    if (!nvram_open()) return -ENODEV;
    fid = g_nvram_getfd(lid, &rec_size, &rec_num, true);
    if (fid.fd < 0) {
        ALOGE("ccci: NVM_GetFileDesc(%d) failed: fd %d", lid, fid.fd);
        return -EIO;
    }
    if (len > rec_size) len = rec_size;
    got = read(fid.fd, buf, (size_t)len);
    rc = got > 0 ? (int)got : -EIO;
    if (got <= 0) ALOGE("ccci: reading NVRAM record %d failed: %s", lid, strerror(errno));
    g_nvram_closefd(fid);
    ALOGD("ccci: NVRAM record %d read %d of %d bytes", lid, rc, rec_size);
    return rc;
}

static unsigned long long mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000ull + (unsigned long long)ts.tv_nsec / 1000000ull;
}

/*
 * Whether the modem acknowledges this message, taken from the stock HAL's own
 * log: for these ids it prints "need ack message" and for the others "no need
 * ack message" (0x2f00..0x2f05, 0x2f10 and the 0x2f24 mask are unacknowledged).
 * It then waits for the ack before sending the next one, which is why it
 * writes exactly one packet against a modem that never answers.
 */
static bool ccci_needs_ack(uint16_t msg) {
    switch (msg) {
        case 0x2f20: /* speech on */
        case 0x2f21: /* speech off */
        case 0x2f22: /* speech mode */
        case 0x2f3c: /* record type */
        case 0x2f71: /* NB speech parameters */
        case 0x2f73: /* WB speech parameters */
        case 0x2f76: /* messenger init */
        case 0x2f77: /* HAC parameters */
            return true;
    }
    return false;
}

/* Timeout for one modem acknowledgement.  The stock HAL has no bound and can
 * hang on a silent modem; 100 ms is the replacement's own bound (SPEC.md 7). */
#define CCCI_ACK_TIMEOUT_MS 100

/* Wait for the modem's acknowledgement: the same 16-byte header with the id
 * and param in its reserved word (SPEC.md 7).  Other arrivals are dropped; a
 * port error marks the modem away and later messages are skipped. */
static int ccci_wait_ack(struct speech_driver* s, uint16_t msg, uint16_t param) {
    unsigned char buf[AUDIO_CCCI_MTU];
    unsigned long long deadline = mono_ms() + CCCI_ACK_TIMEOUT_MS;

    for (;;) {
        struct pollfd pfd;
        struct audio_ccci_header hdr;
        int rc, left;

        if (s->fd < 0 || s->modem_away) return -ENODEV;
        left = (int)(deadline - mono_ms());
        if (left < 0) left = 0;
        pfd.fd = s->fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        rc = poll(&pfd, 1, left);
        if (rc < 0) {
            if (errno == EINTR) continue;
            ALOGE("ccci: poll failed: %s", strerror(errno));
            s->modem_away = true;
            return -EIO;
        }
        if (rc == 0) break; /* nothing in time */
        rc = (int)read(s->fd, buf, sizeof buf);
        if (rc < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
            continue; /* poll said ready but the read raced: retry */
        if (rc < 16) {
            ALOGE("ccci: read for the ack of %#x returned %d: %s", msg, rc, strerror(errno));
            s->modem_away = true;
            return -EIO;
        }
        memcpy(&hdr, buf, sizeof hdr);
        if (hdr.data[0] == 0xffffffffu || hdr.reserved != (((uint32_t)msg << 16) | param)) {
            ALOGD("ccci: dropping a message the ack wait did not ask for");
            continue;
        }
        return 0;
    }
    s->acks_lost++;
    ALOGW("ccci: no ack for %#x param %#x (lost %d)", msg, param, s->acks_lost);
    return -ETIMEDOUT;
}

/* One packet in the form the message needs.  `extra` fills the reserved word
 * of a no-payload packet; the enhancement mask carries its dynamic half in
 * it (SPEC.md 7). */
static int ccci_send_extra(struct speech_driver* s, uint16_t msg, uint16_t param,
                           const void* payload, unsigned len, uint32_t extra) {
    unsigned char buf[AUDIO_CCCI_MTU];
    struct audio_ccci_header hdr;

    if (s->fd < 0) return -ENODEV;
    memset(&hdr, 0, sizeof hdr);
    hdr.channel = AUDIO_CCCI_CHANNEL_PCM_TX;
    if (payload && len) {
        hdr.data[0] = 0; /* form B: offset 0 */
        hdr.data[1] = len;
        hdr.reserved = ((uint32_t)msg << 16) | param;
        if (len > AUDIO_CCCI_MTU - sizeof hdr) len = AUDIO_CCCI_MTU - sizeof hdr;
        memcpy(buf + sizeof hdr, payload, len);
        len += sizeof hdr;
    } else {
        hdr.data[0] = 0xffffffffu; /* form A */
        hdr.data[1] = ((uint32_t)msg << 16) | param;
        hdr.reserved = extra;
        len = sizeof hdr;
    }
    memcpy(buf, &hdr, sizeof hdr);
    /* The order in which the HAL decides to send messages, for the test that
     * compares it with the stock HAL's queue (tests/ccci_queue.py). */
    ALOGI("ccci: queue 0x%04x param 0x%04x len %u", msg, param, len);
    if (s->modem_away) return -ENODEV;
    if (write(s->fd, buf, len) != (ssize_t)len) {
        ALOGE("ccci: write(msg %#x) failed: %s", msg, strerror(errno));
        if (errno == EIO || errno == ENODEV || errno == EBADF || errno == ETXTBSY) {
            /*
             * The port is gone: the modem has reset (ENODEV while it boots,
             * ETXTBSY while it is in EXCEPTION, port_char.c:400-413), or the
             * node was closed under us.  Say so once and stop writing; the
             * call keeps its audio path, the modem side is re-opened at the
             * next call.
             */
            s->modem_away = true;
            ALOGW("ccci: the modem port failed, signalling is off until the next call");
        }
        return -EIO;
    }
    if (ccci_needs_ack(msg)) return ccci_wait_ack(s, msg, param);
    return 0;
}

static int ccci_send(struct speech_driver* s, uint16_t msg, uint16_t param, const void* payload,
                     unsigned len) {
    return ccci_send_extra(s, msg, param, payload, len, 0);
}

/* Open the port and wait for the modem to be ready (SPEC.md 7). */
static int speech_reopen(struct speech_driver* s) {
    unsigned state = 0;
    int tries;

    if (s->fd >= 0) close(s->fd);
    s->fd = open(AUDIO_CCCI_AUD_DEV, O_RDWR);
    if (s->fd < 0) {
        ALOGE("ccci: cannot open %s: %s", AUDIO_CCCI_AUD_DEV, strerror(errno));
        return -ENODEV;
    }
    s->modem_away = false;
    s->acks_lost = 0;
    /* At most 3 s: this runs inside setMode(), and audioserver aborts itself
     * when a call into it takes 5 s (frameworks/av TimeCheck). */
    for (tries = 0; tries < 30; tries++) {
        state = 0;
        if (ioctl(s->fd, AUDIO_CCCI_IOC_GET_MD_STATE, &state) == 0 &&
            state == AUDIO_CCCI_MD_STATE_READY)
            break;
        usleep(100 * 1000);
    }
    if (state != AUDIO_CCCI_MD_STATE_READY)
        ALOGW("ccci: modem state %u, call control will be best effort", state);
    ALOGI("ccci: %s open, modem state %u", AUDIO_CCCI_AUD_DEV, state);
    /* Messenger handshake sent once when the messenger starts. */
    ccci_send(s, MSG_MESSENGER_INIT, 0, NULL, 0);
    return 0;
}

struct speech_driver* speech_open(const struct audio_hal_config* cfg) {
    struct speech_driver* s = calloc(1, sizeof(*s));

    if (!s) return NULL;
    s->config = cfg;
    s->fd = -1;
    s->modem = SPEECH_MODEM_1;
    if (speech_reopen(s)) {
        free(s);
        return NULL;
    }
    return s;
}

void speech_close(struct speech_driver* s) {
    if (!s) return;
    if (s->fd >= 0) close(s->fd);
    free(s);
}

/* The stock HAL sends a gain only when it differs from the last one and
 * forgets them all at the end of a call (SetDownlinkGain(), CleanGainValue()). */
#define GAIN_UNSET 0x7fff

static void gains_forget(struct speech_driver* s) {
    s->dl_gain = s->enh1_dl_gain = s->ul_gain = s->sidetone_gain = GAIN_UNSET;
}

static void gain_send(struct speech_driver* s, uint16_t msg, int* last, int gain) {
    if (*last == gain) return;
    *last = gain;
    ccci_send(s, msg, (uint16_t)gain, NULL, 0);
}

int speech_on(struct speech_driver* s) {
    if (!s) return -ENODEV;
    gains_forget(s);
    s->speech_running = true;
    return ccci_send(s, MSG_SPEECH_ON, 0, NULL, 0);
}

int speech_off(struct speech_driver* s) {
    if (!s) return -ENODEV;
    s->speech_running = false;
    return ccci_send(s, MSG_SPEECH_OFF, 0, NULL, 0);
}

/*
 * The speech mode is the only thing the modem learns about the route: MTK
 * numbers it by output device, and never by audio_mode (SPEC.md 7).
 */
static uint16_t speech_mode_for(audio_devices_t device) {
    switch (device) {
        case AUDIO_DEVICE_OUT_EARPIECE:
            return SPEECH_MODE_EARPIECE;
        case AUDIO_DEVICE_OUT_WIRED_HEADSET:
        case AUDIO_DEVICE_OUT_WIRED_HEADPHONE:
            return SPEECH_MODE_HEADSET;
        case AUDIO_DEVICE_OUT_BLUETOOTH_SCO:
        case AUDIO_DEVICE_OUT_BLUETOOTH_SCO_HEADSET:
        case AUDIO_DEVICE_OUT_BLUETOOTH_SCO_CARKIT:
            return SPEECH_MODE_BT;
        case AUDIO_DEVICE_OUT_SPEAKER:
            return SPEECH_MODE_SPEAKER;
        /* No stream open yet: the earpiece mode is sent (SPEC.md 7). */
        default:
            return SPEECH_MODE_EARPIECE;
    }
}

/* The three parameter blocks, in the order the stock HAL sends them: NB, HAC,
 * then WB.  A block whose record cannot be read is skipped and logged. */
static int speech_send_block(struct speech_driver* s, uint16_t msg, uint8_t type, int lid,
                             int len) {
    unsigned char payload[6 + AUDIO_NVRAM_SPEECH_WB_RECORD_SIZE];
    int got;

    if (len > AUDIO_NVRAM_SPEECH_WB_RECORD_SIZE) return -EINVAL;
    got = nvram_read_record(lid, payload + 6, len);
    if (got <= 0) {
        ALOGW("ccci: no NVRAM record %d, %#x not sent", lid, msg);
        return got < 0 ? got : -EIO;
    }
    payload[0] = 0xa2;
    payload[1] = 0xa2;
    payload[2] = type;
    payload[3] = 0;
    payload[4] = (unsigned char)(got & 0xff);
    payload[5] = (unsigned char)((got >> 8) & 0xff);
    return ccci_send(s, msg, (uint16_t)(got + 6), payload, (unsigned)(got + 6));
}

/* The enhancement mask comes from AUDIO_FRAMEWORK_PROP_SPEECH_ENH_MASK: the
 * main half is the message parameter, the dynamic half the reserved word
 * (SPEC.md 7).  The fallback when the property is unset is a configuration
 * value. */
static void speech_send_mask(struct speech_driver* s) {
    char value[64];
    const char* def =
            s->config ? s->config->speech_enh_mask : AUDIO_DEFAULT_SPEECH_ENH_MASK;
    unsigned main_mask = 0xffbf, dynamic = 0xffffff9e;
    char* end;

    if (def && def[0]) {
        main_mask = (unsigned)strtoul(def, &end, 0);
        if (end && *end) dynamic = (unsigned)strtoul(end, NULL, 0);
    }
    property_get(AUDIO_FRAMEWORK_PROP_SPEECH_ENH_MASK, value, def);
    if (value[0]) {
        main_mask = (unsigned)strtoul(value, &end, 0);
        if (end && *end) dynamic = (unsigned)strtoul(end, NULL, 0);
    }
    ccci_send_extra(s, MSG_SET_SPEECH_ENHANCEMENT_MASK, (uint16_t)main_mask, NULL, 0, dynamic);
}

static void speech_send_params(struct speech_driver* s) {
    int nb, wb, hac = 0;

    if (s->blocks_sent) return;
    nb = speech_send_block(s, MSG_SET_NB_PARAM, 7, AUDIO_NVRAM_SPEECH_NB_LID,
                           AUDIO_NVRAM_SPEECH_NB_RECORD_SIZE);
    if (AUDIO_STOCK_HAC)
        hac = speech_send_block(s, MSG_SET_HAC_PARAM, 17, AUDIO_NVRAM_SPEECH_HAC_LID,
                                s->config ? s->config->speech_hac_send_len
                                          : AUDIO_DEFAULT_SPEECH_HAC_SEND_LEN);
    wb = speech_send_block(s, MSG_SET_WB_PARAM, 7, AUDIO_NVRAM_SPEECH_WB_LID,
                           AUDIO_NVRAM_SPEECH_WB_RECORD_SIZE);
    speech_send_mask(s);
    s->blocks_sent = true;
    ALOGI("ccci: speech parameters NB=%d HAC=%d WB=%d", nb, hac, wb);
}

void speech_set_mode_state(struct speech_driver* s, audio_mode_t mode) {
    if (s) s->mode = mode;
}

int speech_set_mode(struct speech_driver* s, audio_mode_t mode) {
    if (!s) return -ENODEV;
    s->mode = mode;
    if (mode != AUDIO_MODE_IN_CALL && mode != AUDIO_MODE_IN_COMMUNICATION) return 0;
    /* Every call sends its parameter blocks again; the messenger object and
     * its port survive from the previous call. */
    s->blocks_sent = false;
    /* A modem reset during the last call left the port dead; a new call gets a
     * new port rather than a silent one. */
    if (s->fd < 0 || s->modem_away) speech_reopen(s);
    ccci_send(s, MSG_SET_SIDETONE_GAIN, 0, NULL, 0);
    ccci_send(s, MSG_SET_MODEM_SAMPLING_RATE, AUDIO_PCM_VOICE_RATE, NULL, 0);
    speech_send_params(s);
    ccci_send(s, MSG_SET_SPEECH_MODE, speech_mode_for(s->device), NULL, 0);
    return 0;
}

int speech_set_route(struct speech_driver* s, audio_devices_t device) {
    if (!s) return -ENODEV;
    s->device = device;
    if (s->mode != AUDIO_MODE_IN_CALL) return 0;
    return ccci_send(s, MSG_SET_SPEECH_MODE, speech_mode_for(device), NULL, 0);
}

/* Opening a stream inside a call: playback sends BGSoundOn and BGSoundConfig
 * (param 0x00ff); capture sends the uplink gain and the record type (SPEC.md
 * section 7). */
int speech_call_output_opened(struct speech_driver* s) {
    if (!s) return -ENODEV;
    ccci_send(s, MSG_BGSOUND_ON, 0, NULL, 0);
    return ccci_send(s, MSG_BGSOUND_CONFIG, 0x00ff, NULL, 0);
}

int speech_record_on(struct speech_driver* s, audio_devices_t out) {
    if (!s) return -ENODEV;
    gain_send(s, MSG_SET_UL_GAIN, &s->ul_gain, volume_call_uplink_gain(out));
    return ccci_send(s, MSG_RECORD_ON, 0, NULL, 0);
}

/* The capture stream of the call was closed (RecordOff(record_type_t)). */
int speech_record_off(struct speech_driver* s) {
    return s ? ccci_send(s, MSG_RECORD_OFF, 0, NULL, 0) : -ENODEV;
}

/* The last stream of the call side went away: the modem stops mixing it in. */
int speech_call_output_closed(struct speech_driver* s) {
    return s ? ccci_send(s, MSG_BGSOUND_OFF, 0, NULL, 0) : -ENODEV;
}

/*
 * The modem's part of the in-call volume: the downlink gain left over by the
 * analog one, and the digital part of the microphone gain.  A SCO headset does
 * both itself and gets 0 everywhere; without an output device only the
 * sidetone is set (ApplyVoiceGain(), SPEC.md section 7).
 */
int speech_set_volume(struct speech_driver* s, audio_devices_t device, float volume) {
    const audio_devices_t sco =
            AUDIO_DEVICE_OUT_BLUETOOTH_SCO | AUDIO_DEVICE_OUT_BLUETOOTH_SCO_HEADSET;
    const audio_devices_t wired = AUDIO_DEVICE_OUT_EARPIECE | AUDIO_DEVICE_OUT_SPEAKER |
                                  AUDIO_DEVICE_OUT_WIRED_HEADSET |
                                  AUDIO_DEVICE_OUT_WIRED_HEADPHONE;

    if (!s) return -ENODEV;
    if (!s->speech_running) return 0;
    if (device & (wired | sco)) {
        gain_send(s, MSG_SET_DL_GAIN, &s->dl_gain, volume_call_downlink_gain(device, volume));
        gain_send(s, MSG_SET_ENH1_DL_GAIN, &s->enh1_dl_gain, 0);
        gain_send(s, MSG_SET_UL_GAIN, &s->ul_gain,
                  device & sco ? 0 : volume_call_uplink_gain(device));
    }
    gain_send(s, MSG_SET_SIDETONE_GAIN, &s->sidetone_gain, 0);
    return 0;
}

/* set_mic_mute: the uplink mute, one message per change. */
int speech_mic_mute(struct speech_driver* s, bool mute) {
    if (!s) return -ENODEV;
    if (s->mic_mute_set && s->mic_mute == mute) return 0;
    s->mic_mute_set = true;
    s->mic_mute = mute;
    return ccci_send(s, MSG_SET_UL_MUTE, mute ? 1 : 0, NULL, 0);
}
