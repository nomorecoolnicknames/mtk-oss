// SPDX-License-Identifier: Apache-2.0
/*
 * AT layer differential test: the stock RIL and the replacement run the same
 * tokenizer inputs and the same pty command sequence; the transcripts are
 * diffed.  The stock library exports at_tok_* and its AT channel functions,
 * while the replacement exposes the at_channel_* API from atchannel.h.
 *
 *   atdiff <lib.so> <stock|replacement>
 */
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <termios.h>
#include <ucontext.h>
#include <unistd.h>

/* ---- the shapes the two libraries use --------------------------------- */

typedef void (*ATUnsolHandler)(const char* s, const char* sms_pdu);

/* ATError, same numbering in hardware/ril/reference-ril/atchannel.h and in
 * src/atchannel.h */
enum { AT_OK = 0, AT_ERROR = 1, AT_TIMEOUT = 2 };

/* the replacement's channel API (src/atchannel.h) */
typedef struct ATChannel ATChannel;
typedef struct ATResponse ATResponse;

static void* gLib;

static int (*r_at_channel_open)(ATChannel** out, const char* name, const char* path,
                                ATUnsolHandler unsol, void* ctx);
static int (*r_at_send_command)(ATChannel* c, const char* cmd);
static int (*r_at_send_command_singleline)(ATChannel* c, const char* cmd, const char* prefix,
                                           ATResponse** out);
static int (*r_at_send_command_multiline)(ATChannel* c, const char* cmd, const char* prefix,
                                          ATResponse** out);
static int (*r_at_response_count)(const ATResponse* r);
static const char* (*r_at_response_line)(const ATResponse* r, int i);
static void (*r_at_response_free)(ATResponse* r);

/* ---- transcript ------------------------------------------------------- */

/* A plain spin lock: the transcript is written from two threads, and this one
 * must not depend on anything the library under test might have done to the
 * pthread mutex implementation before it was loaded. */
static volatile int gOutBusy;
static void emit(const char* fmt, ...) {
    va_list ap;
    while (__sync_lock_test_and_set(&gOutBusy, 1))
        ;
    va_start(ap, fmt);
    vfprintf(stdout, fmt, ap);
    va_end(ap);
    fputc('\n', stdout);
    fflush(stdout);
    __sync_lock_release(&gOutBusy);
}

/* ---- 1. tokenizer ----------------------------------------------------- */

static int (*t_start)(char** p_cur);
static int (*t_hasmore)(char** p_cur);
static int (*t_nextint)(char** p_cur, int* out);
static int (*t_nexthexint)(char** p_cur, int* out);
static int (*t_nextbool)(char** p_cur, char* out);
static int (*t_nextstr)(char** p_cur, char** out);

static void tok_case(const char* line) {
    /* one fresh copy per call: the tokenizers advance *p_cur in place and
     * modify the buffer, so every probe starts from the same string */
    char buf[256];
    char* cur;
    char* s = NULL;
    int n = 0, rc;
    char b = 0;

    emit("TOK  \"%s\"", line);

    snprintf(buf, sizeof(buf), "%s", line);
    cur = buf;
    rc = t_start(&cur);
    emit("TOK    start=%d cur=%s", rc, cur ? "\"<advanced>\"" : "(null)");
    if (cur) {
        emit("TOK    %s", cur);
    }

    snprintf(buf, sizeof(buf), "%s", line);
    cur = buf;
    t_start(&cur);
    rc = t_nextint(&cur, &n);
    emit("TOK    nextint=%d val=%d", rc, n);

    snprintf(buf, sizeof(buf), "%s", line);
    cur = buf;
    t_start(&cur);
    rc = t_nexthexint(&cur, &n);
    emit("TOK    nexthexint=%d val=%d", rc, n);

    snprintf(buf, sizeof(buf), "%s", line);
    cur = buf;
    t_start(&cur);
    rc = t_nextbool(&cur, &b);
    emit("TOK    nextbool=%d val=%d", rc, (int)b);

    snprintf(buf, sizeof(buf), "%s", line);
    cur = buf;
    t_start(&cur);
    rc = t_nextstr(&cur, &s);
    emit("TOK    nextstr=%d val=%s", rc, s ? "\"<str>\"" : "(null)");
    if (s) emit("TOK    str=\"%s\"", s);

    /* walk the whole line with at_tok_hasmore() + at_tok_nextstr() */
    snprintf(buf, sizeof(buf), "%s", line);
    cur = buf;
    rc = t_start(&cur);
    emit("TOK    hasmore(start)=%d", cur ? t_hasmore(&cur) : -1);
    {
        int k = 0;
        while (cur && t_hasmore(&cur) && k < 8) {
            char* tok = NULL;
            if (t_nextstr(&cur, &tok) != 0) {
                emit("TOK    token[%d] nextstr failed", k);
                break;
            }
            emit("TOK    token[%d]=\"%s\"", k, tok ? tok : "(null)");
            k++;
        }
        emit("TOK    tokens=%d", k);
    }
}

