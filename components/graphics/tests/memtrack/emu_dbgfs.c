// SPDX-License-Identifier: Apache-2.0
/*
 * LD_PRELOAD stand-in for the two debugfs sources memtrack reads: the Mali
 * gpu_memory file and the ION clients directory. Contents are built with the
 * kernel format strings in platform/mt6735-k3.18/graphics_memtrack.h.
 * Scenarios (GRAPHICS_MT_SCENARIO): kernel, named, missing.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "graphics_config.h"
#include "graphics_memtrack.h"
#include "mtkoss_config.h"

/* Paths read from graphics.conf with the same defaults as memtrack itself. */
static struct mtkoss_config* g_cfg;
static char g_ion_dir[512];
static char g_mali_gpu[512];

static int path_base_len(const char* path, const char* dir) {
    size_t n = strlen(dir);

    while (n > 0 && dir[n - 1] == '/') n--;
    if (n == 0 || strncmp(path, dir, n) != 0) return -1;
    if (path[n] == '\0') return (int)n;
    if (path[n] == '/') return (int)(n + 1);
    return -1;
}

static int is_ion_dir(const char* path) {
    int n = path ? path_base_len(path, g_ion_dir) : -1;

    if (n < 0) return 0;
    return path[n] == '\0';
}

static const char* ion_entry_name(const char* path) {
    int n;

    if (!path) return NULL;
    n = path_base_len(path, g_ion_dir);
    if (n <= 0 || path[n - 1] != '/') return NULL;
    return path + n;
}

static void load_paths(void) {
    const char* v;
    size_t n;

    g_cfg = mtkoss_config_load(GRAPHICS_CONFIG_NAME);
    v = mtkoss_config_str(g_cfg, GRAPHICS_CFG_MEMTRACK_ION_CLIENTS_DIR,
                          GRAPHICS_DEFAULT_MEMTRACK_ION_CLIENTS_DIR);
    snprintf(g_ion_dir, sizeof(g_ion_dir), "%s", v ? v : "");
    n = strlen(g_ion_dir);
    if (n + 1 < sizeof(g_ion_dir) && (n == 0 || g_ion_dir[n - 1] != '/')) {
        g_ion_dir[n] = '/';
        g_ion_dir[n + 1] = '\0';
    }
    v = mtkoss_config_str(g_cfg, GRAPHICS_CFG_MEMTRACK_GPU_MEMORY,
                          GRAPHICS_DEFAULT_MEMTRACK_GPU_MEMORY);
    snprintf(g_mali_gpu, sizeof(g_mali_gpu), "%s", v ? v : "");
}

/* ---- logging ----------------------------------------------------------- */

static int g_logfd = -1;

static void lg(const char* fmt, ...) {
    char buf[2048];
    int n;
    va_list ap;

    if (g_logfd < 0) return;
    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf) - 2, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof(buf) - 2) n = (int)sizeof(buf) - 2;
    buf[n++] = '\n';
    if (write(g_logfd, buf, n) < 0) { /* nothing useful to do */
    }
}

/* Render a string with its control characters visible, so that a line read
 * with fgets (which keeps the newline) stays one line in the log as well. */
static const char* vis(const char* s) {
    static char out[4][1400];
    static int idx;
    char* o = out[idx++ & 3];
    size_t i = 0;

    while (*s && i < sizeof(out[0]) - 6) {
        unsigned char c = (unsigned char)*s++;
        if (c == '\n') {
            o[i++] = '\\';
            o[i++] = 'n';
        } else if (c == '\t') {
            o[i++] = '\\';
            o[i++] = 't';
        } else if (c == '\\') {
            o[i++] = '\\';
            o[i++] = '\\';
        } else if (c < 32 || c > 126) {
            i += (size_t)snprintf(o + i, 6, "\\x%02x", c);
        } else
            o[i++] = (char)c;
    }
    o[i] = '\0';
    return o;
}

/* ---- the emulated tree ------------------------------------------------- */

#define MAXNAMES 12
#define MAXTEXT 2048

struct ent {
    char name[32];
    char text[MAXTEXT];
    int deny; /* the entry exists in the directory but opening it fails EACCES */
};

static struct ent g_ents[MAXNAMES];
static int g_nents;
static char g_gpu[MAXTEXT];
static int g_missing;

struct handle {
    int pid;
    unsigned size;
    int handle_count;
};

/* Per client file: the handles the kernel would list, then the totals the
 * kernel prints. Both are rendered with the kernel's format strings. */
