// SPDX-License-Identifier: Apache-2.0
/*
 * libged: bridge client for the GED kernel driver, with fence bookkeeping.
 * The bridge ABI is in platform/mt6735-k3.18/graphics_ged.h, the answers in
 * SPEC.md §9. No DVFS policy or fence worker is run here.
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "graphics_ged.h"

struct ged_ctx {
    int fd;
    char name[GED_LOG_BUF_NAME_LENGTH];
    int null_driver;
};

/* ged_swd context: what libGLES_mali.so passes back to us. */
struct ged_swd {
    int count;
    int pushed;
    int used;
};

#define GED_MAX_SWD 64

static struct ged_swd g_swd[GED_MAX_SWD];
static pthread_mutex_t g_swd_lock = PTHREAD_MUTEX_INITIALIZER;

/* ---- bridge ---------------------------------------------------------- */
int ged_bridge_open(void) {
    int fd = open(GED_PROC_DEVICE_PATH, O_RDONLY);

    if (fd < 0) return -1;
    if (fcntl(fd, F_SETFD, 1 /* FD_CLOEXEC */) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int ged_bridge_close(int fd) {
    if (fd < 0) return fd;
    return close(fd);
}

/* One GED_BRIDGE_PACKAGE ioctl; returns 0 on success and GED_ERROR_FAIL. */
int ged_bridge_call(int fd, unsigned int func, void* in, int in_size, void* out, int out_size) {
    struct ged_bridge_package pkg;
    int rc;

    if (fd < 0) return GED_ERROR_FAIL;
    pkg.func = func;
    pkg.size = sizeof(pkg);
    pkg.in = in;
    pkg.in_size = in_size;
    pkg.out = out;
    pkg.out_size = out_size;
    rc = ioctl(fd, func, &pkg);
    if (rc != 0) return GED_ERROR_FAIL;
    return 0;
}

/* ---- lifecycle ------------------------------------------------------- */
void* ged_create(void) {
    struct ged_ctx* c;
    char path[GED_LOG_BUF_NAME_LENGTH];
    int fd, cmdline;

    c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    fd = ged_bridge_open();
    if (fd < 0) {
        free(c);
        return NULL;
    }
    c->fd = fd;
    c->null_driver = 0;
    snprintf(path, sizeof(path), GED_PROC_CMDLINE_FMT, (int)getpid());
    cmdline = open(path, O_RDONLY);
    if (cmdline >= 0) {
        (void)read(cmdline, c->name, sizeof(c->name));
        close(cmdline);
    }
    c->name[sizeof(c->name) - 1] = '\0';
    return c;
}

/* Closes the bridge descriptor and frees the context; NULL returns 0. */
int ged_destroy(void* p) {
    struct ged_ctx* c = p;

    if (!c) return 0;
    if (c->fd >= 0) ged_bridge_close(c->fd);
    free(c);
    return 0;
}

int ged_log_disconnect(void* p) {
    return ged_destroy(p);
}

/* ---- queries --------------------------------------------------------- */
/* Bad info/context/out gives 7, ioctl failure 1, otherwise 0; *out is written
 * only for size 4 (SPEC.md §9). The accepted info range ends at the maximum
 * the platform's stock libged accepts (graphics_ged.h). */
int ged_query_info(void* ged, int info, int size, unsigned int* out) {
    struct ged_ctx* c = ged;
    int in = info;
    int val = 0;

    if (!c || info > MTK_GED_QUERY_INFO_MAX || !out) return GED_ERROR_INVALID_PARAMS;
    if (ged_bridge_call(c->fd, GED_IO_QUERY_INFO, &in, sizeof(in), &val, sizeof(val)) != 0)
        return GED_ERROR_FAIL;
    if (size == 4) *out = (unsigned int)val;
    return 0;
}

/* ---- log buffers ----------------------------------------------------- */
/* Opens the bridge, requests the named log buffer and returns {fd, handle}. */
void* ged_log_connect(void* name) {
    struct {
        int fd;
        int handle;
    } * h;
    char buf[GED_LOG_BUF_NAME_LENGTH];
    struct {
        int err;
        int handle;
    } out;
    int fd;

    fd = ged_bridge_open();
    if (fd < 0) return NULL;
    snprintf(buf, sizeof(buf), "%s", name ? (const char*)name : "");
    memset(&out, 0, sizeof(out));
    if (ged_bridge_call(fd, GED_IO_LOG_BUF_GET, buf, sizeof(buf), &out, sizeof(out)) != 0 ||
        out.err != 0 || out.handle == 0) {
        ged_bridge_close(fd);
        return NULL;
    }
    h = calloc(1, sizeof(*h));
    if (!h) {
        ged_bridge_close(fd);
        return NULL;
    }
    h->fd = fd;
    h->handle = out.handle;
    return h;
}

/* NULL handle gives 7, ioctl or driver failure 1, otherwise 0; attrs is 0 or
 * 0x200 (tangent print). */
static int ged_log_write(void* p, int attrs, const char* fmt, va_list ap) {
    struct {
        int fd;
        int handle;
    }* h = p;
    struct {
        int handle;
        int attrs;
        char text[GED_BRIDGE_IN_LOGBUF_SIZE];
    } in;
    int out = 0;

    if (!h) return GED_ERROR_INVALID_PARAMS;
    memset(&in, 0, sizeof(in));
    in.handle = h->handle;
    in.attrs = attrs;
    vsnprintf(in.text, sizeof(in.text), fmt, ap);
    if (ged_bridge_call(h->fd, GED_IO_LOG_BUF_WRITE, &in, sizeof(in), &out, sizeof(out)) != 0)
        return GED_ERROR_FAIL;
    return out != 0 ? GED_ERROR_FAIL : 0;
}

int ged_log_print(void* p, const char* fmt, ...) {
    va_list ap;
    int rc;

    va_start(ap, fmt);
    rc = ged_log_write(p, 0, fmt, ap);
    va_end(ap);
    return rc;
}

int ged_log_tpt_print(void* p, const char* fmt, ...) {
    va_list ap;
    int rc;

    va_start(ap, fmt);
    rc = ged_log_write(p, 0x200, fmt, ap);
    va_end(ap);
    return rc;
}

int ged_log_tpt_print_ex(void* p, const char* fmt, ...) {
    va_list ap;
    int rc;

    va_start(ap, fmt);
    rc = ged_log_write(p, 0x200, fmt, ap);
    va_end(ap);
    return rc;
}

/* Resets a log buffer; any failure is GED_ERROR_FAIL. */
int ged_log_reset(void* p) {
    struct {
        int fd;
        int handle;
    }* h = p;
    int in;
    int out = 0;

    if (!h) return GED_ERROR_INVALID_PARAMS;
    in = h->handle;
    if (ged_bridge_call(h->fd, GED_IO_LOG_BUF_RESET, &in, sizeof(in), &out, sizeof(out)) != 0)
        return GED_ERROR_FAIL;
    return out != 0 ? GED_ERROR_FAIL : 0;
}

/* ---- software dependency bookkeeping ---------------------------------- */
/* Keeps the queue count for the stock's queue-full answer; no fence worker. */
void* ged_swd_create(int count, const char* name) {
    struct ged_swd* s = NULL;
    int i;

    (void)name;
    pthread_mutex_lock(&g_swd_lock);
    for (i = 0; i < GED_MAX_SWD; i++) {
        if (!g_swd[i].used) {
            memset(&g_swd[i], 0, sizeof(g_swd[i]));
            g_swd[i].count = count;
            g_swd[i].used = 1;
            s = &g_swd[i];
            break;
        }
    }
    pthread_mutex_unlock(&g_swd_lock);
    return s;
}

/* NULL swd or negative fence gives 7, a full queue 4, otherwise 0. */
int ged_swd_push_fence(void* swd, int mode, int fence) {
    struct ged_swd* s = swd;

    if (!s || fence < 0) return GED_ERROR_INVALID_PARAMS;
    pthread_mutex_lock(&g_swd_lock);
    if (s->pushed >= s->count) {
        pthread_mutex_unlock(&g_swd_lock);
        return 4; /* queue full */
    }
    if (mode == 0 || mode == 1) s->pushed++;
    pthread_mutex_unlock(&g_swd_lock);
    return 0;
}

int ged_swd_destroy(void* swd) {
    struct ged_swd* s = swd;

    if (!s) return 0;
    pthread_mutex_lock(&g_swd_lock);
    memset(s, 0, sizeof(*s));
    pthread_mutex_unlock(&g_swd_lock);
    return 0;
}

/* ---- the dvfs entry points ged_srv calls ------------------------------ */
/* Probe is forwarded to the driver; NULL gives 7, failure 1. */
int ged_dvfs_probe(void* ged, int pid) {
    struct ged_ctx* c = ged;
    int out = 0;

    if (!c) return GED_ERROR_INVALID_PARAMS;
    if (ged_bridge_call(c->fd, GED_IO_DVFS_PROBE, &pid, sizeof(pid), &out, sizeof(out)) != 0)
        return GED_ERROR_FAIL;
    return out != 0 ? GED_ERROR_FAIL : 0;
}

/* Deliberately no-op: the vsync-offset sysfs knob is part of the DVFS policy. */
int ged_dvfs_set_vsync_offset(int offset) {
    (void)offset;
    return 0;
}

int ged_dvfs_um_return(void) {
    return 0;
}
int ged_notify_sw_vsync(void) {
    return 0;
}
int ged_boost_gpu_freq(void) {
    return 0;
}
int ged_boost_host_event(void) {
    return 0;
}
int ged_event_notify(void) {
    return 0;
}
int ged_vsync_notify(void) {
    return 0;
}
int ged_vsync_calibration(void) {
    return 0;
}

/* Returns the context's null-driver flag. */
int ged_check_null_driver_enable(void* ged) {
    struct ged_ctx* c = ged;

    return c ? c->null_driver : 0;
}

/* Properties are not read; the flag stays 0 (SPEC.md §9). */
int ged_update_null_driver_enable(void* ged) {
    struct ged_ctx* c = ged;

    return c ? c->null_driver : 0;
}