/* ---- 2. channel ------------------------------------------------------- */

#define MAXRULE 32
struct rule {
    char cmd[64];
    char reply[256]; /* '|' separated lines, empty = no reply */
    int exact;       /* match the whole line, not a prefix */
};
static struct rule gRule[MAXRULE];
static int gRuleN;

static int gMaster = -1;
static volatile int gModemRun = 1;

static void write_line(const char* s) {
    char buf[300];
    snprintf(buf, sizeof(buf), "%s\r", s);
    if (write(gMaster, buf, strlen(buf)) < 0) perror("write");
}

static void* modem_thread(void* arg) {
    char buf[4096];
    static char line[512];
    static size_t linelen;
    (void)arg;

    for (;;) {
        ssize_t n = read(gMaster, buf, sizeof(buf));
        ssize_t k;
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) continue;
        for (k = 0; k < n; k++) {
            char c = buf[k];
            int i;
            if (c == '\n' && linelen == 0) continue;
            if (c == '\r' || c == '\n' || c == 0x1a) {
                line[linelen] = 0;
                if (linelen > 0) {
                    const char* reply = "OK"; /* default */
                    emit("AT   > %s", line);
                    for (i = 0; i < gRuleN; i++) {
                        int hit = gRule[i].exact
                                          ? !strcmp(line, gRule[i].cmd)
                                          : !strncmp(line, gRule[i].cmd, strlen(gRule[i].cmd));
                        if (hit) {
                            reply = gRule[i].reply;
                            break;
                        }
                    }
                    if (reply[0]) {
                        char tmp[256], *save = NULL, *tok;
                        snprintf(tmp, sizeof(tmp), "%s", reply);
                        for (tok = strtok_r(tmp, "|", &save); tok;
                             tok = strtok_r(NULL, "|", &save)) {
                            emit("AT   < %s", tok);
                            write_line(tok);
                        }
                    }
                }
                linelen = 0;
                continue;
            }
            if (linelen + 1 < sizeof(line)) line[linelen++] = c;
        }
    }
    return NULL;
}

static void unsol_handler(const char* s, const char* pdu) {
    emit("UNSOL %s%s%s", s ? s : "(null)", pdu ? " | " : "", pdu ? pdu : "");
}

struct cmdcase {
    const char* cmd;
    const char* prefix; /* NULL: no intermediate line expected */
};

/*
 * The command set and the scripted replies.  Everything here is plain AT: no
 * identity data, nothing that dials or sends a message.
 */
