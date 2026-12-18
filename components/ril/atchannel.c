// SPDX-License-Identifier: Apache-2.0
/*
 * One AT channel: a tty plus a reader thread.  Reply classification is
 * described in SPEC.md §5:
 *  - OK, ERROR, +CME ERROR, +CMS ERROR and the call-progress finals end a
 *    command and set its final result;
 *  - a line starting with the command's prefix belongs to the command;
 *  - a bare "> " is the SMS prompt (no line terminator);
 *  - anything else on a notification channel is unsolicited.
 */
#include "atchannel.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <termios.h>
#include <unistd.h>

#define MAX_LINES 64
#define LINE_MAX 1024

struct ATResponse {
    int finalResponse;
    int count;
    char* line[MAX_LINES];
};

struct ATChannel {
    char name[32];
    int fd;
    pthread_t reader;
    volatile int running;
    pthread_mutex_t lock; /* held while a command is in flight */
    pthread_cond_t cond;
    int busy;
    int done;
    int final;
    int prompt;
    char prefix[64];
    ATResponse* cur;
    ATUnsolHandler unsol;
    void* unsolCtx;
};

static int startswith(const char* s, const char* p) {
    return strncmp(s, p, strlen(p)) == 0;
}

/* Final responses may have surrounding blanks; trimming is a deliberate
 * difference listed in SPEC.md, as it can only turn an ERROR into the OK the
 * modem meant. */
static void trim_blanks(char* s) {
    size_t n = strlen(s);
    size_t i = 0;
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r')) s[--n] = 0;
    while (s[i] == ' ' || s[i] == '\t') i++;
    if (i) memmove(s, s + i, n - i + 1);
}

static int is_final(const char* line_in, int* result) {
    char line[64];
    snprintf(line, sizeof(line), "%s", line_in);
    trim_blanks(line);
    if (!strcmp(line, "OK")) {
        *result = AT_OK;
        return 1;
    }
    if (!strcmp(line, "ERROR") || startswith(line, "+CME ERROR") ||
        startswith(line, "+CMS ERROR") || !strcmp(line, "NO CARRIER") || !strcmp(line, "BUSY") ||
        !strcmp(line, "NO ANSWER") || !strcmp(line, "NO DIALTONE")) {
        *result = AT_ERROR;
        return 1;
    }
    return 0;
}

static void handle_line(struct ATChannel* c, char* line) {
    int result, took = 0;

    pthread_mutex_lock(&c->lock);
    if (c->busy && !c->done) {
        if (is_final(line, &result)) {
            c->final = result;
            c->done = 1;
            took = 1;
        } else if (c->cur && (c->prefix[0] == 0 || startswith(line, c->prefix))) {
            if (c->cur->count < MAX_LINES) c->cur->line[c->cur->count++] = strdup(line);
            took = 1;
        }
        if (took) {
            pthread_cond_broadcast(&c->cond);
            pthread_mutex_unlock(&c->lock);
            return;
        }
    }
    pthread_mutex_unlock(&c->lock);
    if (c->unsol) c->unsol(line, c->unsolCtx);
}

static void handle_prompt(struct ATChannel* c) {
    pthread_mutex_lock(&c->lock);
    if (c->busy && !c->done) {
        c->prompt = 1;
        pthread_cond_broadcast(&c->cond);
    }
    pthread_mutex_unlock(&c->lock);
}

static void* reader_thread(void* arg) {
    struct ATChannel* c = arg;
    char line[LINE_MAX];
    size_t used = 0;
    char chunk[512];

    while (c->running) {
        ssize_t n = read(c->fd, chunk, sizeof(chunk));
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && errno == EAGAIN) {
                usleep(1000);
                continue;
            }
            break;
        }
        for (ssize_t i = 0; i < n; i++) {
            char ch = chunk[i];
            if (used == 1 && line[0] == '>' && (ch == ' ' || ch == '\r')) {
                used = 0;
                handle_prompt(c);
                continue;
            }
            if (ch == '\r' || ch == '\n') {
                if (used == 0) continue;
                line[used] = 0;
                used = 0;
                handle_line(c, line);
                continue;
            }
            if (used + 1 < sizeof(line)) line[used++] = ch;
        }
    }
    pthread_mutex_lock(&c->lock);
    c->running = 0;
    if (c->busy && !c->done) {
        c->final = AT_ERROR;
        c->done = 1;
        pthread_cond_broadcast(&c->cond);
    }
    pthread_mutex_unlock(&c->lock);
    return NULL;
}

static void raw_config(int fd) {
    struct termios tio;
    if (tcgetattr(fd, &tio) != 0) return;
    cfmakeraw(&tio);
    tio.c_cc[VMIN] = 1;
    tio.c_cc[VTIME] = 0;
    tcsetattr(fd, TCSANOW, &tio);
}

int at_channel_open(ATChannel** out, const char* name, const char* path, ATUnsolHandler unsol,
                    void* ctx) {
    struct ATChannel* c;
    int fd = open(path, O_RDWR | O_NOCTTY);

    if (fd < 0) return -1;
    raw_config(fd);
    c = calloc(1, sizeof(*c));
    if (!c) {
        close(fd);
        return -1;
    }
    snprintf(c->name, sizeof(c->name), "%s", name);
    c->fd = fd;
    c->unsol = unsol;
    c->unsolCtx = ctx;
    c->running = 1;
    pthread_mutex_init(&c->lock, NULL);
    pthread_cond_init(&c->cond, NULL);
    if (pthread_create(&c->reader, NULL, reader_thread, c) != 0) {
        free(c);
        close(fd);
        return -1;
    }
    *out = c;
    return 0;
}

const char* at_channel_name(ATChannel* c) {
    return c ? c->name : "(null)";
}