static size_t emit(char* dst, size_t off, const char* fmt, ...) {
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(dst + off, MAXTEXT - off, fmt, ap);
    va_end(ap);
    return n > 0 ? off + (size_t)n : off;
}

static void build_ion(struct ent* e, const char* name, const struct handle* h, int nh,
                      const char* line_fmt) {
    /* the kernel prints two %p fields; fixed strings here so that the log does
     * not depend on where this program happens to be mapped */
    static const char *p1 = "c0ffee00", *p2 = "c0ffee10";
    unsigned total = 0;
    size_t off = 0;
    int i;

    snprintf(e->name, sizeof(e->name), "%s", name);
    off = emit(e->text, 0, MTK_ION_CLIENT_HEADER_FMT, "heap_name", "pid", "size", "handle_count",
               "handle", "buffer");
    for (i = 0; i < nh; i++) {
        off = emit(e->text, off, line_fmt, "ion_mm_heap", h[i].pid, (size_t)h[i].size,
                   h[i].handle_count, p1, p2);
        if (h[i].handle_count != 0) total += h[i].size / (unsigned)h[i].handle_count;
    }
    off = emit(e->text, off, "----------------------------------------------------\n");
    off = emit(e->text, off, MTK_ION_CLIENT_TOTAL_HEADER_FMT, "heap_name", "size_in_bytes");
    emit(e->text, off, MTK_ION_CLIENT_TOTAL_FMT, "ion_mm_heap", (size_t)total);
}

static void build_gpu(void) {
    size_t off = 0;

    /* the device line does not start with a space, so the stock module's
     * "line[0] == ' ' && line[1] == ' '" pre-check must reject it */
    off = emit(g_gpu, off, MTK_MALI_GPU_MEMORY_DEVICE_FMT, "mali0", 1234u);
    /* two contexts of pid 1234: the stock module overwrites, it does not sum */
    /* %p is rendered as a fixed string so the log has no addresses. */
    off = emit(g_gpu, off, "  %s-0x%s %10u %10u\n", "kctx", "deadbeef", 12u, 1234u);
    /* a field that is not a number: sscanf returns 1, the line is skipped */
    off = emit(g_gpu, off, "  %s-0x%s %10s %10u\n", "kctx", "deadbeee", "----", 1234u);
    /* only one leading space: rejected by the pre-check even though sscanf
     * would accept it */
    off = emit(g_gpu, off, " %s-0x%s %10u %10u\n", "kctx", "deadbeed", 99u, 1234u);
    off = emit(g_gpu, off, "  %s-0x%s %10u %10u\n", "kctx", "cafe0001", 5u, 5678u);
    off = emit(g_gpu, off, "  %s-0x%s %10u %10u\n", "kctx", "cafe0002", 31u, 1234u);
    /* 1048576 pages << 12 overflows a 32-bit size_t to 0 */
    off = emit(g_gpu, off, "  %s-0x%s %10u %10u\n", "kctx", "cafe0003", 1048576u, 4242u);
    /* pid 0 (kernel threads) is present, so "pid 0 means everybody" can be
     * tested: the stock module treats 0 as an ordinary pid */
    off = emit(g_gpu, off, "  %s-0x%s %10u %10u\n", "kctx", "cafe0004", 9u, 0u);
    emit(g_gpu, off, "  %s-0x%s %10s %10u\n", "kctx", "cafe0005", "x", 1234u);
}

static void add_client(const char* name, const struct handle* h, int nh, const char* fmt) {
    if (g_nents >= MAXNAMES) return;
    build_ion(&g_ents[g_nents++], name, h, nh, fmt);
}