static struct rule gScript[] = {
        {"AT", "OK", 1}, /* bare AT: exact, or it would catch every rule below */
        {"AT+CPIN?", "+CPIN: READY|OK", 0},
        {"AT+CSQ", "+CSQ: 20,98|OK", 0},
        {"AT+COPS?", "+COPS: 0,2,\"26201\",7|OK", 0},
        {"AT+COPS=?",
         "+COPS: (2,\"Vodafone DE\",\"Vodafone\",\"26202\"),(1,\"Telekom\",\"TMD\",\"26201\")|OK",
         0},
        {"AT+CREG?", "+CREG: 2,1,\"26201\",\"0001ABCD\",7|OK", 0},
        {"AT+CGDCONT?",
         "+CGDCONT: 1,\"IP\",\"internet\",\"10.0.0.2\",0,0|+CGDCONT: "
         "2,\"IP\",\"ims\",\"10.0.0.3\",0,0|OK",
         0},
        {"AT+BAD", "ERROR", 0},
        {"AT+CME?", "+CME ERROR: 10", 0},
        {"AT+SPACES", " OK ", 0},     /* trailing/leading blanks */
        {"AT+NOFINAL", "+ABC: 1", 0}, /* no final: parse must time out */
};

static struct cmdcase gCases[] = {
        {"AT", NULL},
        {"AT+CPIN?", "+CPIN:"},
        {"AT+CSQ", "+CSQ:"},
        {"AT+COPS?", "+COPS:"},
        {"AT+COPS=?", "+COPS:"},
        {"AT+CREG?", "+CREG:"},
        {"AT+CGDCONT?", "+CGDCONT:"},
        {"AT+BAD", NULL},
        {"AT+CME?", NULL},
        {"AT+SPACES", NULL},
        {"AT+NOFINAL", "+ABC:"},
};

static void print_repr_response(const char* what, int rc, ATResponse* r, int elapsed_ms) {
    int i, n = r ? r_at_response_count(r) : 0;
    /* only what the channel API reports: the AT bytes themselves are logged
     * above, and the elapsed time is what tells a timeout from an error */
    emit("RES  %-16s ret=%d ms=%d lines=%d", what, rc, elapsed_ms, n);
    for (i = 0; i < n; i++) emit("RES      line \"%s\"", r_at_response_line(r, i));
    if (r) r_at_response_free(r);
}

static int run_channel(const char* mode, const char* slavepath) {
    int i;

    for (i = 0; i < (int)(sizeof(gScript) / sizeof(gScript[0])); i++) gRule[gRuleN++] = gScript[i];

    /* the fake modem runs in a child process rather than a thread so that the
     * library under test is the only thing creating threads in its own
     * process, which is what it expects on the phone */
    if (fork() == 0) {
        modem_thread(NULL);
        _exit(0);
    }

    if (!strcmp(mode, "stock")) {
        /* The stock channel entry points need the channel context the stock
         * library builds for itself; only its tokenizer is compared here. */
        emit("SKIP channel: stock at_open/at_send_command need the stock channel context");
        return 0;
    }

    {
        ATChannel* ch = NULL;
        int rc = r_at_channel_open(&ch, "atdiff", slavepath, unsol_handler, NULL);
        emit("OPEN rc=%d", rc);
        if (rc < 0) return 1;
        for (i = 0; i < (int)(sizeof(gCases) / sizeof(gCases[0])); i++) {
            ATResponse* r = NULL;
            const char* cmd = gCases[i].cmd;
            struct timeval t0, t1;
            int ret;
            emit("CMD  %s", cmd);
            gettimeofday(&t0, NULL);
            if (!gCases[i].prefix)
                ret = r_at_send_command(ch, cmd);
            else if (!strcmp(cmd, "AT+COPS=?"))
                ret = r_at_send_command_multiline(ch, cmd, gCases[i].prefix, &r);
            else
                ret = r_at_send_command_singleline(ch, cmd, gCases[i].prefix, &r);
            gettimeofday(&t1, NULL);
            print_repr_response(
                    cmd, ret, r,
                    (int)((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_usec - t0.tv_usec) / 1000));
        }
    }
    gModemRun = 0;
    return 0;
}

/* a fault inside one of the two libraries is a result worth reading, so print
 * where it happened instead of dying silently */