int at_channel_close(ATChannel* c) {
    if (!c) return -1;
    c->running = 0;
    close(c->fd);
    pthread_join(c->reader, NULL);
    pthread_mutex_destroy(&c->lock);
    pthread_cond_destroy(&c->cond);
    free(c);
    return 0;
}

static void deadline_in(int ms, struct timespec* ts) {
    struct timeval now;
    gettimeofday(&now, NULL);
    ts->tv_sec = now.tv_sec + ms / 1000;
    ts->tv_nsec = (now.tv_usec + (long)(ms % 1000) * 1000L) * 1000L;
    if (ts->tv_nsec >= 1000000000L) {
        ts->tv_sec++;
        ts->tv_nsec -= 1000000000L;
    }
}

/* wait for `done`, returning 0 on completion, -1 on timeout */
static int wait_done(struct ATChannel* c, int timeout_ms) {
    struct timespec ts;
    deadline_in(timeout_ms, &ts);
    while (!c->done) {
        if (pthread_cond_timedwait(&c->cond, &c->lock, &ts) == ETIMEDOUT) return c->done ? 0 : -1;
    }
    return 0;
}

static int send_locked(struct ATChannel* c, const char* cmd, const char* prefix, ATResponse** out,
                       int timeout_ms) {
    ATResponse* r = calloc(1, sizeof(*r));
    char buf[LINE_MAX];
    int rc = -1;

    if (!r) return -1;
    pthread_mutex_lock(&c->lock);
    if (c->busy) {
        pthread_mutex_unlock(&c->lock);
        free(r);
        return -1;
    }
    c->busy = 1;
    c->done = 0;
    c->prompt = 0;
    c->final = AT_ERROR;
    c->cur = r;
    snprintf(c->prefix, sizeof(c->prefix), "%s", prefix ? prefix : "");
    pthread_mutex_unlock(&c->lock);

    snprintf(buf, sizeof(buf), "%s\r", cmd);
    if (write(c->fd, buf, strlen(buf)) < 0) goto out;

    pthread_mutex_lock(&c->lock);
    if (wait_done(c, timeout_ms) < 0) c->final = AT_TIMEOUT;
    r->finalResponse = c->final;
    c->busy = 0;
    c->cur = NULL;
    pthread_mutex_unlock(&c->lock);

    if (r->finalResponse == AT_OK) {
        rc = 0;
        if (out) {
            *out = r;
            return 0;
        }
    }
out:
    pthread_mutex_lock(&c->lock);
    c->busy = 0;
    c->cur = NULL;
    pthread_mutex_unlock(&c->lock);
    at_response_free(r);
    return rc;
}

int at_send_command(ATChannel* c, const char* cmd) {
    return send_locked(c, cmd, NULL, NULL, AT_TIMEOUT_MS);
}

int at_send_command_singleline(ATChannel* c, const char* cmd, const char* prefix,
                               ATResponse** out) {
    return send_locked(c, cmd, prefix, out, AT_TIMEOUT_MS);
}

int at_send_command_multiline(ATChannel* c, const char* cmd, const char* prefix, ATResponse** out) {
    return send_locked(c, cmd, prefix, out, AT_TIMEOUT_MS);
}

int at_send_sms_pdu(ATChannel* c, int tpdu_octets, const char* pdu_hex, ATResponse** out) {
    ATResponse* r = calloc(1, sizeof(*r));
    char buf[LINE_MAX];
    struct timespec ts;
    int rc = -1;

    if (!r) return -1;
    pthread_mutex_lock(&c->lock);
    if (c->busy) {
        pthread_mutex_unlock(&c->lock);
        free(r);
        return -1;
    }
    c->busy = 1;
    c->done = 0;
    c->prompt = 0;
    c->final = AT_ERROR;
    c->cur = r;
    snprintf(c->prefix, sizeof(c->prefix), "+CMGS:");
    pthread_mutex_unlock(&c->lock);

    snprintf(buf, sizeof(buf), "AT+CMGS=%d\r", tpdu_octets);
    if (write(c->fd, buf, strlen(buf)) < 0) goto out;

    /* the modem answers with "> " and no line terminator */
    deadline_in(AT_TIMEOUT_MS, &ts);
    pthread_mutex_lock(&c->lock);
    while (!c->prompt && !c->done) {
        if (pthread_cond_timedwait(&c->cond, &c->lock, &ts) == ETIMEDOUT) break;
    }
    if (!c->prompt || c->done) {
        pthread_mutex_unlock(&c->lock);
        goto out;
    }
    pthread_mutex_unlock(&c->lock);

    snprintf(buf, sizeof(buf), "%s\x1a", pdu_hex);
    if (write(c->fd, buf, strlen(buf)) < 0) goto out;

    pthread_mutex_lock(&c->lock);
    if (wait_done(c, AT_SMS_TIMEOUT_MS) < 0) c->final = AT_TIMEOUT;
    r->finalResponse = c->final;
    c->busy = 0;
    c->cur = NULL;
    pthread_mutex_unlock(&c->lock);

    if (r->finalResponse == AT_OK) {
        rc = 0;
        if (out) {
            *out = r;
            return 0;
        }
    }
out:
    pthread_mutex_lock(&c->lock);
    c->busy = 0;
    c->cur = NULL;
    pthread_mutex_unlock(&c->lock);
    at_response_free(r);
    return rc;
}

void at_response_free(ATResponse* r) {
    int i;
    if (!r) return;
    for (i = 0; i < r->count; i++) free(r->line[i]);
    free(r);
}

int at_response_count(const ATResponse* r) {
    return r ? r->count : 0;
}

const char* at_response_line(const ATResponse* r, int i) {
    if (!r || i < 0 || i >= r->count) return NULL;
    return r->line[i];
}
