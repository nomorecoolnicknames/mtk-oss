// SPDX-License-Identifier: Apache-2.0
/*
 * Open vendor RIL for MediaTek MT6735/MT6737 boards (32-bit userspace).
 * Structure follows hardware/ril/reference-ril with the MTK specifics:
 * the multiplexed channel set created by gsm0710muxd, the RIL_InitSocket
 * entry point, and the AT commands the MTK modem understands.  SPEC.md has
 * the per-request contract and the kernel ABI is in platform/mt6735-k3.18/
 * ril*.h; per-phone values come from ril.conf (components/ril/CONFIG.md).
 */
#define LOG_TAG "mtk-ril"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "at_tok.h"
#include "atchannel.h"
#include "ccmni.h"
#include "ril_config.h"
#include "ril_defaults.h"
#include "ril_framework.h"
#include "ril_stock_generated.h"
#include "ril_types.h"

#ifdef ANDROID
#include <android/log.h>
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)
#else
/* test build has no liblog: print to the process output */
#define LOGI(...)            \
    do {                     \
        printf(__VA_ARGS__); \
        printf("\n");        \
        fflush(stdout);      \
    } while (0)
#define LOGE(...)                     \
    do {                              \
        fprintf(stderr, __VA_ARGS__); \
        fprintf(stderr, "\n");        \
    } while (0)
#endif

/* cutils: property_value_max, and the two functions this file uses. Pulling in
 * <cutils/properties.h> is not possible for the armcc test build, so the
 * prototypes are spelled out here (they match bionic's header). */
#define PROPERTY_VALUE_MAX 92
#ifdef __cplusplus
extern "C" {
#endif
int property_get(const char* key, char* value, const char* default_value);
int property_set(const char* key, const char* value);
#ifdef __cplusplus
}
#endif

/* Channel nodes come from the phone's stock RIL table; channel_count in
 * ril.conf sets how many of them this board's multiplexer creates.  Channel
 * ids follow ril_types.h. */
struct chan_desc {
    const char* path;
    const char* name;
    RILChannelId id;
};

#define X(idx, path, name) {path, name, (RILChannelId)(idx)},
static const struct chan_desc s_chan_desc[RIL_STOCK_CHANNEL_COUNT] = {RIL_STOCK_CHANNELS(X)};
#undef X
#define MAXCHAN RIL_SUPPORT_CHANNELS

_Static_assert(RIL_DEFAULT_CHANNEL_COUNT <= RIL_STOCK_CHANNEL_COUNT,
               "platform default wants more channels than the stock table has");
_Static_assert(RIL_URC == 0 && RIL_CMD_1 == 1 && RIL_CMD_2 == 2 && RIL_CMD_3 == 3 &&
                       RIL_CMD_4 == 4 && RIL_ATCI == 5 && RIL_URC2 == 6 && RIL_CMD2_1 == 7 &&
                       RIL_CMD2_2 == 8 && RIL_CMD2_3 == 9 && RIL_CMD2_4 == 10 && RIL_ATCI2 == 11,
               "channel table order must match RILChannelId");

struct sim_io_response {
    int sw1;
    int sw2;
    char* data;
};

static char* ucs2be_hex_to_utf8(const char* hex, int strip_first_word);
static char* bytes_hex_to_latin1_utf8(const char* hex);
struct cell_entry;
static int parse_cell_line(const char* line, int urc_mode, struct cell_entry*** out_pp, int* out_n);
static int parse_ecsq(const char* line, int ss[16]);
static int note_ps_capability(const char* line);
static void free_cell_list(struct cell_entry** pp, int n);

/* ------------------------------------------------------------------ */
static const struct RIL_EnvSocket* s_env;
static struct ril_config s_config;
static ATChannel* s_chan[MAXCHAN];
static pthread_mutex_t s_requestLock = PTHREAD_MUTEX_INITIALIZER;
static int s_started;

/* Everything the framework can ask about belongs to one SIM slot: the radio
 * state, the card, the IMSI, the operator, the restricted state and the
 * pending STK/broadcast/SMS state.  The stock library keeps the same split
 * (SPEC.md section 10): one RIL socket per slot, each with its own state. */
struct slot {
    RIL_RadioState radioState;
    int simReady;
    char operNumeric[16];
    int restrictedValid;
    int restrictedState;
    RIL_CardStatus_v6 card;
    char imsi[64];
    int stkRunning;
    char* stkPendingPayload;
    int bcastLen;
};
static struct slot s_slot[RIL_SOCKET_NUM];

/* The incoming SMS is modem-wide: one message arrives for the modem and
 * whichever socket acknowledges it consumes the state (stock:
 * showCurrIncomingSmsType, read at 0x2f29c in requestSMSAcknowledge, is a
 * single global, so a message that arrived on the first slot's channel is
 * acknowledged from the second slot's socket as well). */
static int s_smsIncomingType;
static int s_pendingSmsPdu;

/* Which slots the modem currently serves, as the AT+EFUN bit mask the stock
 * sends: bit 0 the first slot, bit 1 the second (SPEC.md section 4). */
static int s_slotOnMask;

/* The slot whose request is being served.  onRequest holds s_requestLock for
 * the whole request, and libril gives every socket its own request thread, so
 * a plain global is stable here. */
static RIL_SOCKET_ID s_sock = RIL_SOCKET_1;

/* Device-wide caches: one modem, so one IMEI, one IMEISV, one baseband
 * version, whatever the slot. */
static char s_imeiCache[64];
static char s_imeisvCache[64];
static char s_basebandCache[128];
static int s_bandGsm, s_bandUmts, s_bandLte1, s_bandLte2;
static int s_dial_index;

/* The slot of the request being served. */
static struct slot* cur_slot(void) {
    return &s_slot[s_sock];
}

/* The slot a channel belongs to: each set holds six channels (ril_types.h). */
static RIL_SOCKET_ID slot_of_channel(RILChannelId id) {
    return id >= RIL_CHANNEL_OFFSET ? RIL_SOCKET_2 : RIL_SOCKET_1;
}

/* channel helpers ---------------------------------------------------- */
static ATChannel* chan_by_id(RILChannelId id) {
    if (id < 0 || id >= MAXCHAN) return NULL;
    return s_chan[id];
}

static RILChannelId token_channel(RIL_Token t, RIL_SOCKET_ID sock) {
    RILChannelId id = -1;
    if (s_env && s_env->QueryMyChannelId) id = s_env->QueryMyChannelId(t);
    if (id < 0 || id >= MAXCHAN) {
        /* No channel hint: commands default to RIL_CMD_3 (SPEC.md §3). */
        id = RIL_CMD_3;
    }
    if (sock == RIL_SOCKET_2 && id < RIL_CHANNEL_OFFSET)
        id = (RILChannelId)(id + RIL_CHANNEL_OFFSET);
    return id;
}

/* a channel of one slot's set: the sets are six channels apart */
static ATChannel* chan_sel(RIL_SOCKET_ID sock, RILChannelId base) {
    return chan_by_id((RILChannelId)(base + (sock == RIL_SOCKET_2 ? RIL_CHANNEL_OFFSET : 0)));
}

/* the channel a request uses: its own if it has one, else CMD_3 of the set */
static ATChannel* req_channel(RIL_Token t, RIL_SOCKET_ID sock) {
    ATChannel* c = chan_by_id(token_channel(t, sock));
    if (c) return c;
    c = chan_sel(sock, RIL_CMD_3);
    if (c) return c;
    return chan_sel(sock, RIL_CMD_1);
}

static void complete(RIL_Token t, RIL_Errno e, void* data, size_t len) {
    s_env->OnRequestComplete(t, e, data, len);
}

static void complete_int(RIL_Token t, RIL_Errno e, int v) {
    s_env->OnRequestComplete(t, e, &v, sizeof(v));
}

static void unsol(int id, const void* data, size_t len, RIL_SOCKET_ID sock) {
    if (s_env && s_env->OnUnsolicitedResponse) s_env->OnUnsolicitedResponse(id, data, len, sock);
}

static void emit_restricted_state(int state, RIL_SOCKET_ID sock) {
    struct slot* sl = &s_slot[sock];
    if (sl->restrictedValid && sl->restrictedState == state) return;
    sl->restrictedValid = 1;
    sl->restrictedState = state;
    unsol(RIL_UNSOL_RESTRICTED_STATE_CHANGED, &state, sizeof(state), sock);
}

static void emit_sim_status_changed(RIL_SOCKET_ID sock) {
    unsol(RIL_UNSOL_RESPONSE_SIM_STATUS_CHANGED, NULL, 0, sock);
}

/* getPINretryCount 0x1f89c: AT+EPINC, +EPINC: four ints (missing fields stay
 * -1), filled into pin1, pin2, puk1, puk2 in that order. */
static void fetch_pin_retries(RIL_Token t, int out[4]) {
    ATChannel* c = req_channel(t, s_sock);
    ATResponse* p = NULL;
    char buf[128];
    char* q;
    int i;

    out[0] = out[1] = out[2] = out[3] = -1;
    if (!c || at_send_command_singleline(c, "AT+EPINC", "+EPINC:", &p) < 0) goto done;
    if (!p || at_response_count(p) <= 0) goto done;
    snprintf(buf, sizeof(buf), "%s", at_response_line(p, 0));
    q = buf;
    if (at_tok_start(&q) < 0) goto done;
    for (i = 0; i < 4; i++) {
        if (!at_tok_hasmore(&q) && i > 0) break;
        if (at_tok_nextint(&q, &out[i]) < 0) break;
    }
done:
    at_response_free(p);
}

/* Map +CPIN: to the stock SIM-status enum; SPEC.md §7. */
static int cpin_state_from_line(const char* line) {
    char buf[128];
    char* q;
    char* s = NULL;
    snprintf(buf, sizeof(buf), "%s", line ? line : "");
    q = buf;
    if (at_tok_start(&q) < 0 || at_tok_nextstr(&q, &s) < 0 || !s) return 0;
    if (!strcmp(s, "READY")) return 2;
    if (!strcmp(s, "SIM PIN")) return 3;
    if (!strcmp(s, "SIM PUK")) return 4;
    if (!strcmp(s, "PH-NET PIN") || !strcmp(s, "PH-NET PUK")) return 0xa;
    if (!strcmp(s, "PH-NETSUB PIN") || !strcmp(s, "PH-NETSUB PUK")) return 0xb;
    if (!strcmp(s, "PH-SP PIN") || !strcmp(s, "PH-SP PUK")) return 0xc;
    if (!strcmp(s, "PH-CORP PIN") || !strcmp(s, "PH-CORP PUK")) return 0xd;
    if (!strcmp(s, "PH-FSIM PIN") || !strcmp(s, "PH-FSIM PUK")) return 0xe;
    return 0;
}

static int query_cpin_state(ATChannel* c) {
    ATResponse* p = NULL;
    int st;
    if (!c || at_send_command_singleline(c, "AT+CPIN?", "+CPIN:", &p) < 0) {
        at_response_free(p);
        return 0;
    }
    st = at_response_count(p) > 0 ? cpin_state_from_line(at_response_line(p, 0)) : 0;
    at_response_free(p);
    return st;
}

/* ------------------------------------------------------------------ */
/* STK proactive command URC (+STKPCI: 0,"<hex>"): the only path that
 * reaches onSimRefresh 0x250ac.  The REFRESH command type is 0x01 in the
 * command-details TLV; the low nibble of its qualifier selects SIM_FILE_UPDATE
 * etc., and the payload carries an optional AID/file list.  We decode the
 * fields for the RIL_UNSOL_SIM_REFRESH response (1017). */
static int hexval(int c);

static int hex2_at(const char* s, int off) {
    int a, b;
    if (!s || (int)strlen(s) <= off + 1) return -1;
    a = hexval(s[off]);
    b = hexval(s[off + 1]);
    if (a < 0 || b < 0) return -1;
    return (a << 4) | b;
}

static int stk_decode_aid(const char* r5, const char** aid) {
    int len = r5 ? (int)strlen(r5) : 0;
    int r7, r4;
    *aid = NULL;
    if (len <= 0x25) return 0;
    r7 = hex2_at(r5, 0x12);
    if (r7 < 0) return -1;
    if ((r7 & ~0x80) == 0x12) {
        int b = hex2_at(r5, 0x14);
        if (b < 0) return -1;
        if (b <= 0x7e)
            r4 = b * 2 + 0x16;
        else {
            int b2 = hex2_at(r5, 0x16);
            if (b2 < 0) return -1;
            r4 = b2 * 2 + 0x18;
        }
        r7 = hex2_at(r5, r4);
        if (r7 < 0) return -1;
    } else {
        r4 = 0x12;
    }
    if ((r7 & ~0x80) == 0x2f) {
        int l = hex2_at(r5, r4 + 2);
        if (l < 0) return -1;
        r4 += 4;
        *aid = r5 + r4;
        return l * 2;
    }
    return -1;
}

/* The file-list decoder scans four-hex-digit entries "<tag>F<id>" inside the
 * REFRESH payload returns a string of EF ids, or NULL when the payload is too
 * short to contain one. */
static char* stk_decode_ef(const char* r5) {
    int len = r5 ? (int)strlen(r5) : 0;
    int off, count, i;
    char tmp[4096];
    int o = 0;
    if (len <= 0x16) return NULL;
    {
        int b = hex2_at(r5, 0x14);
        if (b < 0) return NULL;
        off = b < 0x38 ? 0x16 : 0x18;
    }
    if (off + 2 > len) return NULL;
    count = hex2_at(r5, off);
    if (count <= 0) return NULL;
    off += 2;
    for (i = 0; i < count && off + 4 <= len; i++, off += 4) {
        int b0 = hex2_at(r5, off);
        int b1 = hex2_at(r5, off + 2);
        if (b0 < 0 || b1 < 0) break;
        if (((b0 & 0xfb) == 0x32 || b0 == 0x34) && b1 == 0x46) {
            if (o + 6 < (int)sizeof(tmp)) {
                memcpy(tmp + o, r5 + off, 4);
                o += 4;
                tmp[o] = 0;
            }
        }
    }
    return o ? strdup(tmp) : NULL;
}

static void handle_stk_proactive(const char* payload, RIL_SOCKET_ID sock) {
    int off_cmd, off_r5, cmdtype;
    if (!payload || strlen(payload) < 12) return;
    off_cmd = payload[2] < '8' ? 10 : 12;
    off_r5 = off_cmd - 6;
    cmdtype = hex2_at(payload, off_cmd);
    if (cmdtype < 0) return;
    cmdtype &= 0x7f;
    if (cmdtype == 0x01) { /* REFRESH */
        const char* r5 = payload + off_r5;
        char typ = strlen(r5) > 9 ? r5[9] : 0;
        int result = -1;
        char* ef = NULL;
        const char* aid = NULL;
        char* aidcopy = NULL;
        switch (typ) {
            case '0':
                result = 4;
                stk_decode_aid(r5, &aid);
                break;
            case '1':
                result = 0;
                ef = stk_decode_ef(r5);
                stk_decode_aid(r5, &aid);
                break;
            case '2':
                result = 5;
                ef = stk_decode_ef(r5);
                stk_decode_aid(r5, &aid);
                break;
            case '3':
                result = 1;
                stk_decode_aid(r5, &aid);
                break;
            case '4':
                result = 2;
                stk_decode_aid(r5, &aid);
                break;
            case '5':
                result = 3;
                stk_decode_aid(r5, &aid);
                break;
            case '6':
                result = 6;
                ef = stk_decode_ef(r5);
                stk_decode_aid(r5, &aid);
                break;
            default:
                result = -1;
                break;
        }
        if (result >= 0) {
            struct {
                int result;
                char* ef_id;
                char* aid;
            } rsp;
            if (aid) {
                int alen = 0;
                /* decodeStkRefreshAid returns a length; copy just that slice */
                int r7 = hex2_at(r5, 0x12);
                int r4;
                if (r7 >= 0 && (r7 & ~0x80) == 0x12) {
                    int b = hex2_at(r5, 0x14);
                    if (b >= 0 && b <= 0x7e)
                        r4 = b * 2 + 0x16;
                    else {
                        int b2 = hex2_at(r5, 0x16);
                        r4 = b2 < 0 ? 0x12 : b2 * 2 + 0x18;
                    }
                    alen = hex2_at(r5, r4 + 2);
                    if (alen >= 0) alen *= 2;
                } else {
                    alen = hex2_at(r5, 0x12);
                }
                if (alen < 0) alen = (int)strlen(aid);
                aidcopy = malloc(alen + 1);
                if (aidcopy) {
                    memcpy(aidcopy, aid, alen);
                    aidcopy[alen] = 0;
                    aid = aidcopy;
                }
            }
            rsp.result = result;
            rsp.ef_id = ef;
            rsp.aid = (char*)(aid ? aid : NULL);
            unsol(RIL_UNSOL_SIM_REFRESH, &rsp, sizeof(rsp), sock);
            free(aidcopy);
            free(ef);
        }
    }
    /* Every +STKPCI: 0 proactive command is also forwarded as the raw payload
     * string to RIL_UNSOL_STK_PROACTIVE_COMMAND (1013). */
    unsol(RIL_UNSOL_STK_PROACTIVE_COMMAND, payload, strlen(payload), sock);
}