static void segv(int sig, siginfo_t* si, void* uc) {
    ucontext_t* u = uc;
    Dl_info info;
    void* pc = (void*)u->uc_mcontext.arm_pc;
    void* lr = (void*)u->uc_mcontext.arm_lr;
    if (dladdr(pc, &info) && info.dli_fname)
        fprintf(stdout, "CRASH sig=%d addr=%p pc=%p (%s+0x%lx) lr=%p\n", sig, si->si_addr, pc,
                info.dli_fname, (unsigned long)((char*)pc - (char*)info.dli_fbase), lr);
    else
        fprintf(stdout, "CRASH sig=%d addr=%p pc=%p lr=%p\n", sig, si->si_addr, pc, lr);
    fflush(stdout);
    _exit(3);
}

int main(int argc, char** argv) {
    static const char* tok_cases[] = {
            "+CREG: 2,1,\"26201\",\"0001ABCD\",7",
            "+CSQ: 20,98",
            "+CMGS: 42",
            "+COPS: 0,2,\"26201\",7",
            "+CRSM: 144,0,\"9868011177745661234\"",
            " OK ",
            "ERROR",
            "+CME ERROR: 10",
            "",
            "no-colon-here",
            "+ECSQ: 20,98,0,0",
            "+AA: 1,2",
            "+BB: abc",
            "+CC: 0x1f,1",
    };
    char masterpath[64], slavepath[128];
    int mfd;
    size_t i;
    const char* mode;

    if (argc < 3) {
        fprintf(stderr, "usage: atdiff <lib.so> <stock|replacement>\n");
        return 2;
    }
    mode = argv[2];
    {
        struct sigaction sa;
        memset(&sa, 0, sizeof(sa));
        sa.sa_sigaction = segv;
        sa.sa_flags = SA_SIGINFO;
        sigaction(SIGSEGV, &sa, NULL);
        sigaction(SIGBUS, &sa, NULL);
    }
    gLib = dlopen(argv[1], RTLD_NOW);
    if (!gLib) {
        fprintf(stderr, "dlopen: %s\n", dlerror());
        return 2;
    }

    t_start = dlsym(gLib, "at_tok_start");
    t_hasmore = dlsym(gLib, "at_tok_hasmore");
    t_nextint = dlsym(gLib, "at_tok_nextint");
    t_nexthexint = dlsym(gLib, "at_tok_nexthexint");
    t_nextbool = dlsym(gLib, "at_tok_nextbool");
    t_nextstr = dlsym(gLib, "at_tok_nextstr");
    r_at_channel_open = dlsym(gLib, "at_channel_open");
    r_at_send_command = dlsym(gLib, "at_send_command");
    r_at_send_command_singleline = dlsym(gLib, "at_send_command_singleline");
    r_at_send_command_multiline = dlsym(gLib, "at_send_command_multiline");
    r_at_response_count = dlsym(gLib, "at_response_count");
    r_at_response_line = dlsym(gLib, "at_response_line");
    r_at_response_free = dlsym(gLib, "at_response_free");

    if (!t_start || !t_hasmore || !t_nextint || !t_nexthexint || !t_nextbool || !t_nextstr) {
        fprintf(stderr, "tokenizer symbols missing\n");
        return 2;
    }

    emit("== tokenizer"); /* no library name here: the transcripts are diffed */
    for (i = 0; i < sizeof(tok_cases) / sizeof(tok_cases[0]); i++) tok_case(tok_cases[i]);

    emit("== channel %s", mode);
    mfd = posix_openpt(O_RDWR | O_NOCTTY);
    if (mfd < 0 || grantpt(mfd) < 0 || unlockpt(mfd) < 0 ||
        ptsname_r(mfd, slavepath, sizeof(slavepath)) != 0) {
        perror("pty");
        return 2;
    }
    snprintf(masterpath, sizeof(masterpath), "%s", slavepath);
    gMaster = mfd;

    run_channel(mode, slavepath);
    emit("DONE");
    return 0;
}
