// SPDX-License-Identifier: Apache-2.0
/*
 * Stand-in for rild: it creates the listening sockets init makes for rild,
 * loads librilmtk and registers the library under test through RIL_InitSocket,
 * then plays the framework over the "rild" socket with request parcels.  The
 * fake modem runs on the multiplexer ptys owned by rilshim.so, and the
 * properties the modem daemons publish come from the device property table.
 *
 *   rild6 <lib.so> <at-script> <cases> <out.txt> <sockdir>
 */
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <pty.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "ril_config.h"
#include "ril_defaults.h"
#include "ril_framework.h"
#include "ril_stock_generated.h"

extern int backtrace(void** buffer, int size);

typedef void* RIL_Token;
typedef int RIL_Errno;
typedef int RIL_SOCKET_ID;
typedef int RILChannelId;
typedef void (*RIL_TimedCallback)(void* param);

struct RIL_EnvSocket {
    void (*OnRequestComplete)(RIL_Token t, RIL_Errno e, void* response, size_t responselen);
    void (*OnUnsolicitedResponse)(int unsolResponse, const void* data, size_t datalen,
                                  RIL_SOCKET_ID socket_id);
    void (*RequestTimedCallback)(RIL_TimedCallback callback, void* param,
                                 const struct timeval* relativeTime);
    void (*RequestProxyTimedCallback)(RIL_TimedCallback callback, void* param,
                                      const struct timeval* relativeTime, int proxyId);
    RILChannelId (*QueryMyChannelId)(RIL_Token t);
    int (*QueryMyProxyIdByThread)(void);
};

struct RIL_RadioFunctionsSocket {
    int version;
    void (*onRequest)(int request, void* data, size_t datalen, RIL_Token t,
                      RIL_SOCKET_ID socket_id);
    int (*onStateRequest)(RIL_SOCKET_ID socket_id);
    int (*supports)(int requestCode);
    void (*onCancel)(RIL_Token t);
    const char* (*getVersion)(void);
};

/* ------------------------------------------------------------------ */
/* channels: the multiplexer nodes read from the phone's stock RIL     */
#define X(idx, path, name) name,
static const char* CHAN_NAMES[] = {RIL_STOCK_CHANNELS(X)};
#undef X
#define X(idx, path, name) path,
static const char* CHAN_PATHS[] = {RIL_STOCK_CHANNELS(X)};
#undef X
#define MAX_CHAN RIL_STOCK_CHANNEL_COUNT
_Static_assert(RIL_DEFAULT_CHANNEL_COUNT <= MAX_CHAN, "not enough stock channels");

static struct ril_config gCfg;
static int gNchan;
static int gMaster[MAX_CHAN];
static int gSlave[MAX_CHAN];
static FILE* gOut;
static pthread_mutex_t gOutLock = PTHREAD_MUTEX_INITIALIZER;
static struct timespec gStart;

static double now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (t.tv_sec - gStart.tv_sec) * 1000.0 + (t.tv_nsec - gStart.tv_nsec) / 1e6;
}

static void emit(const char* fmt, ...) {
    va_list ap;
    pthread_mutex_lock(&gOutLock);
    fprintf(gOut, "%8.1f  ", now_ms());
    va_start(ap, fmt);
    vfprintf(gOut, fmt, ap);
    va_end(ap);
    fputc('\n', gOut);
    fflush(gOut);
    pthread_mutex_unlock(&gOutLock);
}

static void hexdump(char* dst, const unsigned char* p, size_t n, size_t cap) {
    size_t i;
    dst[0] = 0;
    if (!p) {
        strcpy(dst, "(null)");
        return;
    }
    for (i = 0; i < n && i * 2 + 2 < cap; i++) sprintf(dst + 2 * i, "%02x", p[i]);
}

/* ------------------------------------------------------------------ */
/* the sockets init created for rild, handed over in the environment    */
static int mksock(const char* name, const char* dir) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un sa;
    char path[128], env[64], val[16];
    if (fd < 0) {
        perror("socket");
        return -1;
    }
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    snprintf(path, sizeof(path), "%s/%s.sock", dir, name);
    snprintf(sa.sun_path, sizeof(sa.sun_path), "%s", path);
    unlink(path);
    if (bind(fd, (struct sockaddr*)&sa, sizeof(sa)) < 0) {
        perror(path);
        close(fd);
        return -1;
    }
    if (listen(fd, 8) < 0) {
        perror("listen");
        close(fd);
        return -1;
    }
    snprintf(env, sizeof(env), "ANDROID_SOCKET_%s", name);
    snprintf(val, sizeof(val), "%d", fd);
    setenv(env, val, 1);
    return fd;
}

/* ------------------------------------------------------------------ */
/* fake modem                                                          */
#define MAXRULE 128
struct rule {
    char chan[32];
    char prefix[128];
    char* reply[MAXRULE];
    int nreply;
    char* urc[MAXRULE];
    int nurc;
};
static struct rule gRule[MAXRULE];
static int gRuleN;
static int gWaitPdu[MAX_CHAN];
static int gPduRule[MAX_CHAN];
struct bootline {
    char chan[32];
    char text[128];
};
static struct bootline gBoot[16];
static int gBootN;
#define URC_CHAN CHAN_NAMES[0]

static int match_rule(const char* chan, const char* line) {
    int i;
    for (i = 0; i < gRuleN; i++) {
        struct rule* r = &gRule[i];
        if (strcmp(r->chan, "*") && strcmp(r->chan, chan)) continue;
        if (!strcmp(r->prefix, "*")) return i;
        if (!strncmp(line, r->prefix, strlen(r->prefix))) return i;
    }
    return -1;
}

static int chan_fd(const char* name) {
    int i;
    for (i = 0; i < gNchan; i++)
        if (!strcmp(CHAN_NAMES[i], name)) return gMaster[i];
    return -1;
}

static void write_chan(const char* name, const char* text) {
    int fd = chan_fd(name);
    char buf[512];
    if (fd < 0) return;
    if (!strcmp(text, "PROMPT")) {
        if (write(fd, "> ", 2) < 0) return;
        emit("AT   %-10s < (prompt)", name);
        return;
    }
    snprintf(buf, sizeof(buf), "%s\r\n", text);
    if (write(fd, buf, strlen(buf)) < 0) return;
    emit("AT   %-10s < %s", name, text);
}