static int hex_nibble(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void on_unsol_line(const char* line, void* ctx) {
    /* The line arrived on one slot's notification channel; that slot gets the
     * unsolicited response (SPEC.md section 3). */
    RIL_SOCKET_ID sock = slot_of_channel((RILChannelId)(intptr_t)ctx);
    struct slot* sl = &s_slot[sock];

    if (!strncmp(line, "+CIEV: 7", 8)) {
        char buf[128], *p;
        int f1 = 0, f2 = 0;
        snprintf(buf, sizeof(buf), "%s", line);
        p = buf;
        if (at_tok_start(&p) == 0 && at_tok_nextint(&p, &f1) >= 0 && at_tok_nextint(&p, &f2) >= 0 &&
            f2 >= 1 && f2 <= 3) {
            unsol(RIL_UNSOL_SIM_SMS_STORAGE_FULL, NULL, 0, sock);
        }
        return;
    }
    if (!strncmp(line, "+CIEV: 9", 8)) {
        char buf[128], *p;
        int v = 0;
        char* tok = NULL;
        snprintf(buf, sizeof(buf), "%s", line);
        p = buf;
        if (at_tok_start(&p) == 0 && at_tok_nextint(&p, &v) >= 0 && v == 9 &&
            at_tok_nextstr(&p, &tok) >= 0 && tok) {
            char out[96];
            size_t l = strlen(tok);
            if (l > 40) l = 40;
            memcpy(out, tok, l);
            out[l] = 0;
            if (p && *p) {
                /* The remainder is concatenated verbatim, quotes kept. */
                size_t r = strlen(p);
                if (l + r < sizeof(out) - 1) {
                    memcpy(out + l, p, r);
                    out[l + r] = 0;
                }
            }
            if (out[0] && (l > 0)) unsol(RIL_UNSOL_NITZ_TIME_RECEIVED, out, 4, sock);
        }
        return;
    }
    if (!strncmp(line, "+CTZV:", 6)) {
        /* onNitzTzReceived: current UTC time formatted with the tz text */
        char buf[128], *p;
        char* rest;
        time_t now = time(NULL);
        struct tm* tmv = gmtime(&now);
        snprintf(buf, sizeof(buf), "%s", line);
        p = buf;
        if (at_tok_start(&p) == 0 && tmv) {
            rest = p;
            while (*rest == ' ') rest++;
            {
                char out[96];
                snprintf(out, sizeof(out), "%02d/%02d/%02d,%02d:%02d:%02d%s", tmv->tm_year % 100,
                         tmv->tm_mon + 1, tmv->tm_mday, tmv->tm_hour, tmv->tm_min, tmv->tm_sec,
                         rest);
                unsol(RIL_UNSOL_NITZ_TIME_RECEIVED, out, 4, sock);
            }
        }
        return;
    }
    if (!strncmp(line, "+CSSI:", 6) || !strncmp(line, "+CSSU:", 6)) {
        char buf[256], *p;
        int is_cssu = !strncmp(line, "+CSSU:", 6);
        struct {
            int notificationType;
            int code;
            int index;
            int type;
            char* number;
        } n;
        memset(&n, 0, sizeof(n));
        n.notificationType = is_cssu;
        snprintf(buf, sizeof(buf), "%s", line);
        p = buf;
        if (at_tok_start(&p) < 0) return;
        if (at_tok_nextint(&p, &n.code) < 0) return;
        if (at_tok_hasmore(&p) && at_tok_nextint(&p, &n.index) < 0) return;
        if (is_cssu && at_tok_hasmore(&p)) {
            char* num = NULL;
            at_tok_nextstr(&p, &num);
            n.number = num;
            if (at_tok_hasmore(&p)) at_tok_nextint(&p, &n.type);
        }
        unsol(RIL_UNSOL_SUPP_SVC_NOTIFICATION, &n, sizeof(n), sock);
        return;
    }
    if (!strncmp(line, "+CBM:", 5)) {
        char buf[128], *p;
        int len = 0;
        snprintf(buf, sizeof(buf), "%s", line);
        p = buf;
        if (at_tok_start(&p) == 0 && at_tok_nextint(&p, &len) >= 0 && len > 0 && len <= 512)
            sl->bcastLen = len;
        return;
    }
    if (sl->bcastLen > 0) {
        int len = sl->bcastLen;
        size_t lineLen = strlen(line);
        sl->bcastLen = 0;
        if ((int)lineLen == 2 * len) {
            unsigned char* raw = malloc(len);
            int ok = raw != NULL, i;
            for (i = 0; i < len && ok; i++) {
                int h = hex_nibble(line[2 * i]), l = hex_nibble(line[2 * i + 1]);
                if (h < 0 || l < 0)
                    ok = 0;
                else
                    raw[i] = (unsigned char)((h << 4) | l);
            }
            if (ok) unsol(RIL_UNSOL_RESPONSE_NEW_BROADCAST_SMS, raw, (size_t)len, sock);
            free(raw);
        }
        return;
    }

    if (!strncmp(line, "+STKPCI: 0", 10)) {
        char buf[1024];
        char *p, *payload = NULL;
        int n = 0;
        snprintf(buf, sizeof(buf), "%s", line);
        p = buf;
        if (at_tok_start(&p) == 0 && at_tok_nextint(&p, &n) >= 0 &&
            at_tok_nextstr(&p, &payload) >= 0 && payload) {
            if (!sl->stkRunning) {
                free(sl->stkPendingPayload);
                sl->stkPendingPayload = strdup(payload);
            } else {
                handle_stk_proactive(payload, sock);
            }
        }
        return;
    }
    if (!strncmp(line, "+ECELL:", 7)) {
        struct cell_entry** pp = NULL;
        int n = 0;
        if (parse_cell_line(line, 1, &pp, &n) == 0) {
            unsol(RIL_UNSOL_CELL_INFO_LIST, pp, (size_t)n * 72, sock);
            free_cell_list(pp, n);
        }
        return;
    }
    if (!strncmp(line, "+CUSD:", 6)) {
        char buf[1024];
        char *p, *m = NULL, *str = NULL;
        int dcs = -1;
        snprintf(buf, sizeof(buf), "%s", line);
        p = buf;
        if (at_tok_start(&p) == 0 && at_tok_nextstr(&p, &m) >= 0 && m) {
            if (at_tok_hasmore(&p) && at_tok_nextstr(&p, &str) >= 0 && str && at_tok_hasmore(&p) &&
                at_tok_nextint(&p, &dcs) >= 0) {
                char* decoded;
                if ((dcs & 0x4c) == 0x48 || (dcs & 0x9c) == 0x98)
                    decoded = ucs2be_hex_to_utf8(str, dcs == 0x11);
                else
                    decoded = bytes_hex_to_latin1_utf8(str);
                {
                    char* arr[3];
                    arr[0] = m;
                    arr[1] = decoded;
                    arr[2] = m;
                    unsol(RIL_UNSOL_ON_USSD, arr, sizeof(arr), sock);
                }
                free(decoded);
            }
        }
        return;
    }
    if (!strncmp(line, "+CREG:", 6)) {
        /* onNetworkStateChanged 0x28c6c turns a +CREG URC into five strings
         * (stat, lac, cid/plmn hex, cause, -1 when absent) and emits 1002. */
        char buf[160], s0[32], s1[32], s2[32], s3[32];
        char* arr[5];
        char* q;
        int a = 0, b = 0, c2 = 0, d = 0;
        snprintf(buf, sizeof(buf), "%s", line);
        q = buf;
        if (at_tok_start(&q) == 0) {
            at_tok_nextint(&q, &a);
            at_tok_nexthexint(&q, &b);
            at_tok_nexthexint(&q, &c2);
            at_tok_nextint(&q, &d);
        }
        snprintf(s0, sizeof(s0), "%d", a);
        snprintf(s1, sizeof(s1), "%x", b);
        snprintf(s2, sizeof(s2), "%x", c2);
        snprintf(s3, sizeof(s3), "%d", d);
        arr[0] = s0;
        arr[1] = s1;
        arr[2] = s2;
        arr[3] = s3;
        arr[4] = "-1";
        unsol(RIL_UNSOL_RESPONSE_VOICE_NETWORK_STATE_CHANGED, arr, sizeof(arr), sock);
        unsol(RIL_UNSOL_RESPONSE_SIM_STATUS_CHANGED, NULL, 0, sock);
        return;
    }
    if (!strncmp(line, "+CGREG:", 7) || !strncmp(line, "+CEREG:", 7)) {
        unsol(RIL_UNSOL_DATA_CALL_LIST_CHANGED, NULL, 0, sock);
        return;
    }
    if (!strncmp(line, "+ECSQ:", 6)) {
        /* The unsolicited signal strength carries the same 16-int array the
         * request answers (SPEC.md §16: the blob's 1009 payload is 64 bytes,
         * built by the same getSingnalStrength 0x26774). */
        int ss[16];
        if (parse_ecsq(line, ss) == 0)
            unsol(RIL_UNSOL_SIGNAL_STRENGTH, ss, sizeof(ss), sock);
        return;
    }
    if (!strncmp(line, "+CPIN:", 6)) {
        sl->simReady = 0;
        unsol(RIL_UNSOL_RESPONSE_SIM_STATUS_CHANGED, NULL, 0, sock);
        return;
    }
    if (!strncmp(line, "+CMT:", 5) || !strncmp(line, "+EIMSCMT:", 9)) {
        /* The next line is a PDU; mark the incoming type (2 = GSM for +CMT,
         * 1 = IMS for +EIMSCMT) before parsing. */
        s_smsIncomingType = line[1] == 'E' ? 1 : 2;
        s_pendingSmsPdu = 1;
        return;
    }
    if (!strncmp(line, "+CMTI:", 6)) {
        unsol(RIL_UNSOL_RESPONSE_NEW_SMS_ON_SIM, NULL, 0, sock);
        return;
    }
    if (!strncmp(line, "+CDS:", 5)) {
        unsol(RIL_UNSOL_RESPONSE_NEW_SMS_STATUS_REPORT, NULL, 0, sock);
        return;
    }
    if (!strncmp(line, "+CIEV:", 6) || !strncmp(line, "+CLIP:", 6) || !strncmp(line, "+CRING", 6)) {
        unsol(RIL_UNSOL_RESPONSE_CALL_STATE_CHANGED, NULL, 0, sock);
        return;
    }
    if (!strncmp(line, "+CBM:", 5)) {
        /* broadcast SMS payload follows on the next line */
        return;
    }
    /* a bare hex PDU (the line after +CMT:) */
    if (*line && (line[0] == '0' || line[0] == '1' || line[0] == '2' || line[0] == '3' ||
                  line[0] == '4' || line[0] == '5' || line[0] == '6' || line[0] == '7' ||
                  line[0] == '8' || line[0] == '9' || line[0] == 'A' || line[0] == 'B' ||
                  line[0] == 'C' || line[0] == 'D' || line[0] == 'E' || line[0] == 'F')) {
        size_t n = strlen(line);
        /* RIL_UNSOL_RESPONSE_NEW_SMS wants the PDU as one hex string */
        if (n >= 4 && n <= 400 && n % 2 == 0) {
            char pdu[412];
            snprintf(pdu, sizeof(pdu), "%s", line);
            unsol(RIL_UNSOL_RESPONSE_NEW_SMS, pdu, strlen(pdu) + 1, sock);
            s_pendingSmsPdu = 0;
        }
    }
}

/* ------------------------------------------------------------------ */
/* start-up                                                           */

/* Start-up AT sequences per channel; SPEC.md §4 lists the order and the
 * channels.  Both socket sets are configured at start-up. */
static const char* s_init_probe[] = {
        "AT+CGDATA=?", "AT+CGDCONT=?", "AT+EGPCAP=?", "AT+EGMR=0,16", "ATE0Q0V1",
};
/* The command channel's own list ends at the radio-state query.  The card and
 * SMS commands the phone trace shows after it (AT+CPIN?, AT+ICCID?,
 * AT+CSMS=1, AT+CNMI, AT+CPMS) are not part of this list: the blob sends them
 * from exported hooks that librilmtk calls (bootupGetIccid 0x32699 and
 * onSmsReady 0x2e589, NOTES-phone.md section 4), so they live in those hooks
 * here too. */
static const char* s_init_cmd3[] = {
        "AT+ES3G?", "AT+ES3G?", "AT+CFUN?", "AT+CFUN?", "AT+CFUN?", "AT+EFUN=0", "AT+CFUN?",
};
static const char* s_init_urc1[] = {
        "AT+CGDATA=?",
        "AT+CGDCONT=?",
        "AT+EGPCAP=?",
        "AT+EGMR=0,16",
        "ATE0Q0V1",
        "ATE0Q0V1",
        "ATS0=0",
        "AT+CMEE=1",
        "AT+ESSP=1",
        "AT+CREG=3",
        "AT+CGREG=1",
        "AT+CEREG=1",
        "AT+PSBEARER=1",
        "AT+CCWA=1",
        "AT+ECPI=4294967295",
        "AT+CSSN=1,1",
        "AT+COLP=1",
        "AT+CSCS=\"UCS2\"",
        "AT+CUSD=1",
        "AT+EIUSD=2,4,1,\"\",\"\",0",
        "AT+CGEREP=1,0",
        "AT+CMGF=0",
        "AT+CTZR=1",
        "AT+EGMR=0,17,0",
        "AT+CEPPI=?",
        "AT+EGMR=0,17,1",
        "AT+EINFO=1074",
        "AT+EINFO=1082,401,0",
        "AT+ECSQ=1",
        "AT+CMER=1,0,0,2,0",
        "AT+ECCP=1",
        "AT+ECSRA?",
        "AT+EFD=?",
        "AT+EFD=2,0,50",
        "AT+EFD=2,2,50",
        "AT+EFD=2,1,150",
        "AT+EFD=2,3,150",
        "AT+EFD=1",
        "AT+EAIC=2",
        "AT+CLIP=1",
        "AT+CNAP=1",
        "AT+EGTP=1",
        "AT+EMPPCH=1",
        "AT+COPS=3,2",
        "AT+COPS=3,3",
        "AT+EOPS=3,2",
        "AT+ESIMS=1",
        "AT+ESIMREC=1",
        "AT+ESADM=3",
        "AT+EBOOT=0",
        "AT+ESIMS?",
        "AT+EPSB?",
        "AT+EPCT?",
        "AT+EGMR=0,5",
        "AT+ECUSD?",
        "AT+EIMSCCP=0",
        "AT+EIMSSMS=0",
        "AT+EIMSVOLTE=0",
        "AT+EIMSWFC=0",
        "AT+EIMSVOICE=0",
        "AT+EIMS=0",
        "AT+EVADSREP=0",
        "AT+ICCID?",
        "AT+CGSN",
        "AT+EGMR=0,9",
        "AT+EGMR=0,4",
        "AT+EGMR=0,13",
        "AT+CGMR",
};
static const char* s_init_urc2[] = {
        "ATE0Q0V1",
        "ATE0Q0V1",
        "ATS0=0",
        "AT+CMEE=1",
        "AT+ESSP=1",
        "AT+CREG=3",
        "AT+CGREG=1",
        "AT+CEREG=1",
        "AT+PSBEARER=1",
        "AT+CCWA=1",
        "AT+ECPI=4294967295",
        "AT+CSSN=1,1",
        "AT+COLP=1",
        "AT+CSCS=\"UCS2\"",
        "AT+CUSD=1",
        "AT+EIUSD=2,4,1,\"\",\"\",0",
        "AT+CGEREP=1,0",
        "AT+CMGF=0",
        "AT+CTZR=1",
        "AT+EGMR=0,17,0",
        "AT+CEPPI=?",
        "AT+EGMR=0,17,1",
        "AT+EINFO=1074",
        "AT+EINFO=1082,401,0",
        "AT+ECSQ=1",
        "AT+CMER=1,0,0,2,0",
        "AT+ECCP=1",
        "AT+EAIC=2",
        "AT+CLIP=1",
        "AT+CNAP=1",
        "AT+EGTP=1",
        "AT+EMPPCH=1",
        "AT+COPS=3,2",
        "AT+COPS=3,3",
        "AT+EOPS=3,2",
        "AT+ESIMS=1",
        "AT+ESIMREC=1",
        "AT+ESIMS?",
        "AT+ICCID?",
        "AT+CGSN",
        "AT+EGMR=0,9",
        "AT+EGMR=0,4",
        "AT+EGMR=0,13",
        "AT+CGMR",
        "AT+ECAL?",
        "AT+EPSB?",
        "AT+EPCT?",
        "AT+EGMR=0,5",
        "AT+ECUSD?",
};

static void send_list(ATChannel* c, const char* const* cmds, unsigned n) {
    unsigned i;
    if (!c) return;
    for (i = 0; i < n; i++)
        if (at_send_command(c, cmds[i]) < 0) LOGI("startup: %s failed", cmds[i]);
}

static void send_probe_commands(void) {
    send_list(chan_by_id(RIL_URC), s_init_probe, sizeof(s_init_probe) / sizeof(s_init_probe[0]));
}

/* The logical modem of one slot: the stock library reports one
 * RIL_RadioCapability per socket, with the slot's own technology mask and
 * uuid (SPEC.md section 10). */
static void emit_radio_capability(RIL_SOCKET_ID sock) {
    RIL_RadioCapability rc;
    memset(&rc, 0, sizeof(rc));
    rc.version = 1;
    rc.session = -1;
    rc.phase = 3;
    rc.rat = sock == RIL_SOCKET_2 ? s_config.radio_capability_rat_sim2
                                  : s_config.radio_capability_rat;
    snprintf(rc.logicalModemUuid, sizeof(rc.logicalModemUuid), "%s",
             sock == RIL_SOCKET_2 ? s_config.logical_modem_uuid_sim2
                                  : s_config.logical_modem_uuid);
    rc.status = 1;
    unsol(RIL_UNSOL_RADIO_CAPABILITY, &rc, sizeof(rc), sock);
}

static void send_init_commands(void) {
    ATChannel* u = chan_by_id(RIL_URC);
    unsigned i;
    send_list(chan_by_id(RIL_CMD_3), s_init_cmd3, sizeof(s_init_cmd3) / sizeof(s_init_cmd3[0]));
    if (u) {
        emit_radio_capability(RIL_SOCKET_1);
        for (i = 0; i < sizeof(s_init_urc1) / sizeof(s_init_urc1[0]); i++) {
            const char* cmd = s_init_urc1[i];
            int rc;
            if (!strcmp(cmd, "AT+CGSN")) {
                ATResponse* ip = NULL;
                rc = at_send_command_singleline(u, cmd, "", &ip);
                if (rc >= 0 && at_response_count(ip) > 0) {
                    char *q, *v;
                    char buf[96];
                    snprintf(buf, sizeof(buf), "%s", at_response_line(ip, 0));
                    q = buf;
                    if (at_tok_nextstr(&q, &v) == 0 && v)
                        snprintf(s_imeiCache, sizeof(s_imeiCache), "%s", v);
                }
                at_response_free(ip);
            } else if (!strcmp(cmd, "AT+EGMR=0,9")) {
                ATResponse* ip = NULL;
                rc = at_send_command_singleline(u, cmd, "+EGMR:", &ip);
                if (rc >= 0 && at_response_count(ip) > 0) {
                    char *q, *v;
                    char buf[96];
                    snprintf(buf, sizeof(buf), "%s", at_response_line(ip, 0));
                    q = buf;
                    if (at_tok_start(&q) == 0 && at_tok_nextstr(&q, &v) == 0 && v)
                        snprintf(s_imeisvCache, sizeof(s_imeisvCache), "%s", v);
                }
                at_response_free(ip);
            } else if (!strcmp(cmd, "AT+EPSB?")) {
                ATResponse* ip = NULL;
                rc = at_send_command_singleline(u, cmd, "+EPSB:", &ip);
                if (rc >= 0 && at_response_count(ip) > 0)
                    note_ps_capability(at_response_line(ip, 0));
                at_response_free(ip);
            } else if (!strcmp(cmd, "AT+ECSRA?")) {
                ATResponse* ip = NULL;
                rc = at_send_command_singleline(u, cmd, "+ECSRA:", &ip);
                if (rc >= 0 && at_response_count(ip) > 0) {
                    at_response_free(ip);
                    ip = NULL;
                    rc = at_send_command(u, "AT+CSRA?");
                    if (rc < 0) LOGI("startup: AT+CSRA? failed");
                }
                at_response_free(ip);
            } else if (!strcmp(cmd, "AT+CGMR")) {
                ATResponse* ip = NULL;
                rc = at_send_command_singleline(u, cmd, "+CGMR:", &ip);
                if (rc >= 0 && at_response_count(ip) > 0) {
                    char *q, *v;
                    char buf[160];
                    snprintf(buf, sizeof(buf), "%s", at_response_line(ip, 0));
                    q = buf;
                    if (at_tok_start(&q) == 0 && at_tok_nextstr(&q, &v) == 0 && v) {
                        char* e;
                        while (*v == ' ') v++;
                        e = v + strlen(v);
                        while (e > v && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) *--e = 0;
                        snprintf(s_basebandCache, sizeof(s_basebandCache), "%s", v);
                    }
                }
                at_response_free(ip);
            } else {
                rc = at_send_command(u, cmd);
            }
            if (rc < 0) LOGI("startup: %s failed", cmd);
        }
    }
    send_list(chan_by_id(RIL_URC2), s_init_urc2, sizeof(s_init_urc2) / sizeof(s_init_urc2[0]));
    /* Both slots come up on the same modem: the capability of the second one
     * and then the radio state of each, which libril turns into one
     * RIL_CONNECTED (1019) per socket. */
    emit_radio_capability(RIL_SOCKET_2);
    /* Only the first slot is taken to OFF here.  The second one stays
     * UNAVAILABLE until the framework powers it, which is what the stock
     * transcript shows (socket 2: one radio-state change at start-up, then
     * one per power request). */
    {
        RIL_RadioState st = RADIO_STATE_OFF;
        s_slot[RIL_SOCKET_1].radioState = RADIO_STATE_OFF;
        unsol(RIL_UNSOL_RESPONSE_RADIO_STATE_CHANGED, &st, sizeof(st), RIL_SOCKET_1);
        unsol(RIL_UNSOL_RESPONSE_SIM_STATUS_CHANGED, NULL, 0, RIL_SOCKET_1);
    }
}

static void* startup_thread(void* arg) {
    int i;
    int nchan = s_config.channel_count;
    (void)arg;

    if (nchan <= 0) nchan = RIL_DEFAULT_CHANNEL_COUNT;
    if (nchan > RIL_STOCK_CHANNEL_COUNT) nchan = RIL_STOCK_CHANNEL_COUNT;
    if (nchan > MAXCHAN) nchan = MAXCHAN;
    /* Open the channel nodes in table order, retrying every 10 s like the
     * stock RIL (SPEC.md §4). */
    for (i = 0; i < nchan; i++) {
        while (!s_chan[s_chan_desc[i].id]) {
            ATUnsolHandler h = NULL;
            if (s_chan_desc[i].id == RIL_URC || s_chan_desc[i].id == RIL_URC2) h = on_unsol_line;
            if (at_channel_open(&s_chan[s_chan_desc[i].id], s_chan_desc[i].name,
                                s_chan_desc[i].path, h, NULL) < 0) {
                LOGI("opening %s. retrying...: %s", s_chan_desc[i].path, strerror(errno));
                sleep(10);
            }
        }
        LOGI("%s is up", s_chan_desc[i].name);
    }
    send_init_commands();
    s_started = 1;
    LOGI("startup done");
    return NULL;
}

/* ------------------------------------------------------------------ */
/* request handlers                                                   */

static int fetch_card_status(RIL_SOCKET_ID sock, RIL_CardStatus_v6* cs);
static void requestRadioPower(int request, void* data, size_t datalen, RIL_Token t) {
    struct slot* sl = cur_slot();
    static const char* ctx_cmds[] = {
            "AT+EGMR=0,16",
            "AT+CGPRCO=0,\"\",\"\",\"\",\"\",2,1,1,0,1",
            "AT+CGDCONT=0,\"IP\",\"\",,0,0",
    };
    const int bit = (s_sock == RIL_SOCKET_2) ? 2 : 1;
    int on = 0;
    unsigned i;
    /* The modem is one, so its power and SIM state are set on the first
     * slot's command channel whatever socket asked. */
    ATChannel* c = chan_sel(RIL_SOCKET_1, RIL_CMD_3);
    ATChannel* poll;
    char cmd[32];
    (void)request;

    if (datalen >= sizeof(int) && data) on = *(int*)data;
    if (!c) {
        complete(t, RIL_E_RADIO_NOT_AVAILABLE, NULL, 0);
        return;
    }
    if (at_send_command(c, "AT+EGFB=0,1") < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (on) {
        s_slotOnMask |= bit;
        if (s_sock == RIL_SOCKET_1) {
            /* The data-capable slot also prepares the default PDP context. */
            if (at_send_command(c, "AT+EGTYPE=2") < 0) {
                complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
                return;
            }
            unsol(3046, NULL, 0, s_sock);
        }
        if (s_sock == RIL_SOCKET_1) {
            for (i = 0; i < sizeof(ctx_cmds) / sizeof(ctx_cmds[0]); i++) {
                if (at_send_command(c, ctx_cmds[i]) < 0) {
                    complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
                    return;
                }
            }
        }
    } else {
        s_slotOnMask &= ~bit;
        if (s_slotOnMask) {
            /* The modem stays up for the other slot: clear this slot's
             * context before switching it off (SPEC.md section 4). */
            for (i = 0; i < sizeof(ctx_cmds) / sizeof(ctx_cmds[0]); i++) {
                if (at_send_command(c, ctx_cmds[i]) < 0) {
                    complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
                    return;
                }
            }
        }
    }
    snprintf(cmd, sizeof(cmd), "AT+EFUN=%d", s_slotOnMask);
    if (at_send_command(c, cmd) < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    {
        RIL_RadioState st = on ? RADIO_STATE_ON : RADIO_STATE_OFF;
        sl->radioState = st;
        if (!on) emit_restricted_state(0, s_sock);
        unsol(RIL_UNSOL_RESPONSE_RADIO_STATE_CHANGED, &st, sizeof(st), s_sock);
        unsol(RIL_UNSOL_RESPONSE_SIM_STATUS_CHANGED, NULL, 0, s_sock);
    }
    if (on) {
        if (s_sock == RIL_SOCKET_2) {
            /* Switching the modem to the second SIM makes the stock send
             * RIL_UNSOL_RESPONSE_SIM_STATUS_CHANGED (1019) twice to that
             * socket: the transcript has two 1019 back to back right after
             * AT+EFUN=3, one of them from the radio-state change below and
             * one more from the card the modem has just been switched to. */
            unsol(RIL_UNSOL_RESPONSE_SIM_STATUS_CHANGED, NULL, 0, s_sock);
        }
        /* Rescan the card on the slot's own channel: the second slot's card
         * is read on its notification channel, the first slot's on the
         * request's channel (SPEC.md section 4).  The stock follows a card
         * query that found a card with AT+EPINC (the card type) and leaves it
         * out when the query failed, which is what a card-less phone shows. */
        poll = s_sock == RIL_SOCKET_2 ? chan_sel(RIL_SOCKET_2, RIL_URC) : c;
        if (poll) {
            ATResponse* cp = NULL;
            if (at_send_command_singleline(poll, "AT+CPIN?", "+CPIN:", &cp) == 0)
                at_send_command(poll, "AT+EPINC");
            at_response_free(cp);
        }
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static int fetch_card_status(RIL_SOCKET_ID sock, RIL_CardStatus_v6* cs) {
    ATChannel* c = chan_sel(sock, RIL_CMD_3);
    ATResponse* p = NULL;
    int err;
    memset(cs, 0, sizeof(*cs));
    cs->gsm_umts_subscription_app_index = 0;
    cs->cdma_subscription_app_index = RIL_CARD_MAX_APPS;
    cs->ims_subscription_app_index = RIL_CARD_MAX_APPS;
    err = c ? at_send_command_singleline(c, "AT+CPIN?", "+CPIN:", &p) : -1;
    if (err < 0) {
        cs->card_state = RIL_CARDSTATE_ABSENT;
        cs->universal_pin_state = RIL_PINSTATE_UNKNOWN;
        at_response_free(p);
        return 0;
    }
    {
        char buf[128];
        char* q;
        snprintf(buf, sizeof(buf), "%s", at_response_line(p, 0));
        q = buf;
        if (at_tok_start(&q) == 0) {
            char* state = NULL;
            at_tok_nextstr(&q, &state);
            if (state && !strcmp(state, "READY")) {
                cs->card_state = RIL_CARDSTATE_PRESENT;
                cs->universal_pin_state = RIL_PINSTATE_UNKNOWN;
                cs->applications[0].app_type = RIL_APPTYPE_SIM;
                cs->applications[0].app_state = RIL_APPSTATE_READY;
                cs->applications[0].perso_substate = RIL_PERSOSUBSTATE_READY;
                cs->applications[0].pin1 = RIL_PINSTATE_UNKNOWN;
                cs->applications[0].pin2 = RIL_PINSTATE_UNKNOWN;
                cs->num_applications = 1;
                s_slot[sock].simReady = 1;
            } else if (state && (!strcmp(state, "SIM PIN") || !strcmp(state, "SIM PIN2"))) {
                cs->card_state = RIL_CARDSTATE_PRESENT;
                cs->universal_pin_state = RIL_PINSTATE_ENABLED_NOT_VERIFIED;
                cs->applications[0].app_type = RIL_APPTYPE_SIM;
                cs->applications[0].app_state = RIL_APPSTATE_PIN;
                cs->applications[0].pin1 = RIL_PINSTATE_ENABLED_NOT_VERIFIED;
                cs->num_applications = 1;
            } else if (state && (!strcmp(state, "SIM PUK") || !strcmp(state, "SIM PUK2"))) {
                cs->card_state = RIL_CARDSTATE_PRESENT;
                cs->universal_pin_state = RIL_PINSTATE_ENABLED_BLOCKED;
                cs->applications[0].app_type = RIL_APPTYPE_SIM;
                cs->applications[0].app_state = RIL_APPSTATE_PUK;
                cs->num_applications = 1;
            } else if (state && (!strcmp(state, "PH-SIM PIN") || !strcmp(state, "PH-NET PIN"))) {
                cs->card_state = RIL_CARDSTATE_RESTRICTED;
                cs->num_applications = 0;
            } else {
                cs->card_state = RIL_CARDSTATE_ABSENT;
                cs->num_applications = 0;
            }
        } else {
            cs->card_state = RIL_CARDSTATE_ABSENT;
            cs->num_applications = 0;
        }
    }
    at_response_free(p);
    return 0;
}

static void requestGetSimStatus(RIL_Token t) {
    struct slot* sl = cur_slot();
    ATChannel* c = chan_sel(s_sock, RIL_CMD_3);
    static const char* sim_cmds[] = {
            "AT+ETESTSIM?", "AT+CRSM=192,12032,0,0,0", "AT+CLCK=\"SC\",2", "AT+CLCK=\"FD\",2",
            "AT+EPINC",     "AT+ESIMAPP=0, 0",
    };
    unsigned i;
    int sc_lock = -1, fd_lock = -1;
    int retries[4] = {-1, -1, -1, -1};
    emit_restricted_state(0, s_sock);
    fetch_card_status(s_sock, &sl->card);
    /* Nothing but the AT+CPIN? above goes to the modem while the slot has no
     * card: the stock transcript for a card-less phone has no AT+CRSM, no
     * AT+CLCK, no AT+EPINC and no AT+ESIMAPP (NOTES-phone.md). */
    if (sl->card.card_state != RIL_CARDSTATE_PRESENT) {
        complete(t, RIL_E_SUCCESS, &sl->card, sizeof(sl->card));
        return;
    }
    for (i = 0; i < sizeof(sim_cmds) / sizeof(sim_cmds[0]); i++) {
        if (!c) break;
        if (i == 2 || i == 3) {
            ATResponse* q = NULL;
            int v = -1;
            if (at_send_command_singleline(c, sim_cmds[i], "+CLCK:", &q) == 0 && q &&
                at_response_count(q) > 0) {
                char buf[64];
                char* tok;
                snprintf(buf, sizeof(buf), "%s", at_response_line(q, 0));
                tok = buf;
                if (at_tok_start(&tok) == 0) at_tok_nextint(&tok, &v);
            }
            at_response_free(q);
            if (i == 2)
                sc_lock = v;
            else
                fd_lock = v;
        } else if (i == 4) {
            fetch_pin_retries(t, retries);
        } else {
            at_send_command(c, sim_cmds[i]);
        }
    }
    if (sl->card.card_state == RIL_CARDSTATE_PRESENT && sl->card.num_applications > 0 &&
        sl->card.applications[0].app_state == RIL_APPSTATE_READY) {
        RIL_AppStatus* app = &sl->card.applications[0];
        /* correctPinStatus 0x20888 on READY: value 0 -> disabled, value 1
         * -> verified (2 for SC/pin1, 1 for FD/pin2), anything else unknown. */
        if (sc_lock == 0)
            app->pin1 = RIL_PINSTATE_DISABLED;
        else if (sc_lock == 1)
            app->pin1 = RIL_PINSTATE_ENABLED_VERIFIED;
        else
            app->pin1 = RIL_PINSTATE_UNKNOWN;
        if (fd_lock == 0)
            app->pin2 = RIL_PINSTATE_DISABLED;
        else if (fd_lock == 1)
            app->pin2 = RIL_PINSTATE_ENABLED_NOT_VERIFIED;
        else
            app->pin2 = RIL_PINSTATE_UNKNOWN;
    }
    if (retries[1] == 0 && sl->card.num_applications > 0)
        sl->card.applications[0].pin2 =
                retries[3] == 0 ? RIL_PINSTATE_ENABLED_PERM_BLOCKED : RIL_PINSTATE_ENABLED_BLOCKED;
    complete(t, RIL_E_SUCCESS, &sl->card, sizeof(sl->card));
}

static void requestGetImei(RIL_Token t) {
    if (s_imeiCache[0])
        complete(t, RIL_E_SUCCESS, s_imeiCache, strlen(s_imeiCache) + 1);
    else
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
}

static void requestGetImeisv(RIL_Token t) {
    if (s_imeisvCache[0])
        complete(t, RIL_E_SUCCESS, s_imeisvCache, strlen(s_imeisvCache) + 1);
    else
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
}

static void requestBasebandVersion(RIL_Token t) {
    if (s_basebandCache[0])
        complete(t, RIL_E_SUCCESS, s_basebandCache, strlen(s_basebandCache) + 1);
    else
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
}

static void requestGetRadioCapability(RIL_Token t) {
    RIL_RadioCapability rc;
    /* Radio capability response fields; SPEC.md §16. */
    memset(&rc, 0, sizeof(rc));
    rc.version = 1;
    rc.session = 0;
    rc.phase = 0;
    rc.rat = s_config.radio_capability_rat;
    snprintf(rc.logicalModemUuid, sizeof(rc.logicalModemUuid), "%s", s_config.logical_modem_uuid);
    rc.status = 0;
    complete(t, RIL_E_SUCCESS, &rc, sizeof(rc));
}

/* TTY mode 80 sends AT+CTMCALL=<mode>; 81 has no stock handler and stays
 * unsupported (SPEC.md §19). */
static void requestSetTtyMode(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    char cmd[32];
    int mode = data ? *(int*)data : 0;

    snprintf(cmd, sizeof(cmd), "AT+CTMCALL=%d", mode);
    if (!c || at_send_command(c, cmd) < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

/* STK envelope 69 / terminal response 70: one hex string, no response data
 * (SPEC.md §19). */
static void requestStkSendEnvelope(RIL_Token t, void* data, int terminal) {
    ATChannel* c = req_channel(t, s_sock);
    const char* hex = data;
    char cmd[640];
    int rc;

    if (!c || !hex) {
        complete(t, RIL_E_INVALID_ARGUMENTS, NULL, 0);
        return;
    }
    snprintf(cmd, sizeof(cmd), terminal ? "AT+STKTR=\"%s\"" : "AT+STKENV=\"%s\"", hex);
    rc = at_send_command(c, cmd);
    complete(t, rc < 0 ? RIL_E_GENERIC_FAILURE : RIL_E_SUCCESS, NULL, 0);
}

/* STK call setup 71 maps the accept/reject value to the stock AT+STKCALL
 * commands, including the no-cached-TR branch (SPEC.md §19). */
static void requestStkCallSetup(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    int cmd = data ? *(int*)data : -1;
    char buf[64];
    int rc;

    if (!c) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    switch (cmd) {
        case 1:
            snprintf(buf, sizeof(buf), "AT+STKCALL=0");
            break;
        case 0:
            snprintf(buf, sizeof(buf), "AT+STKCALL=34");
            break;
        case 32:
            snprintf(buf, sizeof(buf), "AT+STKCALL=32, 2");
            break;
        case 33:
            snprintf(buf, sizeof(buf), "AT+STKCALL=33, 157");
            break;
        default:
            snprintf(buf, sizeof(buf), "AT+STKCALL=0");
            break;
    }
    rc = at_send_command(c, buf);
    complete(t, rc < 0 ? RIL_E_GENERIC_FAILURE : RIL_E_SUCCESS, NULL, 0);
}

/* STK envelope with status 107 sends AT+CUSATE and expects a data line and an
 * optional SW line (SPEC.md §19). */
static void requestStkSendEnvelopeWithStatus(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    const char* hex = data;
    ATResponse* p = NULL;
    char cmd[640];
    struct sim_io_response res;

    memset(&res, 0, sizeof(res));
    if (!c || !hex) {
        complete(t, RIL_E_INVALID_ARGUMENTS, NULL, 0);
        return;
    }
    snprintf(cmd, sizeof(cmd), "AT+CUSATE=\"%s\"", hex);
    if (at_send_command_multiline(c, cmd, "", &p) < 0 || !p) {
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (at_response_count(p) > 0) {
        char buf[512], *q;
        char* datahex = NULL;
        snprintf(buf, sizeof(buf), "%s", at_response_line(p, 0));
        q = buf;
        if (at_tok_start(&q) < 0 || at_tok_nextstr(&q, &datahex) < 0 || !datahex) {
            at_response_free(p);
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        res.data = strdup(datahex);
        if (at_response_count(p) > 1) {
            snprintf(buf, sizeof(buf), "%s", at_response_line(p, 1));
            q = buf;
            if (at_tok_start(&q) < 0 || at_tok_nextint(&q, &res.sw1) < 0 ||
                at_tok_nextint(&q, &res.sw2) < 0) {
                free(res.data);
                at_response_free(p);
                complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
                return;
            }
        }
    }
    at_response_free(p);
    complete(t, RIL_E_SUCCESS, &res, sizeof(res));
    free(res.data);
}

static void requestReportStkServiceIsRunning(RIL_Token t) {
    struct slot* sl = cur_slot();
    sl->stkRunning = 1;
    if (sl->stkPendingPayload) {
        char* payload = sl->stkPendingPayload;
        sl->stkPendingPayload = NULL;
        handle_stk_proactive(payload, s_sock);
        free(payload);
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

/* The common SIM security path (pollSIMState 0x20428): ids 2-7 use
 * op 0 PIN1, 1 PIN2, 2 PUK1, 3 PUK2, 4 change PIN1, 5 change PIN2.  The
 * responses carry one int, the remaining attempts for the credential the
 * operation touched (or -1 from AT+EPINC when the modem did not send it). */
static void requestSimSecurity(RIL_Token t, void* data, size_t datalen, int op) {
    struct slot* sl = cur_slot();
    ATChannel* c = req_channel(t, s_sock);
    char cmd[128];
    const char** p = data;
    int nstr = (int)(datalen / sizeof(char*));
    int retries[4];
    int ret = -1;
    int ok;
    int idx;

    if (!c || !p) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (op == 0 || op == 2) {
        if (nstr == 2)
            snprintf(cmd, sizeof(cmd), "AT+CPIN=\"%s\"", p[0] ? p[0] : "");
        else if (nstr == 3)
            snprintf(cmd, sizeof(cmd), "AT+EPIN1=\"%s\",\"%s\"", p[0] ? p[0] : "",
                     p[1] ? p[1] : "");
        else {
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        ok = at_send_command(c, cmd) == 0;
    } else if (op == 1 || op == 3) {
        if (nstr == 2)
            snprintf(cmd, sizeof(cmd), "AT+EPIN2=\"%s\"", p[0] ? p[0] : "");
        else if (nstr == 3)
            snprintf(cmd, sizeof(cmd), "AT+EPIN2=\"%s\",\"%s\"", p[0] ? p[0] : "",
                     p[1] ? p[1] : "");
        else {
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        ok = at_send_command(c, cmd) == 0;
    } else if (op == 4) {
        ATResponse* q = NULL;
        int enabled = -1;
        if (nstr != 3) {
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        if (at_send_command_singleline(c, "AT+CLCK=\"SC\",2", "+CLCK:", &q) < 0 || !q ||
            at_response_count(q) <= 0) {
            at_response_free(q);
            complete_int(t, RIL_E_GENERIC_FAILURE, -1);
            return;
        }
        {
            char buf[64];
            char* tok;
            snprintf(buf, sizeof(buf), "%s", at_response_line(q, 0));
            tok = buf;
            if (at_tok_start(&tok) == 0) at_tok_nextint(&tok, &enabled);
        }
        at_response_free(q);
        if (enabled <= 0) {
            complete_int(t, enabled == 0 ? RIL_E_REQUEST_NOT_SUPPORTED : RIL_E_GENERIC_FAILURE, -1);
            return;
        }
        if (query_cpin_state(c) != 2) {
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        snprintf(cmd, sizeof(cmd), "AT+CPWD=\"SC\",\"%s\",\"%s\"", p[0] ? p[0] : "",
                 p[1] ? p[1] : "");
        ok = at_send_command(c, cmd) == 0;
    } else { /* 5: CHANGE_SIM_PIN2 */
        if (nstr != 3) {
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        snprintf(cmd, sizeof(cmd), "AT+CPWD=\"P2\",\"%s\",\"%s\"", p[0] ? p[0] : "",
                 p[1] ? p[1] : "");
        ok = at_send_command(c, cmd) == 0;
    }

    fetch_pin_retries(t, retries);
    idx = op & ~4;
    if (idx >= 0 && idx < 4) ret = retries[idx];

    if (!ok) {
        complete_int(t, RIL_E_PASSWORD_INCORRECT, ret);
        return;
    }

    /* success path after the credential was accepted: read EF_ICCID and
     * refresh the SIM cache; PIN1/PUK1 additionally re-run setupOpProperty
     * (AT+CPIN? then AT+CIMI). */
    {
        ATResponse* q = NULL;
        if (at_send_command_singleline(c, "AT+CRSM=178,12258,1,4,10", "+CRSM:", &q) == 0) {
            /* response is only logged */
        }
        at_response_free(q);
    }
    if (op == 0 || op == 2) {
        emit_sim_status_changed(s_sock);
        (void)query_cpin_state(c);
        {
            ATResponse* q = NULL;
            if (at_send_command_singleline(c, "AT+CIMI", "", &q) < 0) {
                /* ignored */
            }
            at_response_free(q);
        }
    } else if (op == 4 || op == 5) {
        /* no unsolicited status change for these types */
    }
    sl->simReady = 1;
    complete_int(t, RIL_E_SUCCESS, ret);
}

static void requestEnterNetworkDepersonalization(RIL_Token t, void* data, size_t datalen) {
    ATChannel* c = req_channel(t, s_sock);
    const char** p = data;
    char cmd[128];
    int st;
    int ok;

    if (!c || !p || datalen < sizeof(char*)) {
        complete(t, RIL_E_INVALID_ARGUMENTS, NULL, 0);
        return;
    }
    st = query_cpin_state(c);
    if (!((st >= 0xa && st <= 0xe) || (st >= 0x17 && st <= 0x1b))) {
        emit_sim_status_changed(s_sock);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    snprintf(cmd, sizeof(cmd), "AT+CPIN=\"%s\"", p[0] ? p[0] : "");
    ok = at_send_command(c, cmd) == 0;
    if (ok) {
        unsol(RIL_UNSOL_RESPONSE_SIM_STATUS_CHANGED, NULL, 0, s_sock);
    }
    emit_sim_status_changed(s_sock);
    if (ok)
        complete_int(t, RIL_E_SUCCESS, 0);
    else
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
}

/* The facility-lock helper 0x1fa10: ids 42 (query, 4 strings) and 43 (set,
 * 5 strings).  callBarFacToServiceCodeStrings maps the 3GPP facility word to
 * the service code table; the common SC/FD/PN/... facilities use AT+CLCK. */
static void requestFacilityLock(RIL_Token t, void* data, size_t datalen, int set) {
    ATChannel* c = req_channel(t, s_sock);
    const char** p = data;
    int nstr = (int)(datalen / sizeof(char*));
    char cmd[160];

    if (!c || !p || !p[0]) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (!set) {
        ATResponse* q = NULL;
        int v = -1;
        if (nstr != 4) {
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        snprintf(cmd, sizeof(cmd), "AT+CLCK=\"%s\",2", p[0]);
        if (at_send_command_singleline(c, cmd, "+CLCK:", &q) < 0 || !q ||
            at_response_count(q) <= 0) {
            at_response_free(q);
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        {
            char buf[96];
            char* tok;
            snprintf(buf, sizeof(buf), "%s", at_response_line(q, 0));
            tok = buf;
            if (at_tok_start(&tok) == 0) at_tok_nextint(&tok, &v);
        }
        at_response_free(q);
        if (v < 0) {
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        complete_int(t, RIL_E_SUCCESS, v);
    } else {
        int retries[4];
        int lock = p[1] ? atoi(p[1]) : 0;
        if (nstr != 5) {
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        if (!p[2] || !p[2][0]) {
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        snprintf(cmd, sizeof(cmd), "AT+CLCK=\"%s\",%d,\"%s\"", p[0], lock ? 1 : 0, p[2]);
        if (at_send_command(c, cmd) < 0) {
            fetch_pin_retries(t, retries);
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        fetch_pin_retries(t, retries);
        complete(t, RIL_E_SUCCESS, retries, sizeof(retries));
    }
}

static void requestChangeBarringPassword(RIL_Token t, void* data, size_t datalen) {
    ATChannel* c = req_channel(t, s_sock);
    const char** p = data;
    int nstr = (int)(datalen / sizeof(char*));
    char cmd[192];
    const char* sc;

    if (!c || !p || !p[0]) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (nstr == 3 || nstr == 4) {
        const char* fac = p[0];
        const char* oldp = p[1] ? p[1] : "";
        const char* newp = p[2] ? p[2] : "";
        const char* last = (nstr == 4) ? (p[3] ? p[3] : "") : newp;
        if (!strcmp(fac, "SC"))
            sc = "330";
        else if (!strcmp(fac, "FD"))
            sc = "330"; /* placeholder, see below */
        else
            sc = fac;
        snprintf(cmd, sizeof(cmd), "AT+ECUSD=1,1,\"**03*%s*%s*%s*%s#\"", sc, oldp, newp, last);
        if (at_send_command(c, cmd) < 0) {
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        complete(t, RIL_E_SUCCESS, NULL, 0);
        return;
    }
    complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
}

static void requestGetImsi(RIL_Token t) {
    struct slot* sl = cur_slot();
    ATChannel* c = req_channel(t, s_sock);
    ATResponse* p = NULL;
    char buf[64];
    char *q, *imsi;

    if (!c || at_send_command_singleline(c, "AT+CIMI", "", &p) < 0) {
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    snprintf(buf, sizeof(buf), "%s", at_response_line(p, 0));
    q = buf;
    if (at_tok_nextstr(&q, &imsi) < 0 || !*imsi) {
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    snprintf(sl->imsi, sizeof(sl->imsi), "%s", imsi);
    complete(t, RIL_E_SUCCESS, sl->imsi, strlen(sl->imsi) + 1);
    at_response_free(p);
}

/* Request 19's answer and the unsolicited shape share this parser; the helper
 * below publishes the modem's PS baseband capability, which convert_3g_rssi
 * reads back exactly as the stock library does. */
static int note_ps_capability(const char* line) {
    char buf[64], *q;
    int v = 0;

    snprintf(buf, sizeof(buf), "%s", line ? line : "");
    q = buf;
    if (at_tok_start(&q) < 0 || at_tok_nextint(&q, &v) < 0) return -1;
    {
        char value[16];
        snprintf(value, sizeof(value), "%d", v);
        property_set("gsm.baseband.capability", value);
    }
    return v;
}

/* convert3GRssiValue 0x26630: a 3G RSCP/ECNO pair becomes the 0..31 "rssi"
 * the framework reads.  Which of the two mappings applies depends on
 * `gsm.baseband.capability`, a bit mask the stock library itself publishes
 * from the modem's AT+EPSB? answer (it writes the property in its AT+EPSB?
 * handler; the value on this phone is 503 = 0x1f7). */
static int convert_3g_rssi(int rscp, int ecno) {
    char value[PROPERTY_VALUE_MAX];
    int cap, has_ecno, has_rscp;

    value[0] = 0;
    property_get("gsm.baseband.capability", value, "0");
    cap = atoi(value);
    has_ecno = (cap & 4) ? 1 : 0;
    has_rscp = has_ecno ? 0 : ((cap >> 3) & 1);
    if (has_rscp) {
        int v = rscp / 4;
        if (v >= -51) return 31;
        if (v >= -75) return ((v + 75) * 15) / 24 + 16;
        if (v >= -85) return ((v + 85) * 7) / 9 + 8;
        if (v >= -95) return (v + 95) / 3 + 4;
        if (v >= -108) return (v + 108) / 6 + 1;
        return 0;
    }
    if (!has_ecno) return 0;
    {
        int rscp4 = rscp / 4;
        int ecno4 = ecno / 4;
        int level = (ecno4 + 25) + ((rscp4 + 120) / 8);

        if (level > 31) level = 31;
        if (level <= 8) return level;
        if (rscp4 < -104) return 8;
        if (rscp4 < -88) return level < 15 ? 8 : 11;
        if (rscp4 + 72 >= 0) return level;
        if (level <= 11) return 8;
        return level < 15 ? 11 : 14;
    }
}

/* getSingnalStrength 0x26774: the 16-int RIL_SignalStrength array the stock
 * library answers and the shape of its RIL_UNSOL_SIGNAL_STRENGTH.
 *
 * `+ECSQ: <rssi>,<ber>,<rscp/rsrq>,<ecio/rsrp>,<act>,...`; the first three
 * integers are required, the fourth and fifth default to 0, and the extended
 * form (the one this modem sends) carries four more.  Field 8 says which radio
 * the values belong to and selects the validation and the conversion. */
static int parse_ecsq(const char* line, int ss[16]) {
    char buf[192];
    char* q;
    int have_more;

    memset(ss, 0, 16 * sizeof(int));
    snprintf(buf, sizeof(buf), "%s", line ? line : "");
    q = buf;
    if (at_tok_start(&q) < 0) return -1;
    if (at_tok_nextint(&q, &ss[0]) < 0) return -1;   /* rssi / rsrq / rscp */
    if (at_tok_nextint(&q, &ss[1]) < 0) return -1;   /* ber / rsrp / ecno */
    if (at_tok_nextint(&q, &ss[13]) < 0) return -1;
    if (at_tok_nextint(&q, &ss[14]) < 0) ss[14] = 0;
    if (at_tok_nextint(&q, &ss[15]) < 0) ss[15] = 0;
    ss[11] = 0x7fffffff;
    ss[7] = 99;

    have_more = at_tok_hasmore(&q) ? 1 : 0;
    if (have_more) {
        if (at_tok_nextint(&q, &ss[9]) < 0) return -1;
        ss[9] = -(ss[9] / 4);
        if (at_tok_nextint(&q, &ss[8]) < 0) return -1;
        ss[8] = -(ss[8] / 4);
        if (at_tok_nextint(&q, &ss[4]) < 0) return -1;  /* act */
        if (at_tok_nextint(&q, &ss[10]) < 0) {
            ss[10] = 0x7fffffff;
        } else if (ss[10] == 0x7fff) {
            ss[10] = 0x7fffffff;
        } else {
            int v = ss[10];
            if (v > 120) v = 120;
            if (v < -80) v = -80;
            ss[10] = (v * 10) / 4;
        }
    }

    if (!have_more) {
        if (ss[0] > 31 && ss[0] != 99) {
            LOGI("Recevice an invalid value from modem for <rssi>");
            return -1;
        }
        if (ss[1] > 7 && ss[1] != 99) {
            LOGI("Recevice an invalid value from modem for <ber>");
            return -1;
        }
        ss[9] = 0x7fffffff;
        ss[8] = 0x7fffffff;
        ss[12] = 1;
        return 0;
    }
    if (ss[4] == 1 || ss[4] == 3) {
        /* 2G/GPRS: the first field is the RX level in dBm. */
        if (ss[0] > 63) {
            LOGI("Recevice an invalid value from modem for <rxlevel>");
            return -1;
        }
        if (ss[1] > 7 && ss[1] != 99) {
            LOGI("Recevice an invalid value from modem for <ber>");
            return -1;
        }
        ss[0] = (ss[0] >> 1) + 1;
        ss[12] = 1;
        return 0;
    }
    if (ss[4] == 2 || (ss[4] >= 4 && ss[4] <= 6)) {
        /* WCDMA: RSCP and ECNO become the 0..31 rssi, and the RSCP the
         * framework later reads back is derived from the raw level. */
        int raw;
        if (ss[0] > 0x60) {
            LOGI("Recevice an invalid value from modem for <rscp>");
            return -1;
        }
        if (ss[1] > 0x31 && ss[1] != 0xff) {
            LOGI("Recevice an invalid value from modem for <ecno>");
            return -1;
        }
        raw = ss[0];
        ss[0] = convert_3g_rssi(ss[14], ss[15]);
        ss[14] = (raw - 0x79) * 4;
        ss[9] = 0x7fffffff;
        ss[8] = 0x7fffffff;
        ss[12] = 1;
        return 0;
    }
    if (ss[4] == 7) {
        /* LTE: the first two fields are rsrq and rsrp. */
        if (ss[0] > 0x22 && ss[0] != 0xff) {
            LOGI("Recevice an invalid value from modem for <rsrq>");
            return -1;
        }
        ss[7] = ss[1] - 0x8d;
        if (ss[1] > 0x61) {
            LOGI("Recevice an invalid value from modem for <rsrp>");
            return -1;
        }
        ss[12] = 1;
        return 0;
    }
    LOGI("Recevice an invalid value from modem for <act>");
    return -1;
}

static void requestSignalStrength(RIL_Token t) {
    ATChannel* c = req_channel(t, s_sock);
    ATResponse* p = NULL;
    int ss[16];

    /* Signal strength response is 16 ints; SPEC.md §16. */
    if (!c || at_send_command_singleline(c, "AT+ECSQ", "+ECSQ:", &p) < 0 ||
        at_response_count(p) < 1) {
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (parse_ecsq(at_response_line(p, 0), ss) < 0) {
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    at_response_free(p);
    complete(t, RIL_E_SUCCESS, ss, sizeof(ss));
}

/* RIL_REQUEST_VOICE_REGISTRATION_STATE / RIL_REQUEST_DATA_REGISTRATION_STATE
 * (requestRegistrationState 0x29ac4 and requestGprsRegistrationState 0x295d0).
 *
 * The reply is "+CREG: <n>,<stat>[,<lac>,<cid>,<act>,...]".  With reporting
 * mode 3 the modem echoes the mode as the first integer, and the stock only
 * reads the cell fields when the state it derived is one of the two "the
 * modem has a cell" values (1 or 5, i.e. (stat & ~4) == 1); otherwise the
 * answer is the state alone with "-1" for the location and 0 for the radio
 * technology.  The observed answers for "+CREG: 3,<stat>" are in
 * NOTES-phone.md.
 *
 * The voice answer also has a vendor tail: after the four standard fields the
 * blob sends nine empty strings and a "0" (14 strings in all), which is what
 * the framework's 1.x radio HAL expects from this vendor library.
 *
 * Unlike the earlier round the data path asks AT+PSBEARER? after AT+CGREG?
 * again, but only when the modem reports a cell, which is the condition the
 * blob uses (0x2985e); with no cell the phone sends neither command.
 */
static const int s_act_map[8] = {1, 1, 3, 2, 9, 10, 11, 14};

/* convertRegState 0x265d8: the modem's registration state becomes the one the
 * framework knows, with the emergency-only bit set for every state in which
 * the phone can still place an emergency call.  The table was read off the
 * blob by answering one stat at a time (NOTES-phone.md). */
static int convert_reg_state(int stat) {
    switch (stat) {
        case 0: return 10;
        case 2: return 12;
        case 3: return 13;
        case 4: return 14;
        case 6: return 1;
        case 7: return 5;
        case 8: return 10;
        case 9: return 1;
        case 10: return 5;
        default: return stat;
    }
}

static void requestRegistrationState(RIL_Token t, int data_reg) {
    ATChannel* c = req_channel(t, s_sock);
    ATResponse* p = NULL;
    const char* cmd = data_reg ? "AT+CGREG?" : "AT+CREG?";
    const char* prefix = data_reg ? "+CGREG:" : "+CREG:";
    char f[14][32];
    char* res[14];
    int i, count = data_reg ? 6 : 14;
    int nreg = 0, stat = -1, lac = -1, cid = -1, act = -1, cause = 0, reject = 0;
    int extended = 0;

    if (!c || at_send_command_singleline(c, cmd, prefix, &p) < 0 ||
        at_response_count(p) < 1) {
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    {
        char buf[160];
        char* q;
        snprintf(buf, sizeof(buf), "%s", at_response_line(p, 0));
        q = buf;
        if (at_tok_start(&q) < 0 || at_tok_nextint(&q, &nreg) < 0 ||
            at_tok_nextint(&q, &stat) < 0 || stat > 10) {
            LOGI("The value in the field <stat> is not valid: %d", stat);
            at_response_free(p);
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        if (!data_reg) stat = convert_reg_state(stat);
        /* Mode 3 echoes the mode; the stock only looks at the location when
         * the converted state says there is a cell. */
        if (nreg == 3) {
            extended = (stat & ~4) == 1;
            if (!extended) LOGI("dontChangeFormat=0");
        } else {
            extended = 1;
        }
        if (extended && at_tok_hasmore(&q)) {
            int ok = 1;
            if (at_tok_nexthexint(&q, &lac) < 0 || lac > 0xffff || lac < 0) ok = 0;
            if (ok && at_tok_nexthexint(&q, &cid) < 0) ok = 0;
            if (ok && at_tok_hasmore(&q)) at_tok_nextint(&q, &act);
            if (ok && at_tok_hasmore(&q)) at_tok_nextint(&q, &cause);
            if (ok && at_tok_hasmore(&q)) at_tok_nextint(&q, &reject);
            if (!ok) {
                LOGI("The value in the field <lac> or <stat> is not valid. <stat>:%d", stat);
                at_response_free(p);
                complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
                return;
            }
        }
    }
    at_response_free(p);
    p = NULL;
    if (data_reg && extended) {
        /* Once the modem reports a cell the stock's data path frees the
         * AT+CGREG? answer and asks AT+PSBEARER? (blob 0x2985e-0x29888,
         * requestGprsRegistrationState).  When that reply carries a line the
         * stock takes the radio technology from it through a table lookup at
         * 0x298de; that table is not decoded, so the CGREG <act> is kept and
         * the reply is only logged.  A modem that answers OK alone - the
         * phone and the emulated one - leaves the CGREG value in place, which
         * is what the blob does with no <line>. */
        ATResponse* pb = NULL;
        if (at_send_command_singleline(c, "AT+PSBEARER?", "+PSBEARER:", &pb) == 0 &&
            at_response_count(pb) >= 1)
            LOGI("+PSBEARER: %s", at_response_line(pb, 0));
        at_response_free(pb);
    }

    /* The answer's state also updates the restricted state of the slot and
     * the stock sends RIL_UNSOL_RESTRICTED_STATE_CHANGED when the value
     * changes (voice: blob 0x29d90-0x29daa clears the three CS bits when the
     * modem reports a cell and sets CS_EMERGENCY when it does not; data: the
     * same with PS_ALL, 0x2998c-0x299ac). */
    {
        int rs = s_slot[s_sock].restrictedState & ~(data_reg ? 0x10 : 7);
        if (!extended) rs |= data_reg ? 0x10 : 2;
        emit_restricted_state(rs, s_sock);
    }

    memset(f, 0, sizeof(f));
    snprintf(f[0], sizeof(f[0]), "%d", stat);
    if (!extended) {
        /* No location: the stock answers stat, -1, -1, 0 and stops. */
        snprintf(f[1], sizeof(f[1]), "-1");
        snprintf(f[2], sizeof(f[2]), "-1");
        snprintf(f[3], sizeof(f[3]), "0");
        count = 4;
    } else {
        snprintf(f[1], sizeof(f[1]), "%x", lac);
        snprintf(f[2], sizeof(f[2]), "%x", cid);
        if (act >= 0 && act < 8)
            snprintf(f[3], sizeof(f[3]), "%d", s_act_map[act]);
        else
            snprintf(f[3], sizeof(f[3]), "%d", act < 0 ? 0 : act);
        if (data_reg) {
            snprintf(f[4], sizeof(f[4]), "%d", cause);
            snprintf(f[5], sizeof(f[5]), "%d", reject);
        } else {
            /* Nine empty vendor fields, then "0". */
            for (i = 4; i < 13; i++) f[i][0] = 0;
            snprintf(f[13], sizeof(f[13]), "0");
        }
    }
    for (i = 0; i < count; i++) res[i] = f[i];
    complete(t, RIL_E_SUCCESS, res, count * sizeof(char*));
}

static void requestOperator(RIL_Token t) {
    struct slot* sl = cur_slot();
    ATChannel* c = req_channel(t, s_sock);
    ATResponse* p = NULL;
    char* res[3] = {NULL, NULL, NULL};
    char name[64] = "";
    int mode = 0, format = 0;
    int have_more = 0;

    if (!c || at_send_command_singleline(c, "AT+COPS?", "+COPS:", &p) < 0 ||
        at_response_count(p) < 1) {
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    {
        char buf[160];
        char* q;
        snprintf(buf, sizeof(buf), "%s", at_response_line(p, 0));
        q = buf;
        if (at_tok_start(&q) < 0 || at_tok_nextint(&q, &mode) < 0) {
            at_response_free(p);
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        if (mode > 4) {
            LOGI("The <mode> is an invalid value!!!");
            at_response_free(p);
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        have_more = at_tok_hasmore(&q) ? 1 : 0;
        if (mode == 2) {
            /* AT+COPS: 2 deregisters; the stock ignores the rest. */
            if (have_more) at_tok_nextint(&q, &format);
        } else if (have_more) {
            if (at_tok_nextint(&q, &format) < 0) {
                at_response_free(p);
                complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
                return;
            }
        }
    }
    if (mode == 2) {
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (!have_more) {
        /* The modem answered only the mode: ask MTK's extended form. */
        char buf[128];
        char* q;
        at_response_free(p);
        p = NULL;
        if (at_send_command_singleline(c, "AT+EOPS?", "+EOPS:", &p) < 0 ||
            at_response_count(p) < 1) {
            LOGI("EOPS got error response");
            at_response_free(p);
            /* The stock answers the three empty strings here, not an error. */
            complete(t, RIL_E_SUCCESS, res, sizeof(res));
            return;
        }
        snprintf(buf, sizeof(buf), "%s", at_response_line(p, 0));
        q = buf;
        if (at_tok_start(&q) < 0 || at_tok_nextint(&q, &mode) < 0 || mode > 4 || mode == 2 ||
            at_tok_nextint(&q, &format) < 0 || format != 2 || !at_tok_hasmore(&q)) {
            at_response_free(p);
            complete(t, RIL_E_SUCCESS, res, sizeof(res));
            return;
        }
        {
            char* oper = NULL;
            if (at_tok_nextstr(&q, &oper) < 0 || !oper) {
                at_response_free(p);
                complete(t, RIL_E_SUCCESS, res, sizeof(res));
                return;
            }
            snprintf(name, sizeof(name), "%s", oper);
        }
        if (name[0] < '0' || name[0] > '9') {
            LOGI("EOPS got invalid plmn response");
            snprintf(name, sizeof(name), "000000");
        }
        LOGI("EOPS Get operator code %s", name);
        snprintf(sl->operNumeric, sizeof(sl->operNumeric), "%s", name);
        res[0] = name;
        at_response_free(p);
        complete(t, RIL_E_SUCCESS, res, sizeof(char*));
        return;
    }
    if (format != 2) {
        LOGI("The <format> is incorrect: expect 2, receive %d", format);
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    {
        char buf[160];
        char* q;
        char* oper = NULL;
        snprintf(buf, sizeof(buf), "%s", at_response_line(p, 0));
        q = buf;
        if (at_tok_start(&q) < 0 || at_tok_nextint(&q, &mode) < 0 ||
            at_tok_nextint(&q, &format) < 0 || !at_tok_hasmore(&q) ||
            at_tok_nextstr(&q, &oper) < 0 || !oper) {
            at_response_free(p);
            complete(t, RIL_E_SUCCESS, res, sizeof(res));
            return;
        }
        snprintf(name, sizeof(name), "%s", oper);
    }
    snprintf(sl->operNumeric, sizeof(sl->operNumeric), "%s", name);
    LOGI("Get operator code %s", name);
    /* No NITZ notification has filled the name cache, so both names are the
     * code itself (getOperatorNamesFromNumericCode 0x269d4). */
    res[0] = name;
    res[1] = name;
    res[2] = name;
    at_response_free(p);
    complete(t, RIL_E_SUCCESS, res, sizeof(res));
}

static void requestQueryNetworkSelectionMode(RIL_Token t) {
    ATChannel* c = req_channel(t, s_sock);
    ATResponse* p = NULL;
    int mode = 0;

    if (!c || at_send_command_singleline(c, "AT+COPS?", "+COPS:", &p) < 0) {
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    {
        char buf[128];
        char* q;
        snprintf(buf, sizeof(buf), "%s", at_response_line(p, 0));
        q = buf;
        if (at_tok_start(&q) == 0) at_tok_nextint(&q, &mode);
    }
    at_response_free(p);
    complete_int(t, RIL_E_SUCCESS, mode);
}

static void requestSetNetworkSelectionAutomatic(RIL_Token t) {
    ATChannel* c = req_channel(t, s_sock);
    /* Automatic network selection sends AT+COPS=0. */
    if (!c || at_send_command(c, "AT+COPS=0") < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestSetNetworkSelectionManual(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    char cmd[64];
    const char* mccmnc = data;

    /* Manual selection keeps the stock RIL's spaces in AT+COPS=1, 2, "...". */
    if (!c || !mccmnc) {
        complete(t, RIL_E_INVALID_ARGUMENTS, NULL, 0);
        return;
    }
    snprintf(cmd, sizeof(cmd), "AT+COPS=1, 2, \"%s\"", mccmnc);
    if (at_send_command(c, cmd) < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestQueryAvailableNetworks(RIL_Token t) {
    ATChannel* c = req_channel(t, s_sock);
    ATResponse* p = NULL;
    char** res = NULL;
    int n = 0;

    /* AT+COPS=? entries become four response strings: long, short, numeric,
     * status word; SPEC.md §7. */
    if (!c || at_send_command_singleline(c, "AT+COPS=?", "+COPS:", &p) < 0) {
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    res = calloc(128, sizeof(char*));
    if (res) {
        char line[1024];
        char* q;
        snprintf(line, sizeof(line), "%s", at_response_line(p, 0));
        q = line;
        if (at_tok_start(&q) == 0) {
            while (at_tok_hasmore(&q) && n < 120) {
                char *tok = NULL, *lname = NULL, *sname = NULL, *num = NULL;
                int stat;
                if (at_tok_nextstr(&q, &tok) < 0 || !tok) break;
                if (tok[0] != '(' || tok[1] < '0' || tok[1] > '3') break;
                stat = tok[1] - '0';
                if (at_tok_nextstr(&q, &lname) < 0 || at_tok_nextstr(&q, &sname) < 0 ||
                    at_tok_nextstr(&q, &num) < 0)
                    break;
                if (strlen(num) == 5 || strlen(num) == 6) {
                    char entry[160];
                    const char* word = stat == 0 ? "unknown"
                                                 : stat == 1 ? "available"
                                                             : stat == 2 ? "current" : "forbidden";
                    res[n++] = strdup(lname);
                    res[n++] = strdup(sname);
                    res[n++] = strdup(num);
                    res[n++] = strdup(word);
                    (void)entry;
                }
                /* the parser consumes two further fields per entry */
                if (at_tok_hasmore(&q)) {
                    char* x = NULL;
                    at_tok_nextstr(&q, &x);
                }
                if (at_tok_hasmore(&q)) {
                    char* x = NULL;
                    at_tok_nextstr(&q, &x);
                }
            }
        }
    }
    at_response_free(p);
    if (!res) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, res, n * sizeof(char*));
    for (int i = 0; i < n; i++) free(res[i]);
    free(res);
}

/* Band mode 65 and available-band query 66 use MTK AT+EPBSE (SPEC.md §19). */
static void requestQueryCurrentBandMode(RIL_Token t) {
    ATChannel* c = req_channel(t, s_sock);
    ATResponse* p = NULL;
    char buf[128], *q;

    if (!c || at_send_command_singleline(c, "AT+EPBSE?", "+EPBSE:", &p) < 0 || !p ||
        at_response_count(p) <= 0) {
        at_response_free(p);
        return;
    }
    snprintf(buf, sizeof(buf), "%s", at_response_line(p, 0));
    q = buf;
    if (at_tok_start(&q) == 0) {
        at_tok_nextint(&q, &s_bandGsm);
        at_tok_nextint(&q, &s_bandUmts);
        at_tok_nextint(&q, &s_bandLte1);
        at_tok_nextint(&q, &s_bandLte2);
    }
    at_response_free(p);
}

static void requestSetBandMode(RIL_Token t, void* data, size_t datalen) {
    ATChannel* c = req_channel(t, s_sock);
    static const unsigned char modeByte[6] = {255, 10, 144, 0, 10, 10};
    static const unsigned short modeHalf[6] = {65535, 1, 18, 33, 17, 16};
    const int* in = data;
    char cmd[64];
    int mode, rc;

    if (!c || !in) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    mode = in[0];
    if (mode >= 0 && mode <= 5) {
        snprintf(cmd, sizeof(cmd), "AT+EPBSE=%u, %u", (unsigned)modeByte[mode],
                 (unsigned)modeHalf[mode]);
    } else if (mode == 100 && datalen >= 3 * sizeof(int)) {
        snprintf(cmd, sizeof(cmd), "AT+EPBSE=%d, %d", in[1], in[2]);
    } else {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    rc = at_send_command(c, cmd);
    complete(t, rc < 0 ? RIL_E_GENERIC_FAILURE : RIL_E_SUCCESS, NULL, 0);
}

static void requestQueryAvailableBandMode(RIL_Token t) {
    ATChannel* c = req_channel(t, s_sock);
    ATResponse* p = NULL;
    char buf[128], *q;
    int g = 0, u = 0, l1 = 0, l2 = 0;
    int out[16], idx = 2, r0 = 0;

    if (!c || at_send_command_singleline(c, "AT+EPBSE=?", "+EPBSE:", &p) < 0 || !p ||
        at_response_count(p) <= 0) {
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    snprintf(buf, sizeof(buf), "%s", at_response_line(p, 0));
    q = buf;
    if (at_tok_start(&q) < 0 || at_tok_nextint(&q, &g) < 0 || at_tok_nextint(&q, &u) < 0) {
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    at_tok_nextint(&q, &l1);
    at_tok_nextint(&q, &l2);
    s_bandGsm = g;
    s_bandUmts = u;
    s_bandLte1 = l1;
    s_bandLte2 = l2;
    at_response_free(p);

    memset(out, 0, sizeof(out));
    out[1] = 0;
    if (g == 0 && u == 0) goto store;
    if (g == 0 || (g & 0x0a) == 0x0a) {
        if (u == 0 || (u & 0x01) == 0x01) {
            out[2] = 1;
            idx = 3;
            if (g != 0) goto l70;
            goto l78;
        }
        if (g != 0) {
            idx = 2;
            goto l70;
        }
        idx = 2;
        goto l82;
    }
    idx = 2;
    goto l70;

l70:
    if ((g & 0x90) != 0x90) goto l98;
    if (u == 0) goto add2;
l82:
    if ((u & 0x12) != 0x12) goto l98;
add2:
    out[idx++] = 2;
    goto l98;
l78:
    if (u == 0 || (u & 0x12) == 0x12) goto add2;
l98:
    if ((u & 0x21) == 0x21) out[idx++] = 3;
    if (g == 0) {
        if (u == 0 || (u & 0x11) == 0x11) goto add4;
        if ((u & 0x10) == 0x10) {
            r0 = idx;
            goto add5;
        }
        goto store;
    }
    if ((g & 0x0a) == 0x0a) {
        if (u == 0 || (u & 0x11) == 0x11) {
            out[idx++] = 4;
        }
    }
    if ((g & 0x0a) != 0x0a) goto store;
    r0 = idx;
    if (u == 0 || (u & 0x10) == 0x10) goto add5;
    goto store;
add4:
    out[idx++] = 4;
    r0 = idx;
    if (u != 0 && (u & 0x10) != 0x10) goto store;
add5:
    out[r0] = 5;
    idx = r0 + 1;
store:
    out[0] = idx;
    complete(t, RIL_E_SUCCESS, out, (size_t)idx * sizeof(int));
}

static void requestGetPreferredNetworkType(RIL_Token t) {
    ATChannel* c = req_channel(t, s_sock);
    ATResponse* p = NULL;
    int rat = -1;

    /* AT+ERAT? returns four fields; the last two map to the RIL RAT. */
    if (!c || at_send_command_singleline(c, "AT+ERAT?", "+ERAT:", &p) < 0) {
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    {
        char buf[128];
        char* q;
        int a = 0, b = 0, code = -1, extra = -1;
        snprintf(buf, sizeof(buf), "%s", at_response_line(p, 0));
        q = buf;
        if (at_tok_start(&q) == 0 && at_tok_nextint(&q, &a) >= 0 && at_tok_nextint(&q, &b) >= 0 &&
            at_tok_nextint(&q, &code) >= 0 && at_tok_nextint(&q, &extra) >= 0) {
            switch (code) {
                case 0:
                    rat = 1;
                    break;
                case 1:
                    rat = 2;
                    break;
                case 2:
                    if (extra == 0)
                        rat = 3;
                    else if (extra == 1)
                        rat = 3;
                    else if (extra == 2)
                        rat = 0;
                    break;
                case 6:
                    if ((extra & ~4) == 0) rat = 9;
                    break;
                case 0xe:
                    if (extra == 0) rat = 10;
                    break;
                case 3:
                    if (extra == 0) rat = 11;
                    break;
                case 5:
                    if (extra == 0) rat = 12;
                    break;
            }
        }
    }
    at_response_free(p);
    if (rat < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete_int(t, RIL_E_SUCCESS, rat);
}

static void requestSetPreferredNetworkType(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    char cmd[32];
    int rat, code = -1, extra = 0;

    /* Map the RIL preferred RAT to AT+ERAT=<code>,<extra>. */
    if (!c || !data) {
        complete(t, RIL_E_INVALID_ARGUMENTS, NULL, 0);
        return;
    }
    rat = *(int*)data;
    switch (rat) {
        case 0:
            code = 2;
            extra = 0;
            break;
        case 1:
            code = 0;
            extra = 0;
            break;
        case 2:
            code = 1;
            extra = 0;
            break;
        case 3:
            code = 2;
            extra = 0;
            break;
        case 9:
            code = 6;
            extra = 0;
            break;
        case 10:
            code = 14;
            extra = 0;
            break;
        case 11:
            code = 3;
            extra = 0;
            break;
        case 12:
            code = 5;
            extra = 0;
            break;
        default:
            complete(t, RIL_E_MODE_NOT_SUPPORTED, NULL, 0);
            return;
    }
    snprintf(cmd, sizeof(cmd), "AT+ERAT=%d,%d", code, extra);
    if (at_send_command(c, cmd) < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestSetLocationUpdates(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    char cmd[32];
    int enable;
    /* enable 0 -> AT+CREG=1, 1 -> AT+CREG=2; other values are invalid. */
    if (!c || !data) {
        complete(t, RIL_E_INVALID_ARGUMENTS, NULL, 0);
        return;
    }
    enable = *(int*)data;
    if (enable != 0 && enable != 1) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    snprintf(cmd, sizeof(cmd), "AT+CREG=%d", enable ? 2 : 1);
    if (at_send_command(c, cmd) < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestVoiceRadioTech(RIL_Token t) {
    /* The modem answers on the first slot's first reader whatever socket
     * asked (stock transcript: AT+EPSB? on pttycmd1 for a socket-2
     * request). */
    ATChannel* c = chan_sel(RIL_SOCKET_1, RIL_CMD_1);
    ATResponse* p = NULL;
    int rat = 3;
    /* AT+EPSB? value maps 1 -> 1, 2 -> 2, anything else -> 3. */
    if (!c || at_send_command_singleline(c, "AT+EPSB?", "+EPSB:", &p) < 0) {
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    {
        int v = note_ps_capability(at_response_line(p, 0));
        if (v < 0) {
            at_response_free(p);
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        if (v == 1)
            rat = 1;
        else if (v == 2)
            rat = 2;
        else
            rat = 3;
    }
    at_response_free(p);
    complete_int(t, RIL_E_SUCCESS, rat);
}

static void requestSetCellInfoListRate(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    int rate;
    /* The stock RIL maps rate 0 to AT+ECELL=1 and any other rate to 0. */
    if (!c || !data) {
        complete(t, RIL_E_INVALID_ARGUMENTS, NULL, 0);
        return;
    }
    rate = *(int*)data;
    if (at_send_command(c, rate == 0 ? "AT+ECELL=1" : "AT+ECELL=0") < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestGetNeighboringCellIds(RIL_Token t) {
    ATChannel* c = req_channel(t, s_sock);
    ATResponse* p = NULL;
    struct ncell {
        char* cid;
        int rssi;
    };
    struct ncell cells[32];
    struct ncell* ptrs[32];
    char store[32][32];
    int n = 0;

    /* AT+ENBR: rat 1 -> "%04X%04X", rat 2 -> "%08X"; response is
     * RIL_NeighboringCell*[] of {char *cid; int rssi}. */
    if (!c || at_send_command_multiline(c, "AT+ENBR", "+ENBR:", &p) < 0) {
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    memset(store, 0, sizeof(store));
    memset(cells, 0, sizeof(cells));
    for (int i = 0; i < at_response_count(p) && n < 32; i++) {
        char buf[160], *q;
        int rat = 0, rssi = 0;
        snprintf(buf, sizeof(buf), "%s", at_response_line(p, i));
        q = buf;
        if (at_tok_start(&q) < 0) continue;
        if (at_tok_nextint(&q, &rat) < 0 || at_tok_nextint(&q, &rssi) < 0) continue;
        if (rat == 1) {
            int a = 0, b = 0;
            if (at_tok_nextint(&q, &a) < 0 || at_tok_nextint(&q, &b) < 0) continue;
            snprintf(store[n], sizeof(store[n]), "%04X%04X", b, a);
            cells[n].cid = store[n];
            cells[n].rssi = rssi;
            ptrs[n] = &cells[n];
            n++;
        } else if (rat == 2) {
            int a = 0;
            if (at_tok_nextint(&q, &a) < 0) continue;
            snprintf(store[n], sizeof(store[n]), "%08X", a);
            cells[n].cid = store[n];
            cells[n].rssi = rssi;
            ptrs[n] = &cells[n];
            n++;
        }
    }
    at_response_free(p);
    complete(t, RIL_E_SUCCESS, ptrs, n * sizeof(ptrs[0]));
}

static void requestSwitchWaitingAndActive(RIL_Token t) {
    ATChannel* c = req_channel(t, s_sock);
    if (!c || at_send_command(c, "AT+CHLD=2") < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestConference(RIL_Token t) {
    ATChannel* c = req_channel(t, s_sock);
    if (!c || at_send_command(c, "AT+CHLD=3") < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestUdub(RIL_Token t) {
    ATChannel* c = req_channel(t, s_sock);
    at_send_command(c, "ATH");
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestLastCallFailCause(RIL_Token t) {
    ATChannel* c = req_channel(t, s_sock);
    ATResponse* p = NULL;
    struct {
        int cause;
        char* vendor;
    } resp;
    char vendor[128] = "";

    /* AT+CEER cause mapping: 10->240, 0xa28->241, 0x804->242, 0x805->243,
     * 0->65535. */
    if (!c || at_send_command_singleline(c, "AT+CEER", "+CEER:", &p) < 0) {
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    {
        char buf[256], *q, *v = NULL;
        int code = 0;
        snprintf(buf, sizeof(buf), "%s", at_response_line(p, 0));
        q = buf;
        if (at_tok_start(&q) < 0 || at_tok_nextint(&q, &code) < 0 || at_tok_nextstr(&q, &v) < 0) {
            at_response_free(p);
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        if (v) snprintf(vendor, sizeof(vendor), "%s", v);
        if (code == 10)
            code = 0xf0;
        else if (code == 0xa28)
            code = 0xf1;
        else if (code == 0x804)
            code = 0xf2;
        else if (code == 0x805)
            code = 0xf3;
        else if (code != 0x875 && code != 0x17c && code != 0)
            ;
        else if (code == 0)
            code = 0xffff;
        resp.cause = code;
        resp.vendor = vendor;
    }
    at_response_free(p);
    complete(t, RIL_E_SUCCESS, &resp, sizeof(resp));
}

static void requestSeparateConnection(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    int idx = data ? *(int*)data : 0;
    char cmd[32];
    if (idx < 1 || idx > 9 || !c) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    snprintf(cmd, sizeof(cmd), "AT+CHLD=2%d", idx);
    if (at_send_command(c, cmd) < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestSetMute(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    char cmd[32];
    int muted = data ? *(int*)data : 0;
    snprintf(cmd, sizeof(cmd), "AT+CMUT=%d", muted ? 1 : 0);
    if (!c || at_send_command(c, cmd) < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestGetMute(RIL_Token t) {
    ATChannel* c = req_channel(t, s_sock);
    ATResponse* p = NULL;
    int muted = 0;
    if (!c || at_send_command_singleline(c, "AT+CMUT?", "+CMUT:", &p) < 0) {
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    {
        char buf[64], *q;
        snprintf(buf, sizeof(buf), "%s", at_response_line(p, 0));
        q = buf;
        at_tok_start(&q);
        at_tok_nextint(&q, &muted);
    }
    at_response_free(p);
    complete_int(t, RIL_E_SUCCESS, muted);
}

static void requestExplicitCallTransfer(RIL_Token t) {
    ATChannel* c = req_channel(t, s_sock);
    if (!c || at_send_command(c, "AT+CHLD=4") < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestSetSuppSvcNotification(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    char cmd[32];
    int enable = data ? *(int*)data : 0;
    snprintf(cmd, sizeof(cmd), "AT+CSSN=%d,%d", enable, enable);
    if (!c || at_send_command(c, cmd) < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestScreenState(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    int state = data ? *(int*)data : 1;

    /* Screen-on restores full registration reporting and refreshes signal;
     * screen-off switches to compact reporting and emits restricted-state 0. */
    if (!c) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (state == 0) {
        static const char* off[] = {
                "AT+ECREG=1", "AT+ECGREG=1", "AT+ECSQ=0", "AT+PSBEARER=0", "AT+ECEREG=1",
        };
        unsigned i;
        emit_restricted_state(0, s_sock);
        for (i = 0; i < sizeof(off) / sizeof(off[0]); i++)
            if (at_send_command(c, off[i]) < 0) {
                complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
                return;
            }
        complete(t, RIL_E_SUCCESS, NULL, 0);
        return;
    }
    {
        static const char* on[] = {
                "AT+ECREG=0", "AT+CREG=3", "AT+ECGREG=0", "AT+CGREG=3", "AT+ECSQ=1",
        };
        unsigned i;
        ATResponse* p = NULL;
        int ss[16];
        for (i = 0; i < sizeof(on) / sizeof(on[0]); i++)
            if (at_send_command(c, on[i]) < 0) {
                complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
                return;
            }
        if (at_send_command_singleline(c, "AT+ECSQ", "+ECSQ:", &p) == 0 &&
            parse_ecsq(at_response_line(p, 0), ss) == 0)
            unsol(RIL_UNSOL_SIGNAL_STRENGTH, ss, sizeof(ss), s_sock);
        at_response_free(p);
        at_send_command(c, "AT+PSBEARER=1");
        at_send_command(c, "AT+ECEREG=0");
        at_send_command(c, "AT+CEREG=3");
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestGetCurrentCalls(RIL_Token t) {
    ATChannel* c = req_channel(t, s_sock);
    ATResponse* p = NULL;
    RIL_Call* calls;
    RIL_Call** pp_calls;
    int n = 0, i;

    /* AT+CLCC multiline response, SPEC.md §7. */
    if (!c || at_send_command_multiline(c, "AT+CLCC", "+CLCC:", &p) < 0) {
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    calls = calloc(8, sizeof(RIL_Call));
    if (!calls) {
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    for (i = 0; i < at_response_count(p) && n < 8; i++) {
        char buf[160];
        char* q;
        int idx, dir, stat, mode, mpty;
        snprintf(buf, sizeof(buf), "%s", at_response_line(p, i));
        q = buf;
        if (at_tok_start(&q) < 0) continue;
        if (at_tok_nextint(&q, &idx) < 0 || at_tok_nextint(&q, &dir) < 0 ||
            at_tok_nextint(&q, &stat) < 0 || at_tok_nextint(&q, &mode) < 0 ||
            at_tok_nextint(&q, &mpty) < 0)
            continue;
        calls[n].index = idx;
        calls[n].isMT = (char)(dir == 1);
        calls[n].isMpty = (char)mpty;
        calls[n].isVoice = (char)(mode != 0 ? 0 : 1);
        calls[n].state =
                (stat == 0)
                        ? RIL_CALL_ACTIVE
                        : (stat == 1) ? RIL_CALL_HOLDING
                                      : (stat == 2) ? RIL_CALL_DIALING
                                                    : (stat == 3) ? RIL_CALL_ALERTING
                                                                  : (stat == 4) ? RIL_CALL_INCOMING
                                                                                : RIL_CALL_WAITING;
        calls[n].toa = 129;
        calls[n].numberPresentation = 0;
        calls[n].namePresentation = 0;
        if (at_tok_hasmore(&q)) {
            char* num = NULL;
            if (at_tok_nextstr(&q, &num) == 0 && num && *num) calls[n].number = strdup(num);
        }
        if (!calls[n].number) calls[n].number = strdup("");
        calls[n].name = strdup("");
        n++;
    }
    at_response_free(p);
    pp_calls = calloc(n ? n : 1, sizeof(*pp_calls));
    for (i = 0; pp_calls && i < n; i++) pp_calls[i] = &calls[i];
    complete(t, RIL_E_SUCCESS, pp_calls, n * sizeof(*pp_calls));
    free(pp_calls);
    for (i = 0; i < n; i++) {
        free(calls[i].number);
        free(calls[i].name);
    }
    free(calls);
}

static void requestDial(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    char cmd[128];
    const RIL_Dial* dial = data;
    const char* number;
    const char* clir_suffix = "";

    if (!c || !dial || !dial->address) {
        complete(t, RIL_E_INVALID_ARGUMENTS, NULL, 0);
        return;
    }
    number = dial->address;
    if (dial->clir == 1)
        clir_suffix = "#31#";
    else if (dial->clir == 2)
        clir_suffix = "*31#";
    /* AT+EVADSMOD=1 before a normal dial, then ATD<number><clir>; no
     * emergency handling in this RIL. */
    if (at_send_command(c, "AT+EVADSMOD=1") < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    snprintf(cmd, sizeof(cmd), "ATD%s%s;", number, clir_suffix);
    if (at_send_command(c, cmd) < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    s_dial_index = 1;
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestAnswer(RIL_Token t) {
    ATChannel* c = req_channel(t, s_sock);
    /* Answer with ATA. */
    if (!c || at_send_command(c, "ATA") < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestHangup(RIL_Token t, void* data, int all) {
    ATChannel* c = req_channel(t, s_sock);
    char cmd[32];

    if (!c) {
        complete(t, RIL_E_RADIO_NOT_AVAILABLE, NULL, 0);
        return;
    }
    if (all) {
        /* Hang up all calls with AT+CHLD=0. */
        snprintf(cmd, sizeof(cmd), "AT+CHLD=0");
    } else if (data) {
        /* Hang up one call with AT+CHLD=1<index>. */
        snprintf(cmd, sizeof(cmd), "AT+CHLD=1%d", *(int*)data);
    } else {
        complete(t, RIL_E_INVALID_ARGUMENTS, NULL, 0);
        return;
    }
    if (at_send_command(c, cmd) < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestDtmf(RIL_Token t, void* data) {
    (void)data;
    /* Without an active-call path DTMF answers RIL_E_CANCELLED like the stock
     * radio/call gate (SPEC.md §16). */
    complete(t, RIL_E_CANCELLED, NULL, 0);
}

static void requestSendSms(RIL_Token t, void* data, size_t datalen, int request) {
    ATChannel* c = req_channel(t, s_sock);
    ATResponse* p = NULL;
    RIL_SMS_Response resp;
    char* strings;
    const char* smsc;
    const char* pdu;
    char full[512];
    char cmd[640];
    int len;

    if (!c || !data || datalen < 2 * sizeof(char*)) {
        complete(t, RIL_E_INVALID_ARGUMENTS, NULL, 0);
        return;
    }
    strings = data;
    smsc = ((const char**)strings)[0];
    pdu = ((const char**)strings)[1];
    if (!smsc) smsc = "00";
    /* SMSC hex is even and 2..24 chars, PDU is even and at most 0xa4 bytes. */
    len = (int)strlen(smsc);
    if (len < 2 || len > 24 || (len & 1)) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (!pdu) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    len = (int)strlen(pdu);
    if ((len & 1) || len / 2 > 0xa4) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (request == 26) {
        /* SEND_SMS_EXPECT_MORE sends AT+CMMS=1 first. */
        if (at_send_command(c, "AT+CMMS=1") < 0) {
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
    }
    snprintf(full, sizeof(full), "%s%s", smsc, pdu);
    snprintf(cmd, sizeof(cmd), "AT+CMGS=%d, \"%s\"", len / 2, full);
    if (at_send_command_singleline(c, cmd, "+CMGS:", &p) < 0) {
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    memset(&resp, 0, sizeof(resp));
    {
        char buf[64];
        char* q;
        snprintf(buf, sizeof(buf), "%s", at_response_line(p, 0));
        q = buf;
        if (at_tok_start(&q) == 0) at_tok_nextint(&q, &resp.messageRef);
    }
    resp.ackPDU = NULL;
    resp.errorCode = 0;
    at_response_free(p);
    complete(t, RIL_E_SUCCESS, &resp, sizeof(resp));
}

/* SMS_ACKNOWLEDGE 37 (requestSMSAcknowledge 0x2f28d).  Without a pending
 * incoming SMS the stock answers GENERIC_FAILURE and sends nothing; with one
 * it acknowledges to the modem, GSM and IMS paths differing only in the
 * command name:
 *   accepted  AT+CNMA=1, 2, "0000"   / AT+EIMSCNMA=1, 2, "0000"
 *   rejected  AT+CNMA=2, 3, "00%02X00" with the failure cause, likewise for
 *             the IMS variant (strings at 0x68f00-0x68f58). */
static void requestSmsAcknowledge(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    int* v = data;
    int success = (v && v[0] == 1) ? 1 : 0;
    int cause = (v && v[1] >= 0) ? (v[1] & 0xff) : 0;
    int ims = s_smsIncomingType == 1;
    char cmd[64];

    if (s_smsIncomingType != 1 && s_smsIncomingType != 2) {
        LOGI("requestSMSAcknowledge: SMS type is SMS_NONE");
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (success)
        snprintf(cmd, sizeof(cmd), "%s=1, 2, \"0000\"", ims ? "AT+EIMSCNMA" : "AT+CNMA");
    else
        snprintf(cmd, sizeof(cmd), "%s=2, 3, \"00%02X00\"", ims ? "AT+EIMSCNMA" : "AT+CNMA",
                 cause);
    if (!c || at_send_command(c, cmd) < 0) {
        s_smsIncomingType = 0;
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    s_smsIncomingType = 0;
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestWriteSmsToSim(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    ATResponse* p = NULL;
    struct {
        int status;
        char* pdu;
        char* smsc;
    }* w = data;
    char full[512], cmd[640];
    int len;
    if (!c || !w || !w->pdu) {
        complete(t, RIL_E_INVALID_ARGUMENTS, NULL, 0);
        return;
    }
    if (w->status < 0 || w->status > 3) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    {
        const char* smsc = w->smsc ? w->smsc : "00";
        len = (int)strlen(w->pdu);
        if ((len & 1) || len / 2 > 0xa4 || !smsc[0]) {
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        snprintf(full, sizeof(full), "%s%s", smsc, w->pdu);
        snprintf(cmd, sizeof(cmd), "AT+CMGW=%d,%d, \"%s\"", len / 2, w->status, full);
    }
    if (at_send_command_singleline(c, cmd, "+CMGW:", &p) < 0) {
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    {
        int idx = 0;
        char buf[64], *q;
        snprintf(buf, sizeof(buf), "%s", at_response_line(p, 0));
        q = buf;
        if (at_tok_start(&q) == 0) at_tok_nextint(&q, &idx);
        at_response_free(p);
        complete_int(t, RIL_E_SUCCESS, idx);
    }
}

static void requestDeleteSmsOnSim(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    int idx = data ? *(int*)data : 0;
    char cmd[32];
    if (!c) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (idx > 0)
        snprintf(cmd, sizeof(cmd), "AT+CMGD=%d", idx);
    else if (idx == -1)
        snprintf(cmd, sizeof(cmd), "AT+CMGD=0,4");
    else {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (at_send_command(c, cmd) < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

/* Request 90 (GSM_SET_BROADCAST_SMS_CONFIG) and 93 (CDMA_SET_BROADCAST_SMS_
 * CONFIG).  The stock handler requestGSMSetBroadcastSMSConfigEx 0x56b41 first
 * reads the modem's current configuration (one AT+CSCB?, rild_sms_queryCBInfo)
 * and then answers an error: the phone's framework log has
 * "RIL_REQUEST_GSM_SET_BROADCAST_CONFIG error 2" (GENERIC_FAILURE) for every
 * one of the 40 requests, and the trace has exactly one AT+CSCB? per request
 * and no AT+CSCB= write.  Answering REQUEST_NOT_SUPPORTED instead (what the
 * replacement did until round 7) is visible to the framework as error 6.
 *
 * No CDMA half exists in the stock library: id 93 answers
 * RIL_E_REQUEST_NOT_SUPPORTED there too (the phone log shows error 6 for it).
 */
static int query_cb_info(ATChannel* c, int* mode, char* channels, size_t chcap, char* dcs,
                         size_t dcscap);

static void requestGsmSetBroadcastConfig(RIL_Token t) {
    ATChannel* c = req_channel(t, s_sock);
    int mode = 0;
    char channels[256], dcs[64];

    /* Read the current configuration; the answer does not depend on it. */
    if (c) (void)query_cb_info(c, &mode, channels, sizeof(channels), dcs, sizeof(dcs));
    complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
}

/* Request 112 (IMS_REGISTRATION_STATE): the stock library answers success with
 * two ints, 0 and 1, without any AT traffic (probed against the stock blob;
 * the framework reads them as unregistered with no radio technology).  IMS
 * itself stays with the stock IMS stack - only this one answer is reproduced,
 * because the framework asks for it on every boot and logs an error when the
 * RIL refuses. */
static void requestImsRegistrationState(RIL_Token t) {
    int rsp[2];
    rsp[0] = 0;
    rsp[1] = 1;
    complete(t, RIL_E_SUCCESS, rsp, sizeof(rsp));
}

/* GSM cell broadcast activation 91: 1 sends AT+CSCB=1; 0 reads the current
 * channels and DCS with AT+CSCB? and restores them with AT+CSCB=0
 * (SPEC.md §19). */
static int query_cb_info(ATChannel* c, int* mode, char* channels, size_t chcap, char* dcs,
                         size_t dcscap) {
    ATResponse* p = NULL;
    char buf[512], *q;
    int m = 0;
    char *ch = NULL, *dc = NULL;

    if (at_send_command_singleline(c, "AT+CSCB?", "+CSCB:", &p) < 0 || !p) {
        at_response_free(p);
        return -1;
    }
    snprintf(buf, sizeof(buf), "%s", at_response_line(p, 0));
    q = buf;
    if (at_tok_start(&q) < 0 || at_tok_nextint(&q, &m) < 0 || m > 1 ||
        at_tok_nextstr(&q, &ch) < 0 || !ch || at_tok_nextstr(&q, &dc) < 0 || !dc) {
        at_response_free(p);
        return -1;
    }
    *mode = m;
    snprintf(channels, chcap, "%s", ch);
    snprintf(dcs, dcscap, "%s", dc);
    at_response_free(p);
    return 0;
}

static void requestGsmSmsBroadcastActivation(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    int act = data ? *(int*)data : -1;
    char cmd[512], channels[256], dcs[256];
    int mode = 0, rc;

    if (!c) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (act == 1) {
        snprintf(cmd, sizeof(cmd), "AT+CSCB=1");
    } else if (act == 0) {
        if (query_cb_info(c, &mode, channels, sizeof(channels), dcs, sizeof(dcs)) < 0) {
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        snprintf(cmd, sizeof(cmd), "AT+CSCB=0, \"%s\", \"%s\"", channels, dcs);
    } else {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    rc = at_send_command(c, cmd);
    complete(t, rc < 0 ? RIL_E_GENERIC_FAILURE : RIL_E_SUCCESS, NULL, 0);
}

static void requestGetSmscAddress(RIL_Token t) {
    ATChannel* c = req_channel(t, s_sock);
    ATResponse* p = NULL;
    char buf[128], out[160];
    char *q, *num = NULL;
    int type = 0;
    if (!c || at_send_command_singleline(c, "AT+CSCA?", "+CSCA:", &p) < 0) {
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    snprintf(buf, sizeof(buf), "%s", at_response_line(p, 0));
    q = buf;
    if (at_tok_start(&q) == 0 && at_tok_nextstr(&q, &num) == 0 && num &&
        at_tok_nextint(&q, &type) == 0) {
        if (type == 0x91 && num[0] != '+')
            snprintf(out, sizeof(out), "+%s", num);
        else
            snprintf(out, sizeof(out), "%s", num);
        at_response_free(p);
        complete(t, RIL_E_SUCCESS, out, strlen(out) + 1);
        return;
    }
    at_response_free(p);
    complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
}

static void requestSetSmscAddress(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    const char* addr = data;
    const char* p;
    char cmd[128];
    int type;
    if (!c || !addr) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (addr[0] == '+') {
        p = addr + 1;
        type = 0x91;
    } else {
        p = addr;
        type = 0x81;
    }
    if (strlen(p) > 20) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    snprintf(cmd, sizeof(cmd), "AT+CSCA=\"%s\", %d", p, type);
    if (at_send_command(c, cmd) < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (at_send_command(c, "AT+CSAS") < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestReportSmsMemoryStatus(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    int avail = data ? *(int*)data : 0;
    char cmd[32];
    if (avail != 0 && avail != 1) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    snprintf(cmd, sizeof(cmd), "AT+EMEMS=1, %d", avail ? 0 : 1);
    if (!c || at_send_command(c, cmd) < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static int s_dataCid = -1;

/* AT context ids in use, modem-wide: one modem, one cid space, so a data call
 * on the second slot cannot reuse the first slot's context (stock transcript:
 * cid 1 for the first setup, cid 2 for the second). */
#define RIL_MAX_AT_CID 8
static int s_cidInUse[RIL_MAX_AT_CID];

static int alloc_at_cid(int want) {
    int i;
    if (want >= 1 && want < RIL_MAX_AT_CID && !s_cidInUse[want]) return want;
    for (i = 1; i < RIL_MAX_AT_CID; i++)
        if (!s_cidInUse[i]) return i;
    return -1;
}

static int any_cid_in_use(void) {
    int i;
    for (i = 1; i < RIL_MAX_AT_CID; i++)
        if (s_cidInUse[i]) return 1;
    return 0;
}

static void requestLastDataCallFailCause(RIL_Token t) {
    /* Stored data-call fail cause; with no data call the response is 14. */
    complete_int(t, RIL_E_SUCCESS, 14);
}

static void requestAllowData(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    int allow = data ? *(int*)data : 0;
    /* AT+EGTYPE=4 when allow == 1. */
    if (!c) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (allow == 1) {
        if (at_send_command(c, "AT+EGTYPE=4") < 0) {
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestSetInitialAttachApn(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    ATResponse* p = NULL;
    int supported = 0;
    (void)data;
    /* AT+EGMR=0,16 with prefix "+EGMR:" and first token "1" means initial
     * attach APN is supported; otherwise the query is retried and fails. */
    for (int i = 0; i < 2 && c; i++) {
        if (at_send_command_singleline(c, "AT+EGMR=0,16", "+EGMR:", &p) < 0) {
            at_response_free(p);
            p = NULL;
            continue;
        }
        if (at_response_count(p) > 0) {
            char buf[128], *q, *v = NULL;
            snprintf(buf, sizeof(buf), "%s", at_response_line(p, 0));
            q = buf;
            if (at_tok_start(&q) == 0 && at_tok_nextstr(&q, &v) == 0 && v)
                supported = !strcmp(v, "1");
        }
        at_response_free(p);
        p = NULL;
    }
    if (!supported) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestSetupDataCall(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    char** strs = data;
    RIL_Data_Call_Response_v11* resp;
    ATResponse* p = NULL;
    char cmd[512];
    const char* apn;
    const char* protocol;
    char addr[64] = "";
    char ifname[16];
    int at_cid;
    int first_pdn;

    (void)apn;
    if (!c || !strs) {
        complete(t, RIL_E_INVALID_ARGUMENTS, NULL, 0);
        return;
    }
    apn = strs[2] ? strs[2] : "";
    protocol = (strs[6] && strs[6][0]) ? strs[6] : "IP";
    at_cid = alloc_at_cid(strs[7] ? atoi(strs[7]) : 1);
    if (at_cid < 0) goto fail;
    first_pdn = !any_cid_in_use();
    /* First free PDN: internal cid index 0 is AT context 1 and ccmni0. */
    if (at_send_command(c, "AT+EGFB=0,1") < 0) goto fail;
    at_send_command(c, "AT+CGCONTRDP");
    at_send_command(c, "AT+CGCONTRDP");
    snprintf(cmd, sizeof(cmd), "AT+CGPRCO=%d,\"\",\"\",\"\",\"\",2,1,1,0,1", at_cid);
    at_send_command(c, cmd);
    snprintf(cmd, sizeof(cmd), "AT+CGDCONT=%d,\"%s\",\"%s\",,0,0", at_cid, protocol, apn);
    if (at_send_command(c, cmd) < 0) goto fail;
    at_send_command(c, "AT+CGEREP=1,0");
    snprintf(cmd, sizeof(cmd), "AT+CGACT=1,%d", at_cid);
    if (at_send_command_multiline(c, cmd, "+CGEV: ME PDN ACT ", &p) < 0 ||
        at_response_count(p) <= 0) {
        at_response_free(p);
        p = NULL;
        goto fail;
    }
    at_response_free(p);
    p = NULL;
    /* The stock reads the address of the modem's first context whatever cid
     * it activated (transcript: AT+CGPADDR=1 after AT+CGACT=1,2). */
    snprintf(cmd, sizeof(cmd), "AT+CGPADDR=1");
    if (at_send_command_singleline(c, cmd, "+CGPADDR:", &p) == 0) {
        char line[160];
        char* q;
        snprintf(line, sizeof(line), "%s", at_response_line(p, 0));
        q = line;
        if (at_tok_start(&q) == 0) {
            int rcid = -1;
            char* a1 = NULL;
            at_tok_nextint(&q, &rcid);
            if (at_tok_hasmore(&q) && at_tok_nextstr(&q, &a1) == 0 && a1)
                snprintf(addr, sizeof(addr), "%s", a1);
        }
    }
    if (p) {
        at_response_free(p);
        p = NULL;
    }
    /* The modem's data path is brought up once: later contexts only get
     * activated (stock transcript: no EGLD/CGDATA for the second PDN). */
    if (first_pdn) {
        snprintf(cmd, sizeof(cmd), "AT+EGLD=%d", at_cid);
        at_send_command(c, cmd);
        snprintf(cmd, sizeof(cmd), "AT+CGDATA=\"M-UPS\",%d,%d", at_cid, at_cid);
        at_send_command(c, cmd);
    }
    at_send_command(c, "AT+CGCONTRDP");
    at_send_command(c, "AT+CGSCONTRDP");
    at_send_command(c, "AT+CGEQOSRDP");
    at_send_command(c, "AT+CGTFTRDP");
    at_send_command(c, "AT+EGLNKPF?");
    at_send_command(c, "AT+CGPRCO?");
    snprintf(cmd, sizeof(cmd), "AT+CGACT?");
    at_send_command(c, cmd);

    resp = calloc(1, sizeof(*resp));
    if (!resp) goto fail;
    ccmni_name(0, ifname, sizeof(ifname));
    resp->status = 0;
    resp->suggestedRetryTime = 0;
    resp->cid = 0;
    resp->active = 2;
    resp->type = strdup(protocol);
    resp->ifname = strdup(ifname);
    resp->addresses = strdup(addr);
    resp->dnses = strdup("");
    resp->gateways = strdup(addr);
    resp->pcscf = strdup("");
    resp->mtu = 0;
    resp->eran_type = 1;
    ccmni_configure(ifname, addr, "");
    s_cidInUse[at_cid] = 1;
    s_dataCid = 0;
    complete(t, RIL_E_SUCCESS, resp, sizeof(*resp));
    free(resp->type);
    free(resp->ifname);
    free(resp->addresses);
    free(resp->dnses);
    free(resp->gateways);
    free(resp->pcscf);
    free(resp);
    return;
fail:
    at_response_free(p);
    complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
}

static void requestDeactivateDataCall(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    char** strs = data;
    char cmd[32];
    int cid = 1;

    if (strs && strs[0]) cid = atoi(strs[0]);
    /* Only a context in the local PDN table talks to the modem; a request for
     * a different cid completes successfully without AT traffic. */
    if (s_dataCid != cid) {
        complete(t, RIL_E_SUCCESS, NULL, 0);
        return;
    }
    snprintf(cmd, sizeof(cmd), "AT+CGACT=0,%d", cid);
    if (!c || at_send_command(c, cmd) < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestDataCallList(RIL_Token t) {
    ATChannel* c = req_channel(t, s_sock);

    /* AT+EGTYPE?; with no parsed PDN table entry the list is empty. */
    if (!c || at_send_command(c, "AT+EGTYPE?") < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestQueryClip(RIL_Token t) {
    ATChannel* c = req_channel(t, s_sock);
    ATResponse* p = NULL;
    int v = 0;
    int ok = 0;

    /* AT+ECUSD=1,1,"*#30#" with prefix "+CLIP:"; the response is the second
     * integer. */
    if (c && at_send_command_singleline(c, "AT+ECUSD=1,1,\"*#30#\"", "+CLIP:", &p) == 0) {
        char buf[128];
        char* q;
        int a = 0;
        snprintf(buf, sizeof(buf), "%s", at_response_line(p, 0));
        q = buf;
        if (at_tok_start(&q) == 0 && at_tok_nextint(&q, &a) >= 0 && at_tok_hasmore(&q) &&
            at_tok_nextint(&q, &v) >= 0)
            ok = 1;
    }
    at_response_free(p);
    if (!ok) {
        v = 0;
        complete(t, RIL_E_GENERIC_FAILURE, &v, sizeof(v));
        return;
    }
    complete(t, RIL_E_SUCCESS, &v, sizeof(v));
}

/* ---- cell info list (request 109, unsolicited 1036) and radio capability ---- */
struct cell_entry {
    unsigned char raw[72];
};

static int cell_hex(int c) {
    return hexval(c);
}

static void put_i32_at(unsigned char* b, int off, int v) {
    memcpy(b + off, &v, 4);
}

static int parse_cell_line(const char* line, int urc_mode, struct cell_entry*** out_pp,
                           int* out_n) {
    char buf[2048], *p;
    int num = 0, i;
    struct cell_entry** pp;

    *out_pp = NULL;
    *out_n = 0;
    if (!line) return -1;
    snprintf(buf, sizeof(buf), "%s", line);
    p = buf;
    if (at_tok_start(&p) < 0 || at_tok_nextint(&p, &num) < 0) return -1;
    if (num <= 0) return -1;
    pp = calloc(num, sizeof(*pp));
    if (!pp) return -1;
    for (i = 0; i < num; i++) {
        int v[14];
        struct cell_entry* e;
        int off2 = 0, off3 = 0;
        memset(v, 0, sizeof(v));
        pp[i] = calloc(1, sizeof(**pp));
        if (!pp[i]) goto fail;
        e = pp[i];
        if (at_tok_nextint(&p, &v[1]) < 0) {
            int a = 0, b = 0;
            if (!off2) {
                (void)a;
                (void)b;
            }
            goto fail;
        }
        if (at_tok_nexthexint(&p, &v[2]) < 0) goto fail;
        if (at_tok_nexthexint(&p, &v[3]) < 0) goto fail;
        if (at_tok_nextint(&p, &v[4]) < 0) goto fail;
        if (at_tok_nextint(&p, &v[5]) < 0) goto fail;
        if (at_tok_nextint(&p, &v[6]) < 0) goto fail;
        if (at_tok_nextint(&p, &v[7]) < 0) goto fail;
        if (at_tok_nextint(&p, &v[8]) < 0) goto fail;
        if (at_tok_nextint(&p, &v[9]) < 0) goto fail;
        if (at_tok_nextint(&p, &v[10]) < 0) goto fail;
        if (at_tok_nextint(&p, &v[11]) < 0) goto fail;
        if (at_tok_nextint(&p, &v[12]) < 0) goto fail;
        if (at_tok_nextint(&p, &v[13]) < 0) goto fail;
        if (i == 0) put_i32_at(e->raw, 4, 1); /* registered */
        if (v[1] == 7) {
            put_i32_at(e->raw, 0, 3);       /* LTE */
            put_i32_at(e->raw, 0x20, v[2]); /* ci */
            put_i32_at(e->raw, 0x18, v[4]); /* mcc */
            put_i32_at(e->raw, 0x1c, v[5]); /* mnc */
            put_i32_at(e->raw, 0x28, v[3]); /* tac */
            put_i32_at(e->raw, 0x24, v[6]); /* pci */
            put_i32_at(e->raw, 0x2c, v[7]); /* earfcn */
            put_i32_at(e->raw, 0x30, urc_mode ? v[9] : -(v[9] / 4));
            put_i32_at(e->raw, 0x34, urc_mode ? v[10] : -(v[10] / 4));
            put_i32_at(e->raw, 0x38, v[12]);
            put_i32_at(e->raw, 0x3c, v[13]);
            put_i32_at(e->raw, 0x40, v[11]);
        } else if (v[1] == 2) {
            put_i32_at(e->raw, 0, 4); /* WCDMA */
            put_i32_at(e->raw, 0x24, v[2]);
            put_i32_at(e->raw, 0x18, v[4]);
            put_i32_at(e->raw, 0x1c, v[5]);
            put_i32_at(e->raw, 0x20, v[3]);
            put_i32_at(e->raw, 0x28, v[6]);
            put_i32_at(e->raw, 0x2c, v[7]);
            put_i32_at(e->raw, 0x30, v[8]);
        } else {
            put_i32_at(e->raw, 0, 1); /* GSM */
            put_i32_at(e->raw, 0x24, v[2]);
            put_i32_at(e->raw, 0x18, v[4]);
            put_i32_at(e->raw, 0x1c, v[5]);
            put_i32_at(e->raw, 0x20, v[3]);
            put_i32_at(e->raw, 0x28, v[7]);
            put_i32_at(e->raw, 0x2c, v[8]);
        }
        (void)off2;
        (void)off3;
        (void)cell_hex;
    }
    *out_pp = pp;
    *out_n = num;
    return 0;
fail:
    for (i = 0; i < num; i++) free(pp[i]);
    free(pp);
    return -1;
}

static void free_cell_list(struct cell_entry** pp, int n) {
    int i;
    if (pp) {
        for (i = 0; i < n; i++) free(pp[i]);
        free(pp);
    }
}

/* The modem is one for both slots: a power-off or a reset reaches every
 * socket.  The stock emits 3028 once per socket id in resetRadio
 * (0x3361e-0x33636); the transcript has both ids on both sockets. */
static void emit_modem_off_urcs(int idx) {
    int sock;
    for (sock = RIL_SOCKET_1; sock <= RIL_SOCKET_2; sock++) {
        RIL_RadioState st = RADIO_STATE_OFF;
        if (s_slot[sock].radioState != RADIO_STATE_OFF) {
            s_slot[sock].radioState = RADIO_STATE_OFF;
            unsol(RIL_UNSOL_RESPONSE_RADIO_STATE_CHANGED, &st, sizeof(st),
                  (RIL_SOCKET_ID)sock);
            unsol(RIL_UNSOL_RESPONSE_SIM_STATUS_CHANGED, NULL, 0, (RIL_SOCKET_ID)sock);
        }
        unsol(3002, &idx, sizeof(idx), (RIL_SOCKET_ID)sock);
        unsol(3028, NULL, 0, (RIL_SOCKET_ID)sock);
    }
    s_slotOnMask = 0;
}

static void requestModemPowerOff(RIL_Token t) {
    struct slot* sl = cur_slot();
    ATChannel* c = req_channel(t, s_sock);
    RIL_RadioState st = RADIO_STATE_OFF;
    int idx = 0;
    if (!c || at_send_command(c, "AT+EPOF") < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (sl->radioState != RADIO_STATE_OFF) {
        sl->radioState = RADIO_STATE_OFF;
        unsol(RIL_UNSOL_RESPONSE_RADIO_STATE_CHANGED, &st, sizeof(st), s_sock);
        unsol(RIL_UNSOL_RESPONSE_SIM_STATUS_CHANGED, NULL, 0, s_sock);
    }
    emit_restricted_state(0x14, s_sock);
    emit_modem_off_urcs(idx);
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

/* RESET_RADIO 58: with the radio on, query the main protocol with AT+ES3G?
 * then power the modem off with AT+EPOF; always emit 3002/3028 and succeed
 * (SPEC.md §19). */
static void requestResetRadio(RIL_Token t) {
    struct slot* sl = cur_slot();
    ATChannel* c = req_channel(t, s_sock);
    ATResponse* p = NULL;
    int zero = 0;

    if (!c) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (sl->radioState == RADIO_STATE_ON) {
        at_send_command_singleline(c, "AT+ES3G?", "+ES3G:", &p);
        at_response_free(p);
        if (at_send_command(c, "AT+EPOF") < 0) {
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
    }
    emit_modem_off_urcs(zero);
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestModemPowerOn(RIL_Token t) {
    /* On the CCCI power-on branch there is no AT command, the radio state is
     * unchanged and the request completes successfully. */
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestGetCellInfoList(RIL_Token t) {
    ATChannel* c = req_channel(t, s_sock);
    ATResponse* q = NULL;
    struct cell_entry** pp = NULL;
    int n = 0;

    if (!c || at_send_command_singleline(c, "AT+ECELL", "+ECELL:", &q) < 0 || !q ||
        at_response_count(q) <= 0 || parse_cell_line(at_response_line(q, 0), 0, &pp, &n) < 0) {
        at_response_free(q);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    at_response_free(q);
    complete(t, RIL_E_SUCCESS, pp, (size_t)n * 72);
    free_cell_list(pp, n);
}

static void requestSetRadioCapability(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    RIL_RadioCapability rc;
    int phase;

    if (!data) {
        complete(t, RIL_E_INVALID_ARGUMENTS, NULL, 0);
        return;
    }
    memcpy(&rc, data, sizeof(rc));
    phase = rc.phase;
    if (phase == 1) {
        rc.status = 1;
        complete(t, RIL_E_SUCCESS, &rc, sizeof(rc));
    } else if (phase == 2) {
        ATResponse* q = NULL;
        if (c) at_send_command_singleline(c, "AT+ES3G?", "+ES3G:", &q);
        at_response_free(q);
        rc.status = 1;
        complete(t, RIL_E_SUCCESS, &rc, sizeof(rc));
    } else if (phase == 4) {
        rc.phase = 0;
        rc.status = 1;
        complete(t, RIL_E_SUCCESS, &rc, sizeof(rc));
    } else {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
    }
}

/* RIL_REQUEST_ACKNOWLEDGE_INCOMING_GSM_SMS_WITH_PDU: data is a two-string
 * array {success("1"/"0"), ack PDU hex}.  The incoming SMS type selects the
 * command; without one the request fails. */
static void requestAckSmsWithPdu(RIL_Token t, void* data) {
    char** ss = data;
    ATChannel* c = req_channel(t, s_sock);
    const char* success = (ss && ss[0]) ? ss[0] : "";
    const char* pdu = (ss && ss[1]) ? ss[1] : "";
    char cmd[900];
    int smsType = 0; /* 0 none, 1 IMS, 2 GSM */
    (void)c;

    if (s_smsIncomingType == 2)
        smsType = 2;
    else if (s_smsIncomingType == 1)
        smsType = 1;
    if (!smsType) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (success[0] == '1') {
        if (smsType == 2)
            snprintf(cmd, sizeof(cmd), "AT+CNMA=1, 2, \"%s\"", pdu);
        else
            snprintf(cmd, sizeof(cmd), "AT+EIMSCNMA=1, 2, \"%s\"", pdu);
    } else if (success[0] == '0') {
        if (smsType == 2)
            snprintf(cmd, sizeof(cmd), "AT+CNMA=2, 3, \"%s\"", pdu);
        else
            snprintf(cmd, sizeof(cmd), "AT+EIMSCNMA=2, 3, \"%s\"", pdu);
    } else {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (at_send_command(c, cmd) < 0) {
        s_smsIncomingType = 0;
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    s_smsIncomingType = 0;
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

/* ---- supplementary services (USSD, CLIR, call forwarding/waiting) ---- */
struct cf_info {
    int status;
    int reason;
    int serviceClass;
    int toa;
    char* number;
    int timeSeconds;
};

static const char* ss_prefix(int status) {
    switch (status) {
        case 0:
            return "#";
        case 1:
            return "*";
        case 2:
            return "*#";
        case 3:
            return "**";
        case 4:
            return "##";
        default:
            return "";
    }
}

static const char* ss_reason(int reason) {
    switch (reason) {
        case 0:
            return "21";
        case 1:
            return "67";
        case 2:
            return "61";
        case 3:
            return "62";
        case 4:
            return "002";
        case 5:
            return "004";
        default:
            return "";
    }
}

static const char* ss_bscode(int serviceClass) {
    switch (serviceClass) {
        case 1:
            return "11";
        case 4:
            return "13";
        case 5:
            return "19";
        case 8:
            return "16";
        case 12:
            return "12";
        case 13:
            return "10";
        case 16:
            return "24";
        case 17:
            return "26";
        case 32:
            return "25";
        case 48:
            return "20";
        case 64:
            return "99";
        case 80:
            return "22";
        case 160:
            return "21";
        case 512:
            return "24";
        case 528:
            return "24";
        default:
            return "";
    }
}

static void utf8_append(uint32_t cp, char** out, const char* end) {
    char* o = *out;
    if (cp < 0x80) {
        if (o + 1 < end) *o++ = (char)cp;
    } else if (cp < 0x800) {
        if (o + 2 < end) {
            o[0] = (char)(0xc0 | (cp >> 6));
            o[1] = (char)(0x80 | (cp & 0x3f));
            o += 2;
        }
    } else if (cp < 0x10000) {
        if (o + 3 < end) {
            o[0] = (char)(0xe0 | (cp >> 12));
            o[1] = (char)(0x80 | ((cp >> 6) & 0x3f));
            o[2] = (char)(0x80 | (cp & 0x3f));
            o += 3;
        }
    } else {
        if (o + 4 < end) {
            o[0] = (char)(0xf0 | (cp >> 18));
            o[1] = (char)(0x80 | ((cp >> 12) & 0x3f));
            o[2] = (char)(0x80 | ((cp >> 6) & 0x3f));
            o[3] = (char)(0x80 | (cp & 0x3f));
            o += 4;
        }
    }
    *out = o;
}

static char* ucs2be_hex_to_utf8(const char* hex, int strip_first_word) {
    int len = (int)strlen(hex);
    int i = strip_first_word ? 4 : 0;
    char* out = malloc(len + 8);
    char* o = out;
    if (!out) return strdup("");
    for (; i + 3 < len; i += 4) {
        int a = hexval(hex[i]), b = hexval(hex[i + 1]);
        int c = hexval(hex[i + 2]), d = hexval(hex[i + 3]);
        uint32_t cp;
        if (a < 0 || b < 0 || c < 0 || d < 0) break;
        cp = (uint32_t)((a << 12) | (b << 8) | (c << 4) | d);
        utf8_append(cp, &o, out + len + 8);
    }
    *o = 0;
    return out;
}

static char* bytes_hex_to_latin1_utf8(const char* hex) {
    int len = (int)strlen(hex), i;
    char* out = malloc(len / 2 + 8);
    char* o = out;
    if (!out) return strdup("");
    for (i = 0; i + 1 < len; i += 2) {
        int a = hexval(hex[i]), b = hexval(hex[i + 1]);
        if (a < 0 || b < 0) break;
        utf8_append((uint32_t)((a << 4) | b), &o, out + len / 2 + 8);
    }
    *o = 0;
    return out;
}

static char* utf8_to_ucs2_hex(const char* s) {
    const unsigned char* p = (const unsigned char*)s;
    int maxunits = 160, n = 0;
    char* out = malloc(maxunits * 4 + 1);
    char* o = out;
    if (!out) return NULL;
    while (p && *p && n < maxunits) {
        uint32_t cp;
        if (*p < 0x80)
            cp = *p++;
        else if ((*p & 0xe0) == 0xc0 && p[1]) {
            cp = ((uint32_t)(p[0] & 0x1f) << 6) | (p[1] & 0x3f);
            p += 2;
        } else if ((*p & 0xf0) == 0xe0 && p[1] && p[2]) {
            cp = ((uint32_t)(p[0] & 0x0f) << 12) | ((uint32_t)(p[1] & 0x3f) << 6) | (p[2] & 0x3f);
            p += 3;
        } else if ((*p & 0xf8) == 0xf0 && p[1] && p[2] && p[3]) {
            cp = ((uint32_t)(p[0] & 7) << 18) | ((uint32_t)(p[1] & 0x3f) << 12) |
                 ((uint32_t)(p[2] & 0x3f) << 6) | (p[3] & 0x3f);
            p += 4;
        } else {
            cp = 0xfffd;
            p++;
        }
        if (cp > 0xffff) cp = 0xfffd;
        o += sprintf(o, "%04x", (unsigned)cp);
        n++;
    }
    *o = 0;
    return out;
}

static void requestSendUssd(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    const char* str = data;
    char* hex;
    char cmd[900];
    if (!c || !str) {
        complete(t, RIL_E_INVALID_ARGUMENTS, NULL, 0);
        return;
    }
    hex = utf8_to_ucs2_hex(str);
    if (!hex) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    snprintf(cmd, sizeof(cmd), "AT+ECUSD=2,1,\"%s\",72", hex);
    free(hex);
    if (at_send_command(c, cmd) < 0) {
        at_send_command(c, "AT+ECUSD=2,2");
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestCancelUssd(RIL_Token t) {
    ATChannel* c = req_channel(t, s_sock);
    if (!c || at_send_command(c, "AT+ECUSD=2,2") < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestClir(RIL_Token t, void* data, size_t datalen) {
    ATChannel* c = req_channel(t, s_sock);
    if (!c) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (datalen >= sizeof(int) && data) {
        char cmd[32];
        snprintf(cmd, sizeof(cmd), "AT+CLIR=%d", *(int*)data);
        if (at_send_command(c, cmd) < 0) {
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        complete(t, RIL_E_SUCCESS, NULL, 0);
    } else {
        ATResponse* q = NULL;
        int out[2] = {0, 0};
        int ok = 0;
        if (at_send_command_singleline(c, "AT+ECUSD=1,1,\"*#31#\"", "+CLIR:", &q) == 0 && q &&
            at_response_count(q) > 0) {
            char buf[128], *p;
            snprintf(buf, sizeof(buf), "%s", at_response_line(q, 0));
            p = buf;
            if (at_tok_start(&p) == 0 && at_tok_nextint(&p, &out[0]) >= 0) {
                if (at_tok_hasmore(&p) && at_tok_nextint(&p, &out[1]) >= 0) ok = 1;
            }
        }
        at_response_free(q);
        complete(t, ok ? RIL_E_SUCCESS : RIL_E_GENERIC_FAILURE, out, sizeof(out));
    }
}

static void requestSetCallForward(RIL_Token t, void* data, int is_set) {
    ATChannel* c = req_channel(t, s_sock);
    const struct cf_info* in = data;
    int status, reason, serviceClass, toa;
    const char* number;
    char cmd[512];
    size_t o;
    int fp;

    if (!c || !in) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    status = in->status;
    reason = in->reason;
    serviceClass = in->serviceClass;
    toa = in->toa;
    number = in->number;
    if (!is_set && reason > 3) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (is_set && status == 1 && number && number[0]) status = 3;
    snprintf(cmd, sizeof(cmd), "AT+ECUSD=1,1,\"%s%s", ss_prefix(status), ss_reason(reason));
    o = strlen(cmd);
    fp = ((status & ~2) == 1);
    if (number && number[0] && fp) {
        if (toa == 0x91 && number[0] != '+')
            snprintf(cmd + o, sizeof(cmd) - o, "*+%s", number);
        else
            snprintf(cmd + o, sizeof(cmd) - o, "*%s", number);
        o = strlen(cmd);
    } else {
        fp = 0;
    }
    if (serviceClass) {
        const char* bs = ss_bscode(serviceClass);
        if (fp)
            snprintf(cmd + o, sizeof(cmd) - o, "*%s", bs);
        else
            snprintf(cmd + o, sizeof(cmd) - o, "**%s", bs);
    }
    o = strlen(cmd);
    snprintf(cmd + o, sizeof(cmd) - o, "#\"");
    if (is_set && number && number[0]) {
        int nl = (int)strlen(number);
        if (nl > 0xa0) nl = 0xa0;
        o = strlen(cmd);
        snprintf(cmd + o, sizeof(cmd) - o, ",,%d", nl);
    }
    if (!is_set) {
        ATResponse* q = NULL;
        struct cf_info* arr = NULL;
        struct cf_info** pp = NULL;
        int n = 0, i;
        if (at_send_command_multiline(c, cmd, "+CCFC:", &q) < 0) {
            at_response_free(q);
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        arr = calloc(16, sizeof(*arr));
        for (i = 0; arr && i < at_response_count(q) && n < 16; i++) {
            char buf[512], *p;
            int st = 0, cls = -1, t = 0, sa = 0, tm = 0;
            char *num = NULL, *sub = NULL;
            snprintf(buf, sizeof(buf), "%s", at_response_line(q, i));
            p = buf;
            if (at_tok_start(&p) < 0) continue;
            if (at_tok_nextint(&p, &st) < 0) continue;
            if (at_tok_hasmore(&p) && at_tok_nextint(&p, &cls) < 0) cls = -1;
            arr[n].status = st;
            arr[n].reason = reason;
            arr[n].serviceClass = cls >= 0 ? cls : 0;
            if (at_tok_hasmore(&p) && at_tok_nextstr(&p, &num) >= 0 && num) {
                arr[n].number = strdup(num);
                if (at_tok_hasmore(&p) && at_tok_nextint(&p, &t) >= 0) arr[n].toa = t;
                if (at_tok_hasmore(&p) && at_tok_nextstr(&p, &sub) >= 0) {
                    if (at_tok_hasmore(&p) && at_tok_nextint(&p, &sa) >= 0) {
                        if (at_tok_hasmore(&p) && at_tok_nextint(&p, &tm) >= 0)
                            arr[n].timeSeconds = tm;
                    }
                }
            }
            if (!arr[n].number) arr[n].number = strdup("");
            n++;
        }
        at_response_free(q);
        pp = calloc(n ? n : 1, sizeof(*pp));
        for (i = 0; i < n; i++) pp[i] = &arr[i];
        complete(t, RIL_E_SUCCESS, pp, n * sizeof(*pp));
        for (i = 0; i < n; i++) free(arr[i].number);
        free(pp);
        free(arr);
    } else {
        if (at_send_command(c, cmd) < 0) {
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        complete(t, RIL_E_SUCCESS, NULL, 0);
    }
}

static void requestCallWaiting(RIL_Token t, void* data, size_t datalen) {
    ATChannel* c = req_channel(t, s_sock);
    if (!c) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    if (datalen >= 2 * sizeof(int) && data) {
        int enable = ((int*)data)[0];
        int serviceClass = ((int*)data)[1];
        char cmd[128];
        if (serviceClass)
            snprintf(cmd, sizeof(cmd), "AT+ECUSD=1,1,\"%s43*%s#\"", enable ? "*" : "#",
                     ss_bscode(serviceClass));
        else
            snprintf(cmd, sizeof(cmd), "AT+ECUSD=1,1,\"%s43#\"", enable ? "*" : "#");
        if (at_send_command(c, cmd) < 0) {
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        complete(t, RIL_E_SUCCESS, NULL, 0);
    } else {
        ATResponse* q = NULL;
        int out[2] = {0, 0};
        int i;
        if (at_send_command_multiline(c, "AT+ECUSD=1,1,\"*#43#\"", "+CCWA:", &q) < 0) {
            at_response_free(q);
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        for (i = 0; i < at_response_count(q); i++) {
            char buf[256], *p;
            int st = 0, cls = 0;
            snprintf(buf, sizeof(buf), "%s", at_response_line(q, i));
            p = buf;
            if (at_tok_start(&p) < 0) continue;
            if (at_tok_nextint(&p, &st) < 0) continue;
            if (at_tok_hasmore(&p) && at_tok_nextint(&p, &cls) < 0) cls = 0;
            if (st == 1) out[0] = 1;
            out[1] |= cls;
        }
        at_response_free(q);
        complete(t, RIL_E_SUCCESS, out, sizeof(out));
    }
}

/* ---- SIM logical channels, SIM APDU and SIM authentication ---- */
static int hexval(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int hex_decode(const char* s, unsigned char* out, int max) {
    int n = 0;
    if (!s) return 0;
    while (s[0] && s[1] && n < max) {
        int a = hexval(s[0]), b = hexval(s[1]);
        if (a < 0 || b < 0) break;
        out[n++] = (unsigned char)((a << 4) | b);
        s += 2;
    }
    return n;
}

static void hex_encode_lower(const unsigned char* in, int n, char* out) {
    static const char h[] = "0123456789abcdef";
    int i;
    for (i = 0; i < n; i++) {
        out[2 * i] = h[in[i] >> 4];
        out[2 * i + 1] = h[in[i] & 15];
    }
    out[2 * n] = 0;
}

static int b64_dec(const char* s, unsigned char* out, int max) {
    static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    int v = 0, bits = 0, n = 0;
    if (!s) return 0;
    for (; *s; s++) {
        const char* p;
        if (*s == '=') break;
        p = strchr(tbl, *s);
        if (!p) continue;
        v = (v << 6) | (int)(p - tbl);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (n < max) out[n++] = (unsigned char)((v >> bits) & 0xff);
        }
    }
    return n;
}

static char* b64_enc(const unsigned char* in, int n) {
    static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    int olen = ((n + 2) / 3) * 4;
    char* out = malloc(olen + 2);
    int i, o = 0;
    if (!out) return NULL;
    for (i = 0; i < n; i += 3) {
        unsigned v = (unsigned)in[i] << 16;
        int rem = n - i;
        if (rem > 1) v |= (unsigned)in[i + 1] << 8;
        if (rem > 2) v |= in[i + 2];
        out[o++] = tbl[(v >> 18) & 63];
        out[o++] = tbl[(v >> 12) & 63];
        out[o++] = rem > 1 ? tbl[(v >> 6) & 63] : '=';
        out[o++] = rem > 2 ? tbl[v & 63] : '=';
    }
    out[o++] = '\n';
    out[o] = 0;
    return out;
}

static int parse_cgla(ATResponse* q, int* sw1, int* sw2, char* data, size_t cap) {
    char buf[1024], *p;
    char* hex = NULL;
    int len = 0, i;

    *sw1 = *sw2 = -1;
    if (data && cap) data[0] = 0;
    if (!q || at_response_count(q) <= 0) return -1;
    snprintf(buf, sizeof(buf), "%s", at_response_line(q, 0));
    p = buf;
    if (at_tok_start(&p) < 0 || at_tok_nextint(&p, &len) < 0 || at_tok_nextstr(&p, &hex) < 0 ||
        !hex || len < 4)
        return -1;
    if ((int)strlen(hex) < len) return -1;
    {
        int a = hexval(hex[len - 4]), b = hexval(hex[len - 3]);
        int c = hexval(hex[len - 2]), d = hexval(hex[len - 1]);
        if (a < 0 || b < 0 || c < 0 || d < 0) return -1;
        *sw1 = (a << 4) | b;
        *sw2 = (c << 4) | d;
    }
    if (data && cap) {
        int n = len - 4;
        if (n >= (int)cap) n = (int)cap - 1;
        for (i = 0; i < n; i++) data[i] = hex[i];
        data[n] = 0;
    }
    return 0;
}

static int format_cgla(char* cmd, size_t cap, int session, const RIL_SIM_APDU* a) {
    const char* data = a->data ? a->data : "";
    int dlen = (int)strlen(data);
    unsigned cla = (unsigned)a->cla & 0xff;
    unsigned ins = (unsigned)a->instruction & 0xff;
    unsigned p1 = (unsigned)a->p1 & 0xff;
    unsigned p2 = (unsigned)a->p2 & 0xff;
    unsigned p3 = (unsigned)a->p3 & 0xff;

    if (dlen > 0) {
        if (session < 0)
            snprintf(cmd, cap, "AT+CGLA=0,%d,\"%02x%02x%02x%02x%02x%s\"", 10 + dlen, cla, ins, p1,
                     p2, p3, data);
        else
            snprintf(cmd, cap, "AT+CGLA=%d,%d,\"%02x%02x%02x%02x%02x%s\"", session, 10 + dlen, cla,
                     ins, p1, p2, p3, data);
    } else if (a->p3 < 0) {
        if (session < 0)
            snprintf(cmd, cap, "AT+CGLA=0,%d,\"%02x%02x%02x%02x\"", 8, cla, ins, p1, p2);
        else
            snprintf(cmd, cap, "AT+CGLA=%d,%d,\"%02x%02x%02x%02x\"", session, 8, cla, ins, p1, p2);
    } else {
        if (session < 0)
            snprintf(cmd, cap, "AT+CGLA=0,%d,\"%02x%02x%02x%02x%02x\"", 10, cla, ins, p1, p2, p3);
        else
            snprintf(cmd, cap, "AT+CGLA=%d,%d,\"%02x%02x%02x%02x%02x\"", session, 10, cla, ins, p1,
                     p2, p3);
    }
    return 0;
}

static void requestSimTransmitApdu(RIL_Token t, const RIL_SIM_APDU* a, int channel_mode) {
    ATChannel* c = req_channel(t, s_sock);
    ATResponse* q = NULL;
    char cmd[768], data[512];
    int sw1, sw2;
    struct sim_io_response res;

    memset(&res, 0, sizeof(res));
    if (!c || !a) {
        complete(t, RIL_E_INVALID_ARGUMENTS, NULL, 0);
        return;
    }
    if (channel_mode)
        format_cgla(cmd, sizeof(cmd), a->sessionid, a);
    else
        format_cgla(cmd, sizeof(cmd), -1, a);
    if (at_send_command_singleline(c, cmd, "+CGLA:", &q) < 0 ||
        parse_cgla(q, &sw1, &sw2, data, sizeof(data)) < 0) {
        at_response_free(q);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    at_response_free(q);
    res.sw1 = sw1;
    res.sw2 = sw2;
    res.data = data;
    complete(t, RIL_E_SUCCESS, &res, sizeof(res));
}

static void requestSimOpenChannel(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    const char* aid = data;
    ATResponse* q = NULL;
    char cmd[768], rsp[512];
    char bytes[16];
    int sw1, sw2, channel, n, i;
    int out[512];

    if (!c || !aid) {
        complete(t, RIL_E_INVALID_ARGUMENTS, NULL, 0);
        return;
    }
    if (at_send_command_singleline(c, "AT+CGLA=0,10,\"0070000001\"", "+CGLA:", &q) < 0 ||
        parse_cgla(q, &sw1, &sw2, rsp, sizeof(rsp)) < 0) {
        at_response_free(q);
        out[0] = 0;
        out[1] = 0xff;
        out[2] = 0xff;
        complete(t, RIL_E_GENERIC_FAILURE, out, 3 * sizeof(int));
        return;
    }
    at_response_free(q);
    q = NULL;
    channel = (int)strtol(rsp, NULL, 16);
    if (!(sw1 == 0x90 || sw1 == 0x91) || channel < 1 || channel > 0x13) {
        out[0] = 0;
        out[1] = 0xff;
        out[2] = 0xff;
        complete(t, RIL_E_GENERIC_FAILURE, out, 3 * sizeof(int));
        return;
    }
    /* SELECT AID on the logical channel; CLA carries the channel number. */
    n = (int)strlen(aid) / 2;
    if (n > 16) n = 16;
    {
        unsigned cla =
                (unsigned)channel <= 3 ? (unsigned)channel : (0x40u | (unsigned)(channel - 4));
        int total = 10 + (int)strlen(aid);
        snprintf(cmd, sizeof(cmd), "AT+CGLA=%d,%d,\"%02x%02x%02x%02x%02x%s\"", channel, total,
                 cla & 0xff, 0xa4, 0x04, 0x00, n & 0xff, aid);
    }
    if (at_send_command_singleline(c, cmd, "+CGLA:", &q) < 0 ||
        parse_cgla(q, &sw1, &sw2, rsp, sizeof(rsp)) < 0) {
        at_response_free(q);
        snprintf(bytes, sizeof(bytes), "AT+CCHC=%d", channel);
        at_send_command(c, bytes);
        out[0] = channel;
        out[1] = 0xff;
        out[2] = 0xff;
        complete(t, RIL_E_GENERIC_FAILURE, out, 3 * sizeof(int));
        return;
    }
    at_response_free(q);
    if (!(sw1 == 0x90 || sw1 == 0x91)) {
        snprintf(bytes, sizeof(bytes), "AT+CCHC=%d", channel);
        at_send_command(c, bytes);
        out[0] = channel;
        out[1] = sw1;
        out[2] = sw2;
        complete(t,
                 (sw1 == 0x6a && sw2 == 0x82) || (sw1 == 0x69 && (sw2 == 0x85 || sw2 == 0x99))
                         ? RIL_E_ILLEGAL_SIM_OR_ME
                         : ((sw1 == 0x6a && sw2 == 0x84) || (sw1 == 0x68 && sw2 == 0x81)
                                    ? RIL_E_MISSING_RESOURCE
                                    : RIL_E_GENERIC_FAILURE),
                 out, 3 * sizeof(int));
        return;
    }
    out[0] = channel;
    {
        int m = 1;
        int dlen = (int)strlen(rsp);
        for (i = 0; i + 1 < dlen && m < 500; i += 2) {
            int a = hexval(rsp[i]), b = hexval(rsp[i + 1]);
            if (a < 0 || b < 0) break;
            out[m++] = (a << 4) | b;
        }
        out[m++] = sw1;
        out[m++] = sw2;
        complete(t, RIL_E_SUCCESS, out, m * sizeof(int));
    }
}

static void requestSimCloseChannel(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    int channel = data ? *(int*)data : 0;
    char cmd[32];
    if (!c) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    snprintf(cmd, sizeof(cmd), "AT+CCHC=%d", channel);
    if (at_send_command(c, cmd) < 0) {
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    complete(t, RIL_E_SUCCESS, NULL, 0);
}

static void requestSimAuthentication(RIL_Token t, void* data) {
    ATChannel* c = req_channel(t, s_sock);
    const RIL_SimAuthentication* a = data;
    ATResponse* q = NULL;
    char cmd[768], rsp[512];
    char hexdata[256];
    unsigned char raw[128];
    char* b64 = NULL;
    int sw1 = 0, sw2 = 0;
    int session = 0;
    int opened = 0;
    int n, i;
    struct sim_io_response res;

    memset(&res, 0, sizeof(res));
    if (!c || !a || !a->authData) {
        complete(t, RIL_E_INVALID_ARGUMENTS, NULL, 0);
        return;
    }
    if (a->aid && a->aid[0]) {
        session = 0;
    } else {
        int ch = 0;
        snprintf(cmd, sizeof(cmd), "AT+CCHO=\"%s\"", a->aid ? a->aid : "");
        if (at_send_command_singleline(c, cmd, "", &q) < 0 || !q || at_response_count(q) <= 0) {
            at_response_free(q);
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        ch = atoi(at_response_line(q, 0));
        at_response_free(q);
        q = NULL;
        if (ch < 1 || ch > 0x13) {
            complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            return;
        }
        session = ch;
        opened = 1;
    }
    /* Base64 challenge -> bytes -> lowercase hex. */
    n = b64_dec(a->authData, raw, sizeof(raw));
    hex_encode_lower(raw, n, hexdata);
    snprintf(cmd, sizeof(cmd), "AT+CGLA=%d,%d,\"a0880000%s0C\"", session, 10 + (int)strlen(hexdata),
             hexdata);
    if (at_send_command_singleline(c, cmd, "+CGLA:", &q) < 0 ||
        parse_cgla(q, &sw1, &sw2, rsp, sizeof(rsp)) < 0) {
        at_response_free(q);
        q = NULL;
        if (opened) {
            snprintf(cmd, sizeof(cmd), "AT+CCHC=%d", session);
            at_send_command(c, cmd);
        }
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    at_response_free(q);
    q = NULL;
    if (strlen(rsp) > 0) {
        int rn = hex_decode(rsp, raw, sizeof(raw));
        b64 = b64_enc(raw, rn);
    }
    res.sw1 = sw1;
    res.sw2 = sw2;
    res.data = b64; /* NULL when the modem returned no payload */
    if (opened) {
        snprintf(cmd, sizeof(cmd), "AT+CCHC=%d", session);
        at_send_command(c, cmd);
    }
    complete(t, RIL_E_SUCCESS, &res, sizeof(res));
    free(b64);
    (void)i;
}

static void requestSimIo(RIL_Token t, void* data, size_t datalen) {
    ATChannel* c = req_channel(t, s_sock);
    const RIL_SIM_IO_v6* io = data;
    char cmd[256];
    ATResponse* p = NULL;
    struct {
        int sw1;
        int sw2;
        char* data;
    } res;
    char payload[256] = "";

    if (!c || !io || datalen < sizeof(*io)) {
        complete(t, RIL_E_INVALID_ARGUMENTS, NULL, 0);
        return;
    }
    /* The MF prefix "3F00" is stripped from the path and passed as the MTK
     * extension argument. */
    {
        const char* path = io->path ? io->path : "";
        if (!strncasecmp(path, "3F00", 4)) path += 4;
        if (io->data && io->data[0] && path[0])
            snprintf(cmd, sizeof(cmd), "AT+CRSM=%d,%d,%d,%d,%d,\"%s\",\"%s\"", io->command,
                     io->fileid, io->p1, io->p2, io->p3, io->data, path);
        else if (io->data && io->data[0])
            snprintf(cmd, sizeof(cmd), "AT+CRSM=%d,%d,%d,%d,%d,\"%s\"", io->command, io->fileid,
                     io->p1, io->p2, io->p3, io->data);
        else if (path[0])
            snprintf(cmd, sizeof(cmd), "AT+CRSM=%d,%d,%d,%d,%d,,\"%s\"", io->command, io->fileid,
                     io->p1, io->p2, io->p3, path);
        else
            snprintf(cmd, sizeof(cmd), "AT+CRSM=%d,%d,%d,%d,%d", io->command, io->fileid, io->p1,
                     io->p2, io->p3);
    }
    if (at_send_command_singleline(c, cmd, "+CRSM:", &p) < 0) {
        at_response_free(p);
        complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
        return;
    }
    {
        char buf[512];
        char* q;
        snprintf(buf, sizeof(buf), "%s", at_response_line(p, 0));
        q = buf;
        if (at_tok_start(&q) == 0) {
            int s1 = 0, s2 = 0;
            res.sw1 = 0;
            res.sw2 = 0;
            at_tok_nextint(&q, &s1);
            at_tok_nextint(&q, &s2);
            res.sw1 = s1;
            res.sw2 = s2;
            if (at_tok_hasmore(&q)) {
                char* d = NULL;
                if (at_tok_nextstr(&q, &d) == 0 && d) snprintf(payload, sizeof(payload), "%s", d);
            }
        }
    }
    if (io->p3 > 0 && strlen(payload) > (size_t)io->p3 * 2) payload[io->p3 * 2] = 0;
    at_response_free(p);
    res.data = payload;
    complete(t, RIL_E_SUCCESS, &res, sizeof(res));
}

/* ------------------------------------------------------------------ */
/* dispatch                                                           */

static void onRequest(int request, void* data, size_t datalen, RIL_Token t,
                      RIL_SOCKET_ID socket_id) {
    LOGI("onRequest: %d (socket %d)", request, socket_id);
    pthread_mutex_lock(&s_requestLock);
    s_sock = socket_id;

    /* Radio-state gate: requests other than the allowed set answer
     * RIL_E_RADIO_NOT_AVAILABLE while the radio is off (SPEC.md §6). */
    if (s_slot[socket_id].radioState != RADIO_STATE_ON && request != RIL_REQUEST_RADIO_POWER &&
        request != RIL_REQUEST_RESET_RADIO && request != RIL_REQUEST_GET_SIM_STATUS &&
        request != RIL_REQUEST_ENTER_SIM_PIN && request != RIL_REQUEST_MODEM_POWEROFF &&
        request != RIL_REQUEST_MODEM_POWERON && request != RIL_REQUEST_SIM_IO) {
        pthread_mutex_unlock(&s_requestLock);
        complete(t, RIL_E_RADIO_NOT_AVAILABLE, NULL, 0);
        return;
    }

    switch (request) {
        case RIL_REQUEST_RADIO_POWER:
            requestRadioPower(request, data, datalen, t);
            break;
        case RIL_REQUEST_MODEM_POWEROFF:
            requestModemPowerOff(t);
            break;
        case RIL_REQUEST_MODEM_POWERON:
            requestModemPowerOn(t);
            break;
        case RIL_REQUEST_RESET_RADIO:
            requestResetRadio(t);
            break;
        case RIL_REQUEST_GET_SIM_STATUS:
            requestGetSimStatus(t);
            break;
        case RIL_REQUEST_ENTER_SIM_PIN:
            requestSimSecurity(t, data, datalen, 0);
            break;
        case RIL_REQUEST_ENTER_SIM_PUK:
            requestSimSecurity(t, data, datalen, 2);
            break;
        case RIL_REQUEST_ENTER_SIM_PIN2:
            requestSimSecurity(t, data, datalen, 1);
            break;
        case RIL_REQUEST_ENTER_SIM_PUK2:
            requestSimSecurity(t, data, datalen, 3);
            break;
        case RIL_REQUEST_CHANGE_SIM_PIN:
            requestSimSecurity(t, data, datalen, 4);
            break;
        case RIL_REQUEST_CHANGE_SIM_PIN2:
            requestSimSecurity(t, data, datalen, 5);
            break;
        case RIL_REQUEST_ENTER_NETWORK_DEPERSONALIZATION:
            requestEnterNetworkDepersonalization(t, data, datalen);
            break;
        case RIL_REQUEST_QUERY_FACILITY_LOCK:
            requestFacilityLock(t, data, datalen, 0);
            break;
        case RIL_REQUEST_SET_FACILITY_LOCK:
            requestFacilityLock(t, data, datalen, 1);
            break;
        case RIL_REQUEST_CHANGE_BARRING_PASSWORD:
            requestChangeBarringPassword(t, data, datalen);
            break;
        case RIL_REQUEST_GET_IMSI:
            requestGetImsi(t);
            break;
        case RIL_REQUEST_GET_IMEI:
            requestGetImei(t);
            break;
        case RIL_REQUEST_GET_IMEISV:
            requestGetImeisv(t);
            break;
        case RIL_REQUEST_BASEBAND_VERSION:
            requestBasebandVersion(t);
            break;
        case RIL_REQUEST_GET_RADIO_CAPABILITY:
            requestGetRadioCapability(t);
            break;
        case RIL_REQUEST_REPORT_STK_SERVICE_IS_RUNNING:
            requestReportStkServiceIsRunning(t);
            break;
        case RIL_REQUEST_STK_SEND_ENVELOPE_COMMAND:
            requestStkSendEnvelope(t, data, 0);
            break;
        case RIL_REQUEST_STK_SEND_TERMINAL_RESPONSE:
            requestStkSendEnvelope(t, data, 1);
            break;
        case RIL_REQUEST_STK_HANDLE_CALL_SETUP_REQUESTED_FROM_SIM:
            requestStkCallSetup(t, data);
            break;
        case RIL_REQUEST_STK_SEND_ENVELOPE_WITH_STATUS:
            requestStkSendEnvelopeWithStatus(t, data);
            break;
        case RIL_REQUEST_SIGNAL_STRENGTH:
            requestSignalStrength(t);
            break;
        case RIL_REQUEST_VOICE_REGISTRATION_STATE:
            requestRegistrationState(t, 0);
            break;
        case RIL_REQUEST_DATA_REGISTRATION_STATE:
            requestRegistrationState(t, 1);
            break;
        case RIL_REQUEST_OPERATOR:
            requestOperator(t);
            break;
        case RIL_REQUEST_QUERY_NETWORK_SELECTION_MODE:
            requestQueryNetworkSelectionMode(t);
            break;
        case RIL_REQUEST_SET_NETWORK_SELECTION_AUTOMATIC:
            requestSetNetworkSelectionAutomatic(t);
            break;
        case RIL_REQUEST_SET_NETWORK_SELECTION_MANUAL:
            requestSetNetworkSelectionManual(t, data);
            break;
        case RIL_REQUEST_QUERY_AVAILABLE_NETWORKS:
            requestQueryAvailableNetworks(t);
            break;
        case RIL_REQUEST_SET_BAND_MODE:
            requestSetBandMode(t, data, datalen);
            break;
        case RIL_REQUEST_QUERY_AVAILABLE_BAND_MODE:
            requestQueryAvailableBandMode(t);
            break;
        case RIL_REQUEST_GET_PREFERRED_NETWORK_TYPE:
            requestGetPreferredNetworkType(t);
            break;
        case RIL_REQUEST_SET_PREFERRED_NETWORK_TYPE:
            requestSetPreferredNetworkType(t, data);
            break;
        case RIL_REQUEST_SET_LOCATION_UPDATES:
            requestSetLocationUpdates(t, data);
            break;
        case RIL_REQUEST_VOICE_RADIO_TECH:
            requestVoiceRadioTech(t);
            break;
        case RIL_REQUEST_SET_UNSOL_CELL_INFO_LIST_RATE:
            requestSetCellInfoListRate(t, data);
            break;
        case RIL_REQUEST_GET_NEIGHBORING_CELL_IDS:
            requestGetNeighboringCellIds(t);
            break;
        case RIL_REQUEST_GET_CURRENT_CALLS:
            requestGetCurrentCalls(t);
            break;
        case RIL_REQUEST_DIAL:
            requestDial(t, data);
            break;
        case RIL_REQUEST_ANSWER:
            requestAnswer(t);
            break;
        case RIL_REQUEST_HANGUP:
            requestHangup(t, data, 0);
            break;
        case RIL_REQUEST_HANGUP_WAITING_OR_BACKGROUND:
            if (req_channel(t, s_sock) &&
                at_send_command(req_channel(t, s_sock), "AT+CHLD=0") >= 0)
                complete(t, RIL_E_SUCCESS, NULL, 0);
            else
                complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            break;
        case RIL_REQUEST_HANGUP_FOREGROUND_RESUME_BACKGROUND:
            if (req_channel(t, s_sock) &&
                at_send_command(req_channel(t, s_sock), "AT+CHLD=1") >= 0)
                complete(t, RIL_E_SUCCESS, NULL, 0);
            else
                complete(t, RIL_E_GENERIC_FAILURE, NULL, 0);
            break;
        case RIL_REQUEST_DTMF:
            requestDtmf(t, data);
            break;
        case RIL_REQUEST_SWITCH_WAITING_OR_HOLDING_AND_ACTIVE:
            requestSwitchWaitingAndActive(t);
            break;
        case RIL_REQUEST_CONFERENCE:
            requestConference(t);
            break;
        case RIL_REQUEST_UDUB:
            requestUdub(t);
            break;
        case RIL_REQUEST_LAST_CALL_FAIL_CAUSE:
            requestLastCallFailCause(t);
            break;
        case RIL_REQUEST_DTMF_START:
        case RIL_REQUEST_DTMF_STOP:
            complete(t, RIL_E_CANCELLED, NULL, 0);
            break;
        case RIL_REQUEST_SEPARATE_CONNECTION:
            requestSeparateConnection(t, data);
            break;
        case RIL_REQUEST_SET_MUTE:
            requestSetMute(t, data);
            break;
        case RIL_REQUEST_GET_MUTE:
            requestGetMute(t);
            break;
        case RIL_REQUEST_EXPLICIT_CALL_TRANSFER:
            requestExplicitCallTransfer(t);
            break;
        case RIL_REQUEST_SET_SUPP_SVC_NOTIFICATION:
            requestSetSuppSvcNotification(t, data);
            break;
        case RIL_REQUEST_SET_TTY_MODE:
            requestSetTtyMode(t, data);
            break;
        case RIL_REQUEST_SCREEN_STATE:
            requestScreenState(t, data);
            break;
        case RIL_REQUEST_SEND_SMS:
            requestSendSms(t, data, datalen, request);
            break;
        case RIL_REQUEST_SEND_SMS_EXPECT_MORE:
            requestSendSms(t, data, datalen, request);
            break;
        case RIL_REQUEST_SMS_ACKNOWLEDGE:
            requestSmsAcknowledge(t, data);
            break;
        case RIL_REQUEST_WRITE_SMS_TO_SIM:
            requestWriteSmsToSim(t, data);
            break;
        case RIL_REQUEST_DELETE_SMS_ON_SIM:
            requestDeleteSmsOnSim(t, data);
            break;
        case RIL_REQUEST_GET_SMSC_ADDRESS:
            requestGetSmscAddress(t);
            break;
        case RIL_REQUEST_SET_SMSC_ADDRESS:
            requestSetSmscAddress(t, data);
            break;
        case RIL_REQUEST_REPORT_SMS_MEMORY_STATUS:
            requestReportSmsMemoryStatus(t, data);
            break;
        case RIL_REQUEST_GSM_SMS_BROADCAST_ACTIVATION:
            requestGsmSmsBroadcastActivation(t, data);
            break;
        case RIL_REQUEST_GSM_SET_BROADCAST_SMS_CONFIG:
            requestGsmSetBroadcastConfig(t);
            break;
        case RIL_REQUEST_IMS_REGISTRATION_STATE:
            requestImsRegistrationState(t);
            break;
        case RIL_REQUEST_SETUP_DATA_CALL:
            requestSetupDataCall(t, data);
            break;
        case RIL_REQUEST_LAST_DATA_CALL_FAIL_CAUSE:
            requestLastDataCallFailCause(t);
            break;
        case RIL_REQUEST_ALLOW_DATA:
            requestAllowData(t, data);
            break;
        case RIL_REQUEST_SET_INITIAL_ATTACH_APN:
            requestSetInitialAttachApn(t, data);
            break;
        case RIL_REQUEST_DEACTIVATE_DATA_CALL:
            requestDeactivateDataCall(t, data);
            break;
        case RIL_REQUEST_DATA_CALL_LIST:
            requestDataCallList(t);
            break;
        case RIL_REQUEST_SIM_IO:
            requestSimIo(t, data, datalen);
            break;
        case RIL_REQUEST_GET_CELL_INFO_LIST:
            requestGetCellInfoList(t);
            break;
        case RIL_REQUEST_SET_RADIO_CAPABILITY:
            requestSetRadioCapability(t, data);
            break;
        case RIL_REQUEST_SIM_TRANSMIT_APDU_BASIC:
            requestSimTransmitApdu(t, data, 0);
            break;
        case RIL_REQUEST_SIM_OPEN_CHANNEL:
            requestSimOpenChannel(t, data);
            break;
        case RIL_REQUEST_SIM_CLOSE_CHANNEL:
            requestSimCloseChannel(t, data);
            break;
        case RIL_REQUEST_SIM_TRANSMIT_APDU_CHANNEL:
            requestSimTransmitApdu(t, data, 1);
            break;
        case RIL_REQUEST_SIM_AUTHENTICATION:
            requestSimAuthentication(t, data);
            break;
        case RIL_REQUEST_QUERY_CLIP:
            requestQueryClip(t);
            break;
        case RIL_REQUEST_ACKNOWLEDGE_INCOMING_GSM_SMS_WITH_PDU:
            requestAckSmsWithPdu(t, data);
            break;
        case RIL_REQUEST_SEND_USSD:
            requestSendUssd(t, data);
            break;
        case RIL_REQUEST_CANCEL_USSD:
            requestCancelUssd(t);
            break;
        case RIL_REQUEST_GET_CLIR:
            requestClir(t, data, datalen);
            break;
        case RIL_REQUEST_SET_CLIR:
            requestClir(t, data, datalen);
            break;
        case RIL_REQUEST_QUERY_CALL_FORWARD_STATUS:
            requestSetCallForward(t, data, 0);
            break;
        case RIL_REQUEST_SET_CALL_FORWARD:
            requestSetCallForward(t, data, 1);
            break;
        case RIL_REQUEST_QUERY_CALL_WAITING:
            requestCallWaiting(t, data, datalen);
            break;
        case RIL_REQUEST_SET_CALL_WAITING:
            requestCallWaiting(t, data, datalen);
            break;
        default:
            LOGI("unsupported request %d", request);
            complete(t, RIL_E_REQUEST_NOT_SUPPORTED, NULL, 0);
            break;
    }
    pthread_mutex_unlock(&s_requestLock);
    (void)socket_id;
}

static RIL_RadioState onStateRequest(RIL_SOCKET_ID socket_id) {
    return s_slot[socket_id].radioState;
}

/* Every request this RIL answers; everything else is NOT_SUPPORTED. */
static const int s_supported[] = {
        RIL_REQUEST_RADIO_POWER,
        RIL_REQUEST_MODEM_POWEROFF,
        RIL_REQUEST_MODEM_POWERON,
        RIL_REQUEST_RESET_RADIO,
        RIL_REQUEST_GET_SIM_STATUS,
        RIL_REQUEST_ENTER_SIM_PIN,
        RIL_REQUEST_ENTER_SIM_PUK,
        RIL_REQUEST_ENTER_SIM_PIN2,
        RIL_REQUEST_ENTER_SIM_PUK2,
        RIL_REQUEST_CHANGE_SIM_PIN,
        RIL_REQUEST_CHANGE_SIM_PIN2,
        RIL_REQUEST_ENTER_NETWORK_DEPERSONALIZATION,
        RIL_REQUEST_QUERY_FACILITY_LOCK,
        RIL_REQUEST_SET_FACILITY_LOCK,
        RIL_REQUEST_CHANGE_BARRING_PASSWORD,
        RIL_REQUEST_GET_IMSI,
        RIL_REQUEST_GET_IMEI,
        RIL_REQUEST_GET_IMEISV,
        RIL_REQUEST_BASEBAND_VERSION,
        RIL_REQUEST_GET_RADIO_CAPABILITY,
        RIL_REQUEST_REPORT_STK_SERVICE_IS_RUNNING,
        RIL_REQUEST_STK_SEND_ENVELOPE_COMMAND,
        RIL_REQUEST_STK_SEND_TERMINAL_RESPONSE,
        RIL_REQUEST_STK_HANDLE_CALL_SETUP_REQUESTED_FROM_SIM,
        RIL_REQUEST_STK_SEND_ENVELOPE_WITH_STATUS,
        RIL_REQUEST_SIGNAL_STRENGTH,
        RIL_REQUEST_VOICE_REGISTRATION_STATE,
        RIL_REQUEST_DATA_REGISTRATION_STATE,
        RIL_REQUEST_OPERATOR,
        RIL_REQUEST_QUERY_NETWORK_SELECTION_MODE,
        RIL_REQUEST_SET_NETWORK_SELECTION_AUTOMATIC,
        RIL_REQUEST_SET_NETWORK_SELECTION_MANUAL,
        RIL_REQUEST_QUERY_AVAILABLE_NETWORKS,
        RIL_REQUEST_SET_BAND_MODE,
        RIL_REQUEST_QUERY_AVAILABLE_BAND_MODE,
        RIL_REQUEST_GET_PREFERRED_NETWORK_TYPE,
        RIL_REQUEST_SET_PREFERRED_NETWORK_TYPE,
        RIL_REQUEST_SET_LOCATION_UPDATES,
        RIL_REQUEST_VOICE_RADIO_TECH,
        RIL_REQUEST_SET_UNSOL_CELL_INFO_LIST_RATE,
        RIL_REQUEST_GET_NEIGHBORING_CELL_IDS,
        RIL_REQUEST_GET_CURRENT_CALLS,
        RIL_REQUEST_DIAL,
        RIL_REQUEST_ANSWER,
        RIL_REQUEST_HANGUP,
        RIL_REQUEST_HANGUP_WAITING_OR_BACKGROUND,
        RIL_REQUEST_HANGUP_FOREGROUND_RESUME_BACKGROUND,
        RIL_REQUEST_DTMF,
        RIL_REQUEST_SWITCH_WAITING_OR_HOLDING_AND_ACTIVE,
        RIL_REQUEST_SWITCH_HOLDING_AND_ACTIVE,
        RIL_REQUEST_CONFERENCE,
        RIL_REQUEST_UDUB,
        RIL_REQUEST_LAST_CALL_FAIL_CAUSE,
        RIL_REQUEST_DTMF_START,
        RIL_REQUEST_DTMF_STOP,
        RIL_REQUEST_SEPARATE_CONNECTION,
        RIL_REQUEST_SET_MUTE,
        RIL_REQUEST_GET_MUTE,
        RIL_REQUEST_EXPLICIT_CALL_TRANSFER,
        RIL_REQUEST_SET_SUPP_SVC_NOTIFICATION,
        RIL_REQUEST_SET_TTY_MODE,
        RIL_REQUEST_SCREEN_STATE,
        RIL_REQUEST_SEND_SMS,
        RIL_REQUEST_SEND_SMS_EXPECT_MORE,
        RIL_REQUEST_SMS_ACKNOWLEDGE,
        RIL_REQUEST_WRITE_SMS_TO_SIM,
        RIL_REQUEST_DELETE_SMS_ON_SIM,
        RIL_REQUEST_GET_SMSC_ADDRESS,
        RIL_REQUEST_SET_SMSC_ADDRESS,
        RIL_REQUEST_REPORT_SMS_MEMORY_STATUS,
        RIL_REQUEST_GSM_SMS_BROADCAST_ACTIVATION,
        RIL_REQUEST_SETUP_DATA_CALL,
        RIL_REQUEST_DEACTIVATE_DATA_CALL,
        RIL_REQUEST_DATA_CALL_LIST,
        RIL_REQUEST_LAST_DATA_CALL_FAIL_CAUSE,
        RIL_REQUEST_ALLOW_DATA,
        RIL_REQUEST_SET_INITIAL_ATTACH_APN,
        RIL_REQUEST_SIM_IO,
        RIL_REQUEST_QUERY_CLIP,
        RIL_REQUEST_SIM_TRANSMIT_APDU_BASIC,
        RIL_REQUEST_SIM_OPEN_CHANNEL,
        RIL_REQUEST_SIM_CLOSE_CHANNEL,
        RIL_REQUEST_SIM_TRANSMIT_APDU_CHANNEL,
        RIL_REQUEST_SIM_AUTHENTICATION,
        RIL_REQUEST_GET_CELL_INFO_LIST,
        RIL_REQUEST_SET_RADIO_CAPABILITY,
        RIL_REQUEST_ACKNOWLEDGE_INCOMING_GSM_SMS_WITH_PDU,
        RIL_REQUEST_SEND_USSD,
        RIL_REQUEST_CANCEL_USSD,
        RIL_REQUEST_GET_CLIR,
        RIL_REQUEST_SET_CLIR,
        RIL_REQUEST_QUERY_CALL_FORWARD_STATUS,
        RIL_REQUEST_SET_CALL_FORWARD,
        RIL_REQUEST_QUERY_CALL_WAITING,
        RIL_REQUEST_SET_CALL_WAITING,
};

static int supports(int requestCode) {
    unsigned i;
    for (i = 0; i < sizeof(s_supported) / sizeof(s_supported[0]); i++)
        if (s_supported[i] == requestCode) return 1;
    return 0;
}

static void onCancel(RIL_Token t) {
    (void)t;
}

static const char* getVersion(void) {
    return "mtk-ril 0.1";
}

/* Hook kept for ABI symmetry with the stock RIL's exports. */
int RIL_MultiSocketInRild = 1;

/* ------------------------------------------------------------------ */
/* entry points                                                       */

const struct RIL_RadioFunctionsSocket* RIL_InitSocket(const struct RIL_EnvSocket* env, int argc,
                                                      char** argv) {
    static struct RIL_RadioFunctionsSocket funcs;
    pthread_t th;
    pthread_attr_t attr;
    int i;

    s_env = env;
    ril_config_load(&s_config);
    for (i = 0; i < MAXCHAN; i++) s_chan[i] = NULL;
    for (i = 0; i < RIL_SOCKET_NUM; i++) s_slot[i].radioState = RADIO_STATE_UNAVAILABLE;

    LOGI("RIL_InitSocket argc=%d", argc);
    for (i = 0; i < argc; i++) LOGI("  argv[%d] = %s", i, argv[i] ? argv[i] : "(null)");

    funcs.version = RIL_VERSION;
    funcs.onRequest = onRequest;
    funcs.onStateRequest = onStateRequest;
    funcs.supports = supports;
    funcs.onCancel = onCancel;
    funcs.getVersion = getVersion;

    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_create(&th, &attr, startup_thread, NULL);
    pthread_attr_destroy(&attr);
    return &funcs;
}

/* rild falls back to RIL_Init when RIL_InitSocket is missing; provide it too
 * so the same library works with a plain reference-ril style rild. */
const void* RIL_Init(const void* env, int argc, char** argv) {
    /* The RIL_Env and RIL_EnvSocket layouts differ only by the socket id in
     * OnUnsolicitedResponse, which this RIL always passes, so the same code
     * is used; a rild that calls RIL_Init only exists for the single-socket
     * case and is not what this device ships. */
    return RIL_InitSocket((const struct RIL_EnvSocket*)env, argc, argv);
}

/*
 * No RIL_SAP_Init on purpose.  rild (vendor/mediatek/ril/rild/rild.c:279-320)
 * looks the symbol up and, if dlsym finds it, calls RIL_register_socket() with
 * whatever it returns; a symbol that exists but returns NULL still reaches
 * libril with a NULL function table.  Leaving it out makes the dlsym fail, and
 * rild only logs "RIL_SAP_Init not defined or exported" - Bluetooth SAP stays
 * off, which is what we want.
 */

/*
 * libril.so imports getIaCache from the vendor RIL, so the library must export
 * it.  It joins the two initial-attach APN cache properties with a comma, or
 * returns the empty string when the first one is unset (SPEC.md §11).
 */
void getIaCache(char* cache) {
    char ia[PROPERTY_VALUE_MAX];
    char apn[PROPERTY_VALUE_MAX];

    property_get(RIL_PROP_IA, ia, "");
    property_get(RIL_PROP_IA_APN, apn, "");
    if (ia[0])
        snprintf(cache, PROPERTY_VALUE_MAX * 2, "%s,%s", ia, apn);
    else
        cache[0] = '\0';
}

/* ------------------------------------------------------------------ */
/* hooks the daemon side calls                                        */
/* ------------------------------------------------------------------ */

/* librilmtk (the phone's libril.so) looks these two up with dlsym and calls
 * them during start-up; the blob keeps the card and SMS commands there rather
 * than in its own start-up lists, which is why the phone trace shows
 * AT+CSMS=1 / AT+CNMI / AT+CPMS / AT+ICCID? after the list on pttycmd3
 * (NOTES-phone.md section 4).  Both are silent no-ops before the channels are
 * up, exactly as the blob's at_send_command_* would be. */

/* onSmsReady 0x2e589: r0 points at the socket id.  The blob logs
 * "On Sms Ready rid: %d", sends unsolicited 0xbbe (3006, MTK's SMS-ready
 * indication) to that socket and then asks the modem for message service 1,
 * new-message indications and SM storage, on the notification channel of that
 * socket (getChannelCtxbyProxy 0x14068; the emulated run shows pttynoti and
 * ptty2noti).  The phone trace has the same three commands on pttycmd3, so the
 * channel comes from the caller's thread context there; this library has no
 * way to see that (NOTES-phone.md section 4). */
void onSmsReady(void* arg) {
    int rid = arg ? *(int*)arg : 0;
    RIL_SOCKET_ID sock = (rid == 1) ? RIL_SOCKET_2 : RIL_SOCKET_1;
    ATChannel* c;

    LOGI("On Sms Ready rid: %d", rid);
    unsol(3006, NULL, 0, sock);
    c = chan_sel(sock, RIL_URC);
    if (!c) return;
    at_send_command_singleline(c, "AT+CSMS=1", "+CSMS:", NULL);
    at_send_command(c, "AT+CNMI=1,2,2,1,1");
    at_send_command(c, "AT+CPMS=\"SM\", \"SM\", \"SM\"");
}

/* bootupGetIccid 0x32699: r0 is the socket id.  AT+ICCID? with the "+ICCID:"
 * prefix on the module's default channel (getDefaultChannelCtx, the
 * notification channel: pttynoti / ptty2noti in the emulated run).  The blob
 * stores the answer in ril.iccid.sim1/sim2 through
 * upadteSystemPropertyByCurrentModeGemini; this library reads the answer and
 * drops it, because that property is the card's identity data and copying it
 * around is not something an open replacement does (NOTES-phone.md section 4).
 */
void bootupGetIccid(int rid) {
    RIL_SOCKET_ID sock = (rid == 1) ? RIL_SOCKET_2 : RIL_SOCKET_1;
    ATResponse* p = NULL;
    ATChannel* c = chan_sel(sock, RIL_URC);

    if (!c) return;
    if (at_send_command_singleline(c, "AT+ICCID?", "+ICCID:", &p) < 0) {
        at_response_free(p);
        return;
    }
    if (at_response_count(p) >= 1) {
        char buf[64];
        char* q;
        char* iccid = NULL;
        snprintf(buf, sizeof(buf), "%s", at_response_line(p, 0));
        q = buf;
        if (at_tok_start(&q) == 0 && at_tok_nextstr(&q, &iccid) == 0 && iccid)
            LOGI("bootupGetIccid[%d]: iccid read", rid);
    }
    at_response_free(p);
}