static void select_scenario(const char* s) {
    static const struct handle k1234_0[] = {{1234, 12288, 3}, {1234, 8192, 1}, {1234, 4096, 2}};
    static const struct handle k1234_1[] = {{1234, 16384, 8}};
    static const struct handle k4242[] = {{4242, 1000, 4096}, {4242, 1000, 0}};
    static const struct handle k5678[] = {{5678, 2048, 2}};
    static const struct handle k9876[] = {{9876, 3072, 0}};
    static const struct handle k0[] = {{0, 5120, 1}};
    static const struct handle kother[] = {{1234, 6144, 1}};
    /* The two pointer fields are fixed strings so the log has no addresses. */
    const char* blank = "%16.s %3d %8zu %3d %8s %8s.\n";
    const char* named = "%16s %3d %8zu %3d %8s %8s.\n";

    g_nents = 0;
    g_missing = 0;
    if (s == NULL) s = "kernel";
    if (!strcmp(s, "missing")) {
        g_missing = 1;
        g_gpu[0] = '\0';
        return;
    }
    if (strcmp(s, "kernel") && strcmp(s, "named")) {
        lg("ME bad scenario %s, using kernel", s);
        s = "kernel";
    }
    build_gpu();
    if (!strcmp(s, "named")) {
        /* the same clients, as a kernel with "%16s" would print them */
        const char* f = named;
        add_client("1234-0", k1234_0, 3, f);
        add_client("1234-1", k1234_1, 1, f);
        add_client("4242-0", k4242, 2, f);
        add_client("0-0", k0, 1, f);
        return;
    }
    add_client("1234-0", k1234_0, 3, blank);
    add_client("1234-1", k1234_1, 1, blank);
    add_client("4242-0", k4242, 2, blank);
    add_client("5678-0", k5678, 1, blank);
    add_client("9876-0", k9876, 1, blank);
    add_client("0-0", k0, 1, blank);
    /* a kernel-side client whose name does not start with a number */
    add_client("mali-0", kother, 1, blank);
    /* present in the directory but not readable: the stock module's per-client error
     * path (log at ERROR, return -errno) instead of a silent zero */
    add_client("5555-0", k0, 1, blank);
    g_ents[g_nents - 1].deny = 1;
}

/* ---- fake FILE and DIR ------------------------------------------------ */

#define F_MAGIC 0x4d543046u /* "MT0F" */
struct fake_file {
    unsigned magic;
    const char* text;
    size_t pos;
    /* A copy, not the caller's pointer: the stock module reuses the buffer it built the
     * path in for the sscanf("%s ...") token, so a logged pointer would change
     * under us. The log is about which file was opened, not about where the
     * caller kept its name. */
    char path[256];
};

#define D_MAGIC 0x4d543044u /* "MT0D" */
struct fake_dir {
    unsigned magic;
    int idx; /* -1 = ".", -2 = "..", >= 0 = an entry */
};

static const struct ent* find_ent(const char* name) {
    int i;
    for (i = 0; i < g_nents; i++)
        if (!strcmp(g_ents[i].name, name)) return &g_ents[i];
    return NULL;
}

/* ---- interposed stdio ------------------------------------------------- */

FILE* fopen(const char* path, const char* mode) {
    static FILE* (*real)(const char*, const char*);
    const struct ent* e = NULL;
    struct fake_file* f;
    const char* text = NULL;
    const char* name;

    if (!real) real = (FILE * (*)(const char*, const char*)) dlsym(RTLD_NEXT, "fopen");
    if (path == NULL || mode == NULL) {
        errno = EINVAL;
        return NULL;
    }
    if (path && !strcmp(path, g_mali_gpu)) {
        if (g_missing) {
            lg("ME fopen %s -> ENOENT", path);
            errno = ENOENT;
            return NULL;
        }
        text = g_gpu;
    } else if ((name = ion_entry_name(path)) != NULL) {
        e = find_ent(name);
        if (e == NULL) {
            lg("ME fopen %s -> ENOENT", vis(path));
            errno = ENOENT;
            return NULL;
        }
        if (e->deny) {
            lg("ME fopen %s -> EACCES", vis(path));
            errno = EACCES;
            return NULL;
        }
        text = e->text;
    } else {
        lg("ME fopen %s -> passthrough", vis(path));
        return real(path, mode);
    }
    /* "r", "re", "rb": anything that starts with 'r' reads the same bytes, so
     * the mode is logged and compared rather than policed. A write mode would
     * not be a debugfs reader at all and is refused. */
    if (mode[0] != 'r') {
        lg("ME fopen %s mode=%s -> EINVAL", vis(path), mode);
        errno = EINVAL;
        return NULL;
    }
    f = (struct fake_file*)calloc(1, sizeof(*f));
    if (f == NULL) {
        errno = ENOMEM;
        return NULL;
    }
    f->magic = F_MAGIC;
    f->text = text;
    snprintf(f->path, sizeof(f->path), "%s", path);
    lg("ME fopen %s mode=%s -> ok", path, mode);
    return (FILE*)f;
}