static void* modem_thread(void* arg) {
    static char line[MAX_CHAN][512];
    static size_t linelen[MAX_CHAN];
    char buf[4096];
    fd_set rfds;
    int maxfd = 0, i;
    (void)arg;
    for (i = 0; i < gNchan; i++)
        if (gMaster[i] > maxfd) maxfd = gMaster[i];
    for (;;) {
        FD_ZERO(&rfds);
        for (i = 0; i < gNchan; i++) FD_SET(gMaster[i], &rfds);
        if (select(maxfd + 1, &rfds, NULL, NULL, NULL) < 0) continue;
        for (i = 0; i < gNchan; i++) {
            ssize_t n;
            if (!FD_ISSET(gMaster[i], &rfds)) continue;
            n = read(gMaster[i], buf, sizeof(buf));
            if (n <= 0) continue;
            for (ssize_t k = 0; k < n; k++) {
                char c = buf[k];
                if (c == '\n' && linelen[i] == 0) continue;
                if (c == '\r' || c == '\n' || c == 0x1a) {
                    int ri;
                    line[i][linelen[i]] = 0;
                    if (linelen[i] > 0) {
                        int j;
                        emit("AT   %-10s > %s", CHAN_NAMES[i], line[i]);
                        if (gWaitPdu[i]) {
                            struct rule* r = &gRule[gPduRule[i]];
                            gWaitPdu[i] = 0;
                            for (j = 0; j < r->nreply; j++)
                                if (strcmp(r->reply[j], "PROMPT"))
                                    write_chan(CHAN_NAMES[i], r->reply[j]);
                            linelen[i] = 0;
                            continue;
                        }
                        ri = match_rule(CHAN_NAMES[i], line[i]);
                        if (ri >= 0) {
                            struct rule* r = &gRule[ri];
                            for (j = 0; j < r->nreply; j++) {
                                if (!strcmp(r->reply[j], "PROMPT")) {
                                    gWaitPdu[i] = 1;
                                    gPduRule[i] = ri;
                                }
                                write_chan(CHAN_NAMES[i], r->reply[j]);
                                if (gWaitPdu[i]) break;
                            }
                            for (j = 0; j < r->nurc; j++) write_chan(URC_CHAN, r->urc[j]);
                        }
                    }
                    linelen[i] = 0;
                    continue;
                }
                if (linelen[i] + 1 < sizeof(line[0])) line[i][linelen[i]++] = c;
            }
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* fixtures: request payloads, shared by both libraries                */

struct callfwd_fix {
    int status, reason, serviceClass, toa;
    const char* number;
    int timeSeconds;
};
static struct callfwd_fix f_cf_query = {0, 1, 1, 129, "+491710760000", 20};
static struct callfwd_fix f_cf_set = {1, 1, 1, 129, "+491710760000", 20};
struct radio_cap_fix {
    int version, session, phase, rat;
    const char* uuid;
    int status;
};
static struct radio_cap_fix f_rc_start = {1, 0, 1, 0, NULL, 0};
static struct radio_cap_fix f_rc_apply = {1, 0, 2, 0, NULL, 0};
static struct radio_cap_fix f_rc_finish = {1, 0, 4, 0, NULL, 0};

struct sim_io {
    int command;
    int fileid;
    const char* path;
    int p1, p2, p3;
    const char* data;
    const char* pin2;
    const char* aid;
};
static struct sim_io f_simio_read_iccid = {192, 0x2FE2, "3F007F20", 0, 0, 10, NULL, NULL, NULL};
static struct sim_io f_simio_read_imsi = {192, 0x6F07, "3F007F20", 0, 0, 9, NULL, NULL, NULL};
static struct sim_io f_simio_read_adn = {192, 0x6F3A, "3F007F10", 1, 4, 15, NULL, NULL, NULL};

struct data_call_v11 {
    int status, suggestedRetryTime, cid, active;
    const char *type, *ifname;
    const char *addresses, *dnses, *gateways, *pcscf;
    int mtu;
};
struct setup_data_call {
    int radioTech;
    const char *profile, *apn, *user, *password;
    const char* roamingProtocol;
    int authType;
    const char* protocol;
    int cid, active;
    const char* ifname;
    const char *addresses, *dnses, *gateways, *pcscf;
};
static struct setup_data_call f_setup_internet = {3, "1", "internet", "",   "",   "IP", 0,   "IP",
                                                  1, 0,   NULL,       NULL, NULL, NULL, NULL};
struct dial {
    const char* address;
    int clir;
    int uusInfoPresent;
};
static struct dial f_dial = {"0601234567", 0, 0};
struct gsm_sms_attrs {
    int ref, seq, max;
    int pdu[20];
    size_t pdu_len;
};
static struct gsm_sms_attrs f_sms = {1, 0, 0, {0}, 0};

static const char* f_sim_pin[] = {"1234", ""};
static const char* f_sim_puk[] = {"12345678", "1234", ""};
static const char* f_sim_pin2[] = {"5678", ""};
static const char* f_sim_puk2[] = {"87654321", "5678", ""};
static const char* f_change_pin[] = {"1234", "4321", ""};
static const char* f_change_pin2[] = {"5678", "8765", ""};
static const char* f_net_perso[] = {"12345678"};
static const char* f_fac_query[] = {"SC", "1234", "1", ""};
static const char* f_fac_query_pn[] = {"PN", "1234", "1", ""};
static const char* f_fac_set[] = {"SC", "1", "1234", "1", ""};
static const char* f_barring_pw3[] = {"SC", "1234", "4321"};
static const char* f_barring_pw4[] = {"SC", "1234", "4321", "1"};
static const char* f_barring_pw2[] = {"1234", "4321"};
static const char* f_ussd[] = {"*#30#"};
static const char* f_ack_ok[] = {"1", "00112233"};
static const char* f_ack_fail[] = {"0", "00112233"};
static const char* f_clir[] = {"1234", ""};
struct sim_apdu_fix {
    int sessionid, cla, instruction, p1, p2, p3;
    const char* data;
};
static struct sim_apdu_fix f_apdu_basic = {0, 0xA0, 0xB0, 0, 0, 4, ""};
static struct sim_apdu_fix f_apdu_basic_data = {0, 0xA0, 0xC0, 0, 0, 2, "AABB"};
static struct sim_apdu_fix f_apdu_channel = {1, 0, 0xB0, 0, 0, 4, ""};
static struct sim_apdu_fix f_apdu_channel_data = {1, 0, 0xC0, 0, 0, 2, "AABB"};
struct sim_auth_fix {
    int authContext;
    const char* authData;
    const char* aid;
};
static struct sim_auth_fix f_sim_auth = {1, "AQIDBA==", ""};
static struct sim_auth_fix f_sim_auth_aid = {1, "AQIDBA==", "A0000000871002"};
static const char* f_open_channel[] = {"A0000000871002"};

static void crash_handler(int sig, siginfo_t* si, void* uc_) {
    ucontext_t* uc = (ucontext_t*)uc_;
    Dl_info di;
    void* lr = (void*)uc->uc_mcontext.arm_lr;
    void* pc = (void*)uc->uc_mcontext.arm_pc;
    fprintf(gOut, "CRASH signal %d addr=%p pc=%p lr=%p sp=%p\n", sig, si ? si->si_addr : NULL, pc,
            lr, (void*)uc->uc_mcontext.arm_sp);
    if (lr && dladdr(lr, &di))
        fprintf(gOut, "CRASH lr in %s base=%p off=0x%lx sym=%s\n",
                di.dli_fname ? di.dli_fname : "?", di.dli_fbase,
                (unsigned long)((char*)lr - (char*)di.dli_fbase),
                di.dli_sname ? di.dli_sname : "?");
    if (pc && dladdr(pc, &di))
        fprintf(gOut, "CRASH pc in %s off=0x%lx\n", di.dli_fname ? di.dli_fname : "?",
                (unsigned long)((char*)pc - (char*)di.dli_fbase));
    fflush(gOut);
    _exit(70);
}

static int i_int0 = 0;
static int i_int1 = 1;
static int i_int2 = 2;
static int i_int3 = 3;
static int i_int4 = 4;
static int i_int5 = 5;
static int i_data_reg = 1;

static void load_script(const char* path) {
    FILE* f = fopen(path, "r");
    char line[1024];
    if (!f) {
        perror(path);
        exit(1);
    }
    while (fgets(line, sizeof(line), f)) {
        char *p = line, *q;
        struct rule* r;
        char* sep;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\n' || *p == '#' || !*p) continue;
        p[strcspn(p, "\n")] = 0;
        if (strncmp(p, "BOOT ", 5) == 0 && gBootN < 16) {
            char *c = p + 5, *sp2 = strchr(c, ' ');
            if (!sp2) continue;
            *sp2 = 0;
            snprintf(gBoot[gBootN].chan, sizeof(gBoot[0].chan), "%s", c);
            snprintf(gBoot[gBootN].text, sizeof(gBoot[0].text), "%s", sp2 + 1);
            gBootN++;
            continue;
        }
        if (strncmp(p, "RULE ", 5) != 0) continue;
        r = &gRule[gRuleN++];
        memset(r, 0, sizeof(*r));
        q = p + 5;
        sep = strchr(q, ' ');
        if (!sep) continue;
        *sep = 0;
        snprintf(r->chan, sizeof(r->chan), "%s", q);
        q = sep + 1;
        sep = strstr(q, "::");
        if (!sep) continue;
        *sep = 0;
        while (*q == ' ') q++;
        q[strcspn(q, " ")] = 0;
        snprintf(r->prefix, sizeof(r->prefix), "%s", q);
        q = sep + 2;
        while (*q == ' ') q++;
        {
            char* urc = strstr(q, ";;");
            char* piece;
            if (urc) {
                *urc = 0;
                urc += 2;
            }
            piece = strtok(q, "|");
            while (piece && r->nreply < MAXRULE) {
                char* e;
                while (*piece == ' ') piece++;
                e = piece + strlen(piece);
                while (e > piece && (e[-1] == ' ' || e[-1] == '\t')) *--e = 0;
                r->reply[r->nreply++] = strdup(piece);
                piece = strtok(NULL, "|");
            }
            if (urc) {
                piece = strtok(urc, "|");
                while (piece && r->nurc < MAXRULE) {
                    char* e;
                    while (*piece == ' ') piece++;
                    e = piece + strlen(piece);
                    while (e > piece && (e[-1] == ' ' || e[-1] == '\t')) *--e = 0;
                    r->urc[r->nurc++] = strdup(piece);
                    piece = strtok(NULL, "|");
                }
            }
        }
    }
    fclose(f);
}

static void* fixture(const char* what, size_t* len) {
    *len = 0;
    if (!strcmp(what, "none")) return NULL;
    if (!strcmp(what, "simio_iccid")) {
        *len = sizeof(f_simio_read_iccid);
        return &f_simio_read_iccid;
    }
    if (!strcmp(what, "simio_imsi")) {
        *len = sizeof(f_simio_read_imsi);
        return &f_simio_read_imsi;
    }
    if (!strcmp(what, "simio_adn")) {
        *len = sizeof(f_simio_read_adn);
        return &f_simio_read_adn;
    }
    if (!strcmp(what, "setup_data_call")) {
        *len = sizeof(f_setup_internet);
        return &f_setup_internet;
    }
    if (!strcmp(what, "dial")) {
        *len = sizeof(f_dial);
        return &f_dial;
    }
    if (!strcmp(what, "sms")) {
        *len = sizeof(f_sms);
        return &f_sms;
    }
    if (!strcmp(what, "dtmf")) {
        static const char* digits = "5";
        *len = sizeof(char*);
        return &digits;
    }
    if (!strcmp(what, "sms_pdu")) {
        static const char* sms[2];
        sms[0] = "00";
        sms[1] = "11000B916282110365F70000AA08C872B47DA7D3E9";
        *len = sizeof(sms);
        return sms;
    }
    if (!strcmp(what, "str_mccmnc")) {
        static const char* mccmnc = "26201";
        *len = sizeof(char*);
        return &mccmnc;
    }
    if (!strcmp(what, "int0")) {
        *len = sizeof(int);
        return &i_int0;
    }
    if (!strcmp(what, "int1")) {
        *len = sizeof(int);
        return &i_int1;
    }
    if (!strcmp(what, "int2")) {
        *len = sizeof(int);
        return &i_int2;
    }
    if (!strcmp(what, "int3")) {
        *len = sizeof(int);
        return &i_int3;
    }
    if (!strcmp(what, "int4")) {
        *len = sizeof(int);
        return &i_int4;
    }
    if (!strcmp(what, "int5")) {
        *len = sizeof(int);
        return &i_int5;
    }
    if (!strcmp(what, "sms_ack")) {
        *len = sizeof(f_sms);
        return &f_sms;
    }
    if (!strcmp(what, "sms_write")) {
        *len = sizeof(f_sms);
        return &f_sms;
    }
    if (!strcmp(what, "str_smsc")) {
        *len = sizeof(f_dial);
        return &f_dial;
    }
    if (!strcmp(what, "initial_attach")) {
        *len = sizeof(f_setup_internet);
        return &f_setup_internet;
    }
    if (!strcmp(what, "str_dtmf")) {
        *len = sizeof(f_dial);
        return &f_dial;
    }
    if (!strcmp(what, "int_dr1")) {
        *len = sizeof(int);
        return &i_data_reg;
    }
    if (!strcmp(what, "str_ussd")) {
        *len = sizeof(f_ussd);
        return f_ussd;
    }
    if (!strcmp(what, "ack_sms_ok")) {
        *len = sizeof(f_ack_ok);
        return f_ack_ok;
    }
    if (!strcmp(what, "ack_sms_fail")) {
        *len = sizeof(f_ack_fail);
        return f_ack_fail;
    }
    if (!strcmp(what, "callfwd_query")) {
        *len = sizeof(f_cf_query);
        return &f_cf_query;
    }
    if (!strcmp(what, "callfwd_set")) {
        *len = sizeof(f_cf_set);
        return &f_cf_set;
    }
    if (!strcmp(what, "radio_cap_start")) {
        *len = sizeof(f_rc_start);
        return &f_rc_start;
    }
    if (!strcmp(what, "radio_cap_apply")) {
        *len = sizeof(f_rc_apply);
        return &f_rc_apply;
    }
    if (!strcmp(what, "radio_cap_finish")) {
        *len = sizeof(f_rc_finish);
        return &f_rc_finish;
    }
    if (!strcmp(what, "sim_pin")) {
        *len = sizeof(f_sim_pin);
        return f_sim_pin;
    }
    if (!strcmp(what, "sim_puk")) {
        *len = sizeof(f_sim_puk);
        return f_sim_puk;
    }
    if (!strcmp(what, "sim_pin2")) {
        *len = sizeof(f_sim_pin2);
        return f_sim_pin2;
    }
    if (!strcmp(what, "sim_puk2")) {
        *len = sizeof(f_sim_puk2);
        return f_sim_puk2;
    }
    if (!strcmp(what, "change_pin")) {
        *len = sizeof(f_change_pin);
        return f_change_pin;
    }
    if (!strcmp(what, "change_pin2")) {
        *len = sizeof(f_change_pin2);
        return f_change_pin2;
    }
    if (!strcmp(what, "net_perso")) {
        *len = sizeof(f_net_perso);
        return f_net_perso;
    }
    if (!strcmp(what, "facility_query")) {
        *len = sizeof(f_fac_query);
        return f_fac_query;
    }
    if (!strcmp(what, "facility_query_pn")) {
        *len = sizeof(f_fac_query_pn);
        return f_fac_query_pn;
    }
    if (!strcmp(what, "facility_set")) {
        *len = sizeof(f_fac_set);
        return f_fac_set;
    }
    if (!strcmp(what, "barring_pw")) {
        *len = sizeof(f_barring_pw3);
        return f_barring_pw3;
    }
    if (!strcmp(what, "barring_pw4")) {
        *len = sizeof(f_barring_pw4);
        return f_barring_pw4;
    }
    if (!strcmp(what, "barring_pw2")) {
        *len = sizeof(f_barring_pw2);
        return f_barring_pw2;
    }
    if (!strcmp(what, "ussd")) {
        *len = sizeof(f_ussd);
        return f_ussd;
    }
    if (!strcmp(what, "clir")) {
        *len = sizeof(f_clir);
        return f_clir;
    }
    if (!strcmp(what, "sim_apdu_basic")) {
        *len = sizeof(f_apdu_basic);
        return &f_apdu_basic;
    }
    if (!strcmp(what, "sim_apdu_basic_data")) {
        *len = sizeof(f_apdu_basic_data);
        return &f_apdu_basic_data;
    }
    if (!strcmp(what, "sim_apdu_channel")) {
        *len = sizeof(f_apdu_channel);
        return &f_apdu_channel;
    }
    if (!strcmp(what, "sim_apdu_channel_data")) {
        *len = sizeof(f_apdu_channel_data);
        return &f_apdu_channel_data;
    }
    if (!strcmp(what, "sim_open_channel")) {
        *len = sizeof(f_open_channel);
        return f_open_channel;
    }
    if (!strcmp(what, "sim_auth")) {
        *len = sizeof(f_sim_auth);
        return &f_sim_auth;
    }
    if (!strcmp(what, "sim_auth_aid")) {
        *len = sizeof(f_sim_auth_aid);
        return &f_sim_auth_aid;
    }
    fprintf(stderr, "unknown fixture %s\n", what);
    exit(1);
}

/* ------------------------------------------------------------------ */
/* the request parcel the framework wrote                              */
/*
 * The framework side of this protocol is AOSP's RIL.java writing into a
 * Parcel and sending the flat bytes down its LocalSocket. The reader in
 * librilmtk reads the request id, a token, and then whatever the request
 * needs. Every field below was checked against the library by running it:
 * the "PARCEL" lines in the log are what librilmtk said it read.
 */
struct buf {
    unsigned char b[4096];
    size_t n;
};

/* A string in a Parcel: int32 length in UTF-16 units, the units, then a NUL
 * unit (frameworks/native/libs/binder/Parcel.cpp, writeString16) */
static void put_i32(struct buf* p, int v) {
    if (p->n + 4 > sizeof(p->b)) return;
    p->b[p->n] = (unsigned char)(v & 0xff);
    p->b[p->n + 1] = (unsigned char)((v >> 8) & 0xff);
    p->b[p->n + 2] = (unsigned char)((v >> 16) & 0xff);
    p->b[p->n + 3] = (unsigned char)((v >> 24) & 0xff);
    p->n += 4;
}

static void put_str16(struct buf* p, const char* s) {
    int n = 0, i, bytes;
    if (!s) {
        put_i32(p, -1);
        return;
    }
    while (s[n]) n++;
    put_i32(p, n);
    for (i = 0; i < n; i++) {
        p->b[p->n++] = (unsigned char)s[i];
        p->b[p->n++] = 0;
    }
    p->b[p->n++] = 0;
    p->b[p->n++] = 0;
    /* Parcel::writeString16 writes (len+1) char16 units through writeInplace,
     * which pads to a 4-byte boundary (frameworks/native/libs/binder/Parcel.cpp) */
    bytes = (n + 1) * 2;
    while (bytes % 4) {
        p->b[p->n++] = 0;
        bytes++;
    }
}

/* record_stream framing: every record on the rild socket is preceded by its
 * length in network byte order (hardware/ril/librilutils/record_stream.c:84) */

/* The data half of a request parcel: what the framework wrote after the
 * request id and the token. The shapes come from librilmtk's per-request
 * dispatch functions in s_commands[] (0x2218c, 16 bytes an entry:
 * {requestNumber, dispatchFunction, responseFunction, proxyId}):
 *   0x8ac9  dispatchVoid          - nothing
 *   0x8ae3  dispatchString        - one string16
 *   0xd521  dispatchStrings       - int32 count, then that many string16
 *   0xd38e  dispatchInts          - int32 count, then that many int32
 *   0xd421  dispatchDial          - string16, int32 clir, int32 uusInfoPresent
 * and a custom one for SIM_IO. A string16 is int32 length, UTF-16 units, NUL.
 * Get the count wrong and the dispatcher rejects the record ("invalid command
 * block for token ... request ..."), which is how this list was checked. */
static void put_ints(struct buf* p, int n) {
    put_i32(p, n);
}

static void put_strs(struct buf* p, const char* const* s, int n) {
    int i;
    put_ints(p, n);
    for (i = 0; i < n; i++) put_str16(p, s[i]);
}

static void put_request_data(struct buf* p, int id, const char* what) {
    if (id == 2) {
        put_strs(p, f_sim_pin, 2);
    } else if (id == 3) {
        put_strs(p, f_sim_puk, 3);
    } else if (id == 4) {
        put_strs(p, f_sim_pin2, 2);
    } else if (id == 5) {
        put_strs(p, f_sim_puk2, 3);
    } else if (id == 6) {
        put_strs(p, f_change_pin, 3);
    } else if (id == 7) {
        put_strs(p, f_change_pin2, 3);
    } else if (id == 8) {
        put_strs(p, f_net_perso, 1);
    } else if (id == 42) {
        put_strs(p, !strcmp(what, "facility_query_pn") ? f_fac_query_pn : f_fac_query, 4);
    } else if (id == 43) {
        put_strs(p, f_fac_set, 5);
    } else if (id == 131) {
        struct radio_cap_fix* rc =
                !strcmp(what, "radio_cap_apply")
                        ? &f_rc_apply
                        : !strcmp(what, "radio_cap_finish") ? &f_rc_finish : &f_rc_start;
        put_i32(p, rc->version);
        put_i32(p, rc->session);
        put_i32(p, rc->phase);
        put_i32(p, rc->rat);
        put_str16(p, rc->uuid);
        put_i32(p, rc->status);
    } else if (id == 106) { /* ACK_INCOMING_GSM_SMS_WITH_PDU */
        put_strs(p, !strcmp(what, "ack_sms_fail") ? f_ack_fail : f_ack_ok, 2);
    } else if (id == 29) { /* SEND_USSD: dispatchString */
        put_str16(p, "*#30#");
    } else if (id == 33 || id == 34) {
        struct callfwd_fix* cf = (id == 33) ? &f_cf_query : &f_cf_set;
        put_i32(p, cf->status);
        put_i32(p, cf->reason);
        put_i32(p, cf->serviceClass);
        put_i32(p, cf->toa);
        put_str16(p, cf->number);
        put_i32(p, cf->timeSeconds);
    } else if (id == 36) { /* SET_CALL_WAITING: ints{enable,class} */
        put_ints(p, 2);
        put_i32(p, 1);
        put_i32(p, 1);
    } else if (id == 44) {
        if (!strcmp(what, "barring_pw2"))
            put_strs(p, f_barring_pw2, 2);
        else if (!strcmp(what, "barring_pw4"))
            put_strs(p, f_barring_pw4, 4);
        else
            put_strs(p, f_barring_pw3, 3);
    } else if (id == 114 || id == 117) {
        struct sim_apdu_fix* a = !strcmp(what, "sim_apdu_channel")
                                         ? &f_apdu_channel
                                         : !strcmp(what, "sim_apdu_channel_data")
                                                   ? &f_apdu_channel_data
                                                   : !strcmp(what, "sim_apdu_basic_data")
                                                             ? &f_apdu_basic_data
                                                             : &f_apdu_basic;
        put_i32(p, a->sessionid);
        put_i32(p, a->cla);
        put_i32(p, a->instruction);
        put_i32(p, a->p1);
        put_i32(p, a->p2);
        put_i32(p, a->p3);
        put_str16(p, a->data);
    } else if (id == 115) { /* SIM_OPEN_CHANNEL: string AID */
        put_str16(p, "A0000000871002");
    } else if (id == 116) { /* SIM_CLOSE_CHANNEL: ints{channel} */
        put_ints(p, 1);
        put_i32(p, 1);
    } else if (id == 125) { /* SIM_AUTHENTICATION */
        struct sim_auth_fix* a = !strcmp(what, "sim_auth_aid") ? &f_sim_auth_aid : &f_sim_auth;
        put_i32(p, a->authContext);
        put_str16(p, a->authData);
        put_str16(p, a->aid);
    } else if (id == 23) { /* RADIO_POWER: ints{on} */
        put_ints(p, 1);
        put_i32(p, strcmp(what, "int0") == 0 ? 0 : 1);
    } else if (id == 65) { /* SET_BAND_MODE: ints{bandMode} */
        int v = 0;
        if (!strcmp(what, "int1"))
            v = 1;
        else if (!strcmp(what, "int2"))
            v = 2;
        else if (!strcmp(what, "int3"))
            v = 3;
        else if (!strcmp(what, "int4"))
            v = 4;
        else if (!strcmp(what, "int5"))
            v = 5;
        put_ints(p, 1);
        put_i32(p, v);
    } else if (id == 73) { /* SET_PREFERRED_NETWORK_TYPE: ints{type} */
        put_ints(p, 1);
        put_i32(p, 9);
    } else if (id == 76) { /* SET_LOCATION_UPDATES: ints{enable} */
        put_ints(p, 1);
        put_i32(p, 1);
    } else if (id == 110) { /* SET_UNSOL_CELL_INFO_LIST_RATE: ints{rate} */
        put_ints(p, 1);
        put_i32(p, 1000);
    } else if (id == 80) { /* SET_TTY_MODE: ints{mode} */
        put_ints(p, 1);
        put_i32(p, 1);
    } else if (id == 52 || id == 53 || id == 62 || id == 32 || id == 35) {
        put_ints(p, 1);
        put_i32(p, 1);
    } else if (id == 49) { /* DTMF_START: string */
        put_str16(p, "5");
    } else if (id == 61) { /* SCREEN_STATE: ints{state} */
        put_ints(p, 1);
        put_i32(p, strcmp(what, "int0") == 0 ? 0 : 1);
    } else if (id == 12) { /* HANGUP: ints{index} */
        put_ints(p, 1);
        put_i32(p, 1);
    } else if (id == 10) { /* DIAL: dispatchDial */
        put_str16(p, f_dial.address);
        put_i32(p, f_dial.clir);
        put_i32(p, f_dial.uusInfoPresent);
    } else if (id == 24) { /* DTMF: string */
        put_str16(p, "5");
    } else if (id == 47) { /* SET_NETWORK_SELECTION_MANUAL: string */
        put_str16(p, "26201");
    } else if (id == 25 || id == 26) { /* SEND_SMS*: strings{smsc,pdu} */
        put_ints(p, 2);
        put_str16(p, "00");
        put_str16(p, "11000B916282110365F70000AA08C872B47DA7D3E9");
    } else if (id == 37) { /* SMS_ACKNOWLEDGE: ints{success,cause} */
        put_ints(p, 2);
        put_i32(p, 1);
        put_i32(p, 0);
    } else if (id == 63) { /* WRITE_SMS_TO_SIM: status,pdu,smsc */
        put_i32(p, 1);
        put_str16(p, "11000B916282110365F70000AA08C872B47DA7D3E9");
        put_str16(p, "00");
    } else if (id == 64) { /* DELETE_SMS_ON_SIM: ints{index} */
        put_ints(p, 1);
        put_i32(p, 1);
    } else if (id == 101) { /* SET_SMSC_ADDRESS: string */
        put_str16(p, "+491710760000");
    } else if (id == 107) { /* STK_SEND_ENVELOPE_WITH_STATUS: string */
        put_str16(p, "D01A");
    } else if (id == 69 || id == 70) { /* STK envelope / terminal response: string */
        put_str16(p, "D01A");
    } else if (id == 71) { /* STK call setup accept/reject: ints{accept} */
        put_ints(p, 1);
        put_i32(p, strcmp(what, "int0") == 0 ? 0 : 1);
    } else if (id == 91) { /* GSM_SMS_BROADCAST_ACTIVATION: ints{activate} */
        put_ints(p, 1);
        put_i32(p, strcmp(what, "int0") == 0 ? 0 : 1);
    } else if (id == 102) { /* REPORT_SMS_MEMORY_STATUS: ints{available} */
        put_ints(p, 1);
        put_i32(p, 1);
    } else if (id == 123) { /* ALLOW_DATA: ints{allow} */
        put_ints(p, 1);
        put_i32(p, 1);
    } else if (id == 111) { /* SET_INITIAL_ATTACH_APN: dispatchInitialAttachApn */
        put_str16(p, "internet");
        put_str16(p, "IP");
        put_i32(p, 0);         /* authtype */
        put_str16(p, "");      /* username */
        put_str16(p, "");      /* password */
        put_str16(p, "26201"); /* operatorNumeric */
        put_i32(p, 0);         /* canHandleIms */
        put_i32(p, 0);         /* dualApnPlmnList count */
    } else if (id == 41) {     /* DEACTIVATE_DATA_CALL: strings{cid,reason} */
        put_ints(p, 2);
        put_str16(p, "1");
        put_str16(p, "1");
    } else if (id == 27) { /* SETUP_DATA_CALL: strings */
        put_ints(p, 8);
        put_str16(p, "16");       /* radioTech: HIDL LTE 14 + 2 */
        put_str16(p, "1");        /* profile */
        put_str16(p, "internet"); /* apn */
        put_str16(p, "");         /* user */
        put_str16(p, "");         /* password */
        put_str16(p, "0");        /* authType */
        put_str16(p, "IP");       /* protocol */
        put_str16(p, "1");        /* first free cid from HAL service */
    } else if (id == 28) {        /* SIM_IO */
        struct sim_io* sio = &f_simio_read_imsi;
        if (!strcmp(what, "simio_adn"))
            sio = &f_simio_read_adn;
        else if (!strcmp(what, "simio_iccid"))
            sio = &f_simio_read_iccid;
        put_i32(p, sio->command);
        put_i32(p, sio->fileid);
        put_str16(p, sio->path);
        put_i32(p, sio->p1);
        put_i32(p, sio->p2);
        put_i32(p, sio->p3);
        put_str16(p, sio->data);
        put_str16(p, sio->pin2);
        put_str16(p, sio->aid);
    } else {
        emit("PAR  no writer for %d", id);
    }
}

/* ------------------------------------------------------------------ */
/* responses from the RIL                                             */
/*
 * libril sends records framed the same way the framework wrote them: a
 * 4-byte big-endian length, then a parcel. A solicited response is
 *
 *     int32 RESPONSE_SOLICITED(0), int32 token, int32 error, then the data
 *
 * and an unsolicited one
 *
 *     int32 RESPONSE_UNSOLICITED(1), int32 unsolId, then the data
 *
 * (the lengths the library logs, e.g. "UNSOLICITED: UNSOL_RIL_CONNECTED
 * length:16", are these parcel sizes).
 */
/* one receive buffer per RIL socket: the framework's socket 1 talks to us
 * over "rild", socket 2 over "rild2" (each has its own command fd) */
#define RIL_SOCKETS 2
/* index into the per-socket arrays; the value is the RIL_SOCKET_ID the
 * framework uses (RIL_SOCKET_1 = 0, RIL_SOCKET_2 = 1) */
#define RIL_SOCKET_1_IDX 0
#define RIL_SOCKET_2_IDX 1
static unsigned char gRx[RIL_SOCKETS][65536];
static size_t gRxN[RIL_SOCKETS];
static int gCmdFd[RIL_SOCKETS] = {-1, -1};

static int rd_i32(const unsigned char* p) {
    return (int)((unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) |
                 ((unsigned)p[3] << 24));
}

/* print every complete record in socket `sock`'s buffer; return the token of
 * a solicited response seen, or -1 */
static int drain_records(int sock, int verbose) {
    unsigned char* rx = gRx[sock];
    size_t off = 0;
    int tok = -1;
    while (gRxN[sock] - off >= 4) {
        size_t len = ((size_t)rx[off] << 24) | ((size_t)rx[off + 1] << 16) |
                     ((size_t)rx[off + 2] << 8) | (size_t)rx[off + 3];
        char hex[2100];
        if (len > sizeof(gRx[0]) || gRxN[sock] - off - 4 < len) break;
        if (verbose) {
            if (len >= 12 && rd_i32(rx + off + 4) == 0) {
                int t = rd_i32(rx + off + 8);
                emit("RESP solicit socket=%d token=%d error=%d len=%zu", sock, t,
                     rd_i32(rx + off + 12), len);
                tok = t;
            } else if (len >= 8) {
                emit("UNSOL socket=%d id=%d len=%zu", sock, rd_i32(rx + off + 8), len);
            } else {
                emit("RESP short len=%zu", len);
            }
            hexdump(hex, rx + off + 4, len, sizeof(hex));
            emit("RESP bytes %s", hex);
        }
        off += 4 + len;
    }
    if (off) {
        memmove(rx, rx + off, gRxN[sock] - off);
        gRxN[sock] -= off;
    }
    return tok;
}

static int pump(int sock, int ms, int verbose) {
    fd_set rfds;
    struct timeval tv;
    int fd = gCmdFd[sock];
    int tok;
    if (fd < 0) return -1;
    FD_ZERO(&rfds);
    FD_SET(fd, &rfds);
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    if (select(fd + 1, &rfds, NULL, NULL, &tv) > 0 && FD_ISSET(fd, &rfds)) {
        ssize_t rn = read(fd, gRx[sock] + gRxN[sock], sizeof(gRx[0]) - gRxN[sock]);
        if (rn > 0)
            gRxN[sock] += (size_t)rn;
        else if (rn == 0)
            emit("EOS on command socket %d", sock);
    }
    tok = drain_records(sock, verbose);
    return tok;
}

/* A case whose id is negative is not a request: it names a hook the daemon
 * side calls through dlsym (librilmtk does that during start-up).  The stock
 * library keeps the card and SMS commands in those hooks rather than in its
 * start-up lists, so a differential run has to call them on both libraries to
 * compare the traffic they produce.  The hook argument is the socket index the
 * case names: the stock's r0 is a pointer to that id for onSmsReady and the id
 * itself for bootupGetIccid. */
static void call_hook(void* handle, const char* name, int sockix) {
    void* p = handle ? dlsym(handle, name) : NULL;
    int rid = sockix;

    if (!p) {
        emit("NOHOOK %s", name);
        return;
    }
    emit("HOOK %s socket=%d", name, sockix + 1);
    if (!strcmp(name, "onSmsReady"))
        ((void (*)(void*))p)(&rid);
    else
        ((void (*)(int))p)(rid);
}

#define RIL_CASE_MS 8000


/* Connect to one RIL socket the way the framework does; returns the fd or -1. */
static int connect_socket(const char* dir, int which) {
    struct sockaddr_un sa;
    char path[128];
    int fd;
    snprintf(path, sizeof(path), "%s/%s.sock", dir, which ? "rild2" : "rild");
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    snprintf(sa.sun_path, sizeof(sa.sun_path), "%s", path);
    if (connect(fd, (struct sockaddr*)&sa, sizeof(sa)) < 0) {
        emit("FATAL connect %s: %s", path, strerror(errno));
        close(fd);
        return -1;
    }
    gCmdFd[which] = fd;
    emit("CONNECTED socket=%d fd=%d", which, fd);
    return fd;
}

int main(int argc, char** argv) {
    const char *libpath, *script, *cases, *outpath, *sockdir;
    void *hb, *hr;
    void* sym;
    const struct RIL_RadioFunctionsSocket* (*rilInitSocket)(const struct RIL_EnvSocket*, int,
                                                            char**);
    const struct RIL_RadioFunctionsSocket* funcs;
    void (*registerSocket)(const struct RIL_RadioFunctionsSocket*);
    char chanenv[4096], name[64], slave[128];
    int i, n = 0;
    pthread_t th;
    FILE* cf;
    char line[1024];
    struct testcase {
        int id;
        int sock;
        char name[40];
        char fix[64];
        void* data;
        size_t len;
    } tc[200];
    struct RIL_EnvSocket env;
    struct sockaddr_un sa;

    if (argc < 6) {
        fprintf(stderr, "usage: %s <lib.so> <script> <cases> <out> <sockdir>\n", argv[0]);
        return 1;
    }
    libpath = argv[1];
    script = argv[2];
    cases = argv[3];
    outpath = argv[4];
    sockdir = argv[5];
    gOut = fopen(outpath, "w");
    if (!gOut) {
        perror(outpath);
        return 1;
    }
    clock_gettime(CLOCK_MONOTONIC, &gStart);
    ril_config_load(&gCfg);
    gNchan = gCfg.channel_count;
    if (gNchan <= 0) gNchan = RIL_DEFAULT_CHANNEL_COUNT;
    if (gNchan > MAX_CHAN) gNchan = MAX_CHAN;
    f_rc_start.rat = f_rc_apply.rat = f_rc_finish.rat = gCfg.radio_capability_rat;
    f_rc_start.uuid = f_rc_apply.uuid = f_rc_finish.uuid = gCfg.logical_modem_uuid;
    {
        struct sigaction sa2;
        memset(&sa2, 0, sizeof(sa2));
        sa2.sa_sigaction = crash_handler;
        sa2.sa_flags = SA_SIGINFO;
        sigaction(SIGSEGV, &sa2, NULL);
        sigaction(SIGBUS, &sa2, NULL);
        sigaction(SIGABRT, &sa2, NULL);
    }

    chanenv[0] = 0;
    for (i = 0; i < gNchan; i++) {
        int sl;
        char* sp;
        if (openpty(&gMaster[i], &sl, NULL, NULL, NULL) < 0) {
            perror("openpty");
            return 1;
        }
        sp = ptsname(gMaster[i]);
        snprintf(slave, sizeof(slave), "%s", sp);
        gSlave[i] = sl;
        {
            struct termios tio;
            if (tcgetattr(gMaster[i], &tio) == 0) {
                cfmakeraw(&tio);
                tio.c_cc[VMIN] = 1;
                tio.c_cc[VTIME] = 0;
                tcsetattr(gMaster[i], TCSANOW, &tio);
            }
        }
        snprintf(name, sizeof(name), "%s=%s;", CHAN_PATHS[i], slave);
        strncat(chanenv, name, sizeof(chanenv) - strlen(chanenv) - 1);
    }
    setenv("RIL_EMU_CHAN", chanenv, 1);
    load_script(script);
    pthread_create(&th, NULL, modem_thread, NULL);
    {
        void (*enable)(void) = (void (*)(void))dlsym(RTLD_DEFAULT, "ril_shim_enable");
        if (enable) enable();
    }

    /* the sockets init makes for rild: librilmtk only reads them from the
     * environment (RilSocket::socketInit -> getenv("ANDROID_SOCKET_%s")) */
    {
        const char* names[] = {"rild",       "rild2",     "rild3",    "rild4",
                               "rild-debug", "rild-atci", "rild-oem", "rild-vsim"};
        for (i = 0; i < (int)(sizeof(names) / sizeof(names[0])); i++) {
            if (mksock(names[i], sockdir) < 0)
                emit("SOCK %s failed: %s", names[i], strerror(errno));
        }
    }

    hb = dlopen("/system/lib/librilmtk.so", RTLD_NOW | RTLD_GLOBAL);
    if (!hb) {
        emit("FATAL dlopen librilmtk.so: %s", dlerror());
        return 2;
    }
    {
        void* p;
        p = dlsym(hb, "RIL_onRequestComplete");
        if (!p) {
            emit("FATAL librilmtk has no RIL_onRequestComplete");
            return 2;
        }
        env.OnRequestComplete = (void (*)(RIL_Token, RIL_Errno, void*, size_t))p;
        p = dlsym(hb, "RIL_onUnsolicitedResponseSocket");
        if (!p) {
            emit("FATAL librilmtk has no RIL_onUnsolicitedResponseSocket");
            return 2;
        }
        env.OnUnsolicitedResponse = (void (*)(int, const void*, size_t, RIL_SOCKET_ID))p;
        p = dlsym(hb, "RIL_requestTimedCallback");
        if (!p) {
            emit("FATAL librilmtk has no RIL_requestTimedCallback");
            return 2;
        }
        env.RequestTimedCallback = (void (*)(RIL_TimedCallback, void*, const struct timeval*))p;
        p = dlsym(hb, "RIL_requestProxyTimedCallback");
        if (!p) {
            emit("FATAL librilmtk has no RIL_requestProxyTimedCallback");
            return 2;
        }
        env.RequestProxyTimedCallback =
                (void (*)(RIL_TimedCallback, void*, const struct timeval*, int))p;
        p = dlsym(hb, "RIL_queryMyChannelId");
        if (!p) {
            emit("FATAL librilmtk has no RIL_queryMyChannelId");
            return 2;
        }
        env.QueryMyChannelId = (RILChannelId(*)(RIL_Token))p;
        p = dlsym(hb, "RIL_queryMyProxyIdByThread");
        if (!p) {
            emit("FATAL librilmtk has no RIL_queryMyProxyIdByThread");
            return 2;
        }
        env.QueryMyProxyIdByThread = (int (*)(void))p;
        p = dlsym(hb, "RIL_registerSocket");
        if (!p) {
            emit("FATAL librilmtk has no RIL_registerSocket");
            return 2;
        }
        registerSocket = (void (*)(const struct RIL_RadioFunctionsSocket*))p;
    }
    emit("START rild: librilmtk %p, %s", hb, libpath);

    hr = dlopen(libpath, RTLD_NOW);
    if (!hr) {
        emit("FATAL dlopen %s: %s", libpath, dlerror());
        return 2;
    }
    sym = dlsym(hr, "RIL_InitSocket");
    if (!sym) {
        emit("FATAL %s has no RIL_InitSocket", libpath);
        return 2;
    }
    /* rild.libargs default: "-d <device>" (rild.c:295) */
    {
        char* av[8];
        int ac = 0;
        av[ac++] = "rild";
        av[ac++] = "-d";
        av[ac++] = RIL_RILD_ARGS_DEVICE;
        av[ac] = NULL;
        rilInitSocket = (const struct RIL_RadioFunctionsSocket* (*)(const struct RIL_EnvSocket*,
                                                                    int, char**))sym;
        funcs = rilInitSocket(&env, ac, av);
    }
    if (!funcs) {
        emit("FATAL RIL_InitSocket returned NULL");
        return 3;
    }
    emit("INIT version=%d onRequest=%p supports=%p", funcs->version, (void*)funcs->onRequest,
         (void*)funcs->supports);
    registerSocket(funcs);
    emit("REGISTERED");

    /* the framework: connect to the "rild" and "rild2" sockets and send
     * request parcels.  The listening descriptors are ours; librilmtk took a
     * copy of the numbers.  Socket 1 is rild, socket 2 is rild2
     * (RilSocket::socketInit reads ANDROID_SOCKET_rild and _rild2).
     *
     * Socket 2 connects only after the first socket's start-up has run: libril
     * keeps one "last radio state" cache for all sockets (NOTES-dualsim.md
     * section 1), so connecting both at once makes the number of 1000/1019
     * indications depend on which accept the event loop services first.  One
     * socket at a time is what a phone does anyway (the framework opens the
     * second socket when the second SIM appears). */
    if (connect_socket(sockdir, RIL_SOCKET_1_IDX) < 0) return 4;
    for (i = 0; i < 40; i++) pump(RIL_SOCKET_1_IDX, 100, 1);
    if (connect_socket(sockdir, RIL_SOCKET_2_IDX) < 0) emit("no second socket");
    for (i = 0; i < 20; i++) {
        pump(RIL_SOCKET_2_IDX, 50, 1);
        pump(RIL_SOCKET_1_IDX, 50, 1);
    }

    cf = fopen(cases, "r");
    if (!cf) {
        perror(cases);
        return 1;
    }
    while (fgets(line, sizeof(line), cf) && n < 200) {
        char what[64], nm[40];
        int id;
        size_t len;
        line[strcspn(line, "\n")] = 0;
        if (line[0] == '#' || line[0] == 0) continue;
        {
            /* <id> <name> [<fixture> [s2]]: s2 sends the request on the
             * second RIL socket, i.e. for SIM 2 */
            char where[8] = "";
            int ok = sscanf(line, "%d %39s %63s %7s", &id, nm, what, where);
            if (ok < 2) continue;
            if (ok < 3) strcpy(what, "none");
            tc[n].sock = (ok >= 4 && !strcmp(where, "s2")) ? RIL_SOCKET_2_IDX : RIL_SOCKET_1_IDX;
        }
        tc[n].id = id;
        snprintf(tc[n].name, sizeof(tc[n].name), "%s", nm);
        snprintf(tc[n].fix, sizeof(tc[n].fix), "%s", what);
        tc[n].data = fixture(what, &len);
        tc[n].len = len;
        n++;
    }
    fclose(cf);

    for (i = 0; i < n; i++) {
        struct buf p;
        int k;
        p.n = 0;
        emit("CASE %d %s data=%zu socket=%d", tc[i].id, tc[i].name, tc[i].len, tc[i].sock + 1);
        if (tc[i].id < 0) {
            call_hook(hr, tc[i].name, tc[i].sock);
            usleep(200 * 1000);
            pump(RIL_SOCKET_1_IDX, 100, 1);
            pump(RIL_SOCKET_2_IDX, 100, 1);
            continue;
        }
        put_i32(&p, tc[i].id);
        put_i32(&p, 0x1000 + i); /* token, unique per request */
        if (tc[i].len) put_request_data(&p, tc[i].id, tc[i].fix);
        {
            unsigned char frame[4200];
            unsigned int n4 = (unsigned int)p.n;
            size_t off;
            frame[0] = (unsigned char)(n4 >> 24);
            frame[1] = (unsigned char)(n4 >> 16);
            frame[2] = (unsigned char)(n4 >> 8);
            frame[3] = (unsigned char)n4;
            memcpy(frame + 4, p.b, p.n);
            off = 4;
            if (write(gCmdFd[tc[i].sock], frame, p.n + 4) < 0) {
                emit("FATAL write: %s", strerror(errno));
                break;
            }
            (void)off;
        }
        /* wait for the answer to this token; the stock RIL's longer
         * sequences (radio power) take seconds, so give it time.  The other
         * socket is pumped as well so its unsolicited responses appear in
         * the transcript too. */
        {
            int want = 0x1000 + i;
            int got = 0;
            long t;
            for (t = 0; t < RIL_CASE_MS; t += 100) {
                k = pump(tc[i].sock, 100, 1);
                if (k == want) {
                    got = 1;
                    break;
                }
                pump(tc[i].sock == RIL_SOCKET_1_IDX ? RIL_SOCKET_2_IDX : RIL_SOCKET_1_IDX, 0, 1);
            }
            if (!got) emit("NOANSWER %d %s", tc[i].id, tc[i].name);
        }
        usleep(20 * 1000);
    }
    /* Both sockets may still carry unsolicited responses of the last request
     * (the reset's modem-off URCs go to every socket), so give them a moment
     * before the transcript closes. */
    for (i = 0; i < 5; i++) {
        pump(RIL_SOCKET_1_IDX, 60, 1);
        pump(RIL_SOCKET_2_IDX, 60, 1);
    }
    emit("DONE");
    fclose(gOut);
    _exit(0);
}
