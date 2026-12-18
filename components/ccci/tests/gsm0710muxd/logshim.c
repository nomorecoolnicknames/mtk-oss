// SPDX-License-Identifier: Apache-2.0
/*
 * LD_PRELOAD helper that turns the daemon's log lines into stderr output.
 *
 * Both binaries log through __android_log_buf_print, which has no sink in the
 * test environment. Preloading this makes the log visible; the harness uses it
 * for the diagnostics it writes next to the comparison, never for the
 * PASS/FAIL decision (the two binaries have different source line numbers).
 *
 * The output is capped, like logd's ring buffer: a daemon that logs in a tight
 * loop (both of them do while they wait for the modem announcement) writes
 * hundreds of megabytes in seconds, and here that is not only disk, it is also
 * a daemon whose speed depends on how fast the sink is. Once the budget is
 * spent the lines are dropped, which is what logd does with an overrun.
 */
#define _GNU_SOURCE
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define LOG_BUDGET_DEFAULT (1024 * 1024)

static size_t log_used;
static int log_budget = -1;

static void log_line(int prio, const char* tag, const char* msg) {
    int n;

    if (log_budget < 0) {
        const char* env = getenv("SHIM_LOG_BUDGET");

        log_budget = (env && *env) ? atoi(env) : LOG_BUDGET_DEFAULT;
        if (log_budget < 0) log_budget = LOG_BUDGET_DEFAULT;
    }
    if (log_used >= (size_t)log_budget) {
        if (log_used == (size_t)log_budget) {
            log_used++;
            dprintf(2,
                    "LOG/%d %s: log budget of %d bytes exhausted, "
                    "dropping the rest\n",
                    prio, tag, log_budget);
        }
        return;
    }
    n = dprintf(2, "LOG/%d %s: %s\n", prio, tag, msg);
    if (n > 0) log_used += (size_t)n;
}

int __android_log_buf_print(int bufid, int prio, const char* tag, const char* fmt, ...) {
    char msg[2048];
    va_list ap;

    (void)bufid;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    log_line(prio, tag, msg);
    return 0;
}

int __android_log_print(int prio, const char* tag, const char* fmt, ...) {
    char msg[2048];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    log_line(prio, tag, msg);
    return 0;
}