char* fgets(char* buf, int size, FILE* fp) {
    struct fake_file* f = (struct fake_file*)fp;
    const char* nl;
    size_t len;

    if (f == NULL || f->magic != F_MAGIC) {
        static char* (*real)(char*, int, FILE*);
        if (!real) real = (char* (*)(char*, int, FILE*))dlsym(RTLD_NEXT, "fgets");
        return real(buf, size, fp);
    }
    if (size < 2 || f->text[f->pos] == '\0') {
        lg("ME fgets %s -> EOF", f->path);
        return NULL;
    }
    nl = strchr(f->text + f->pos, '\n');
    len = nl ? (size_t)(nl - (f->text + f->pos)) + 1 : strlen(f->text + f->pos);
    if (len > (size_t)(size - 1)) len = (size_t)(size - 1);
    memcpy(buf, f->text + f->pos, len);
    buf[len] = '\0';
    f->pos += len;
    lg("ME fgets %s -> %s", f->path, vis(buf));
    return buf;
}

int fclose(FILE* fp) {
    struct fake_file* f = (struct fake_file*)fp;

    if (f == NULL || f->magic != F_MAGIC) {
        static int (*real)(FILE*);
        if (!real) real = (int (*)(FILE*))dlsym(RTLD_NEXT, "fclose");
        return real(fp);
    }
    lg("ME fclose %s", f->path);
    f->magic = 0;
    free(f);
    return 0;
}

DIR* opendir(const char* path) {
    static DIR* (*real)(const char*);
    struct fake_dir* d;

    if (!real) real = (DIR * (*)(const char*)) dlsym(RTLD_NEXT, "opendir");
    if (path == NULL || !is_ion_dir(path)) {
        lg("ME opendir %s -> passthrough", vis(path ? path : "(null)"));
        return real(path);
    }
    if (g_missing) {
        lg("ME opendir %s -> ENOENT", path);
        errno = ENOENT;
        return NULL;
    }
    d = (struct fake_dir*)calloc(1, sizeof(*d));
    if (d == NULL) {
        errno = ENOMEM;
        return NULL;
    }
    d->magic = D_MAGIC;
    d->idx = -1;
    lg("ME opendir %s -> ok", path);
    return (DIR*)d;
}

struct dirent* readdir(DIR* dp) {
    static struct dirent de;
    static struct dirent* (*real)(DIR*);
    struct fake_dir* d = (struct fake_dir*)dp;

    if (d == NULL || d->magic != D_MAGIC) {
        if (!real) real = (struct dirent * (*)(DIR*)) dlsym(RTLD_NEXT, "readdir");
        return real(dp);
    }
    memset(&de, 0, sizeof(de));
    if (d->idx == -1) {
        strcpy(de.d_name, ".");
        d->idx = -2;
    } else if (d->idx == -2) {
        strcpy(de.d_name, "..");
        d->idx = 0;
    } else {
        if (d->idx >= g_nents) {
            lg("ME readdir -> NULL");
            return NULL;
        }
        snprintf(de.d_name, sizeof(de.d_name), "%s", g_ents[d->idx].name);
        d->idx++;
    }
    lg("ME readdir -> %s", de.d_name);
    return &de;
}

int closedir(DIR* dp) {
    static int (*real)(DIR*);
    struct fake_dir* d = (struct fake_dir*)dp;

    if (d == NULL || d->magic != D_MAGIC) {
        if (!real) real = (int (*)(DIR*))dlsym(RTLD_NEXT, "closedir");
        return real(dp);
    }
    d->magic = 0;
    free(d);
    lg("ME closedir");
    return 0;
}

/* ---- interposed liblog ------------------------------------------------ */

int __android_log_print(int prio, const char* tag, const char* fmt, ...) {
    char msg[1024];
    va_list ap;

    va_start(ap, fmt);
    if (fmt)
        vsnprintf(msg, sizeof(msg), fmt, ap);
    else
        msg[0] = '\0';
    va_end(ap);
    lg("ME log prio=%d tag=%s msg=%s", prio, tag ? tag : "(null)", vis(msg));
    return 0;
}

/* ---- init ------------------------------------------------------------- */

__attribute__((constructor)) static void emu_init(void) {
    const char* p = getenv("GRAPHICS_MT_LOG");
    const char* s;

    if (p && *p) g_logfd = open(p, O_WRONLY | O_CREAT | O_APPEND, 0644);
    load_paths();
    s = getenv("GRAPHICS_MT_SCENARIO");
    select_scenario(s);
    lg("ME scenario %s", s ? s : "kernel");
}
