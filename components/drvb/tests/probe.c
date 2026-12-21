// SPDX-License-Identifier: Apache-2.0
/*
 * Dynamic probe for libmtk_drvb.so (components/drvb tests).
 *
 * Loads a given libmtk_drvb.so (stock or open replacement) with dlopen,
 * resolves one exported function and calls it with up to four argument
 * words taken from the command line.  The call runs in a forked child so
 * that a library that exits or crashes on a bad check (the stock one does
 * both, see SPEC.md) is reported instead of taking the probe down.
 *
 * Usage:
 *   probe <libpath> <function> [arg0 [arg1 [arg2 [arg3]]]]
 *
 * Argument forms:
 *   0x1234 / 1234      that u32 value in the argument register
 *   buf:<n>            pointer to n zeroed bytes
 *   buf:<n>:<hex>      pointer to n bytes, filled from hex, rest zero
 *   str:<text>         pointer to a NUL-terminated copy of <text>
 *   rel:<k>:<off>      pointer to argument <k>'s buffer plus <off> bytes
 *                      (off may be negative); <k> must name an earlier
 *                      buf:/str: argument
 *
 * Output (stdout, line based, meant to be diffed):
 *   PROBE call <function>(<args as given>)
 *   ... shim log lines, if LD_PRELOAD is in use ...
 *   PROBE ret=0x<8 hex>          the function returned
 *   PROBE status exit=<n>        the child exited with status n
 *   PROBE status signal=<n>      the child died with signal n
 */
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

struct arg {
    uint32_t word;      /* value to put in the register */
    char desc[64];     /* human readable form for the log */
    void* buf;         /* owned buffer, freed never (short lived) */
    size_t buflen;
};

static int hexval(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static size_t unhex(const char* hex, unsigned char* out, size_t cap) {
    size_t n = 0;
    while (hex[0] && hex[1] && n < cap) {
        int hi = hexval(hex[0]), lo = hexval(hex[1]);
        if (hi < 0 || lo < 0) break;
        out[n++] = (unsigned char)((hi << 4) | lo);
        hex += 2;
    }
    return n;
}

static void parse_arg(const char* s, struct arg* a) {
    memset(a, 0, sizeof(*a));
    if (!strncmp(s, "rel:", 4)) {
        /* resolved in a second pass, see resolve_rel() */
        a->word = 0xffffffff;
        snprintf(a->desc, sizeof(a->desc), "%s", s);
    } else if (!strncmp(s, "buf:", 4)) {
        const char* p = s + 4;
        size_t n = (size_t)strtoul(p, (char**)&p, 0);
        if (*p == ':') p++;
        unsigned char* b = calloc(1, n ? n : 1);
        if (*p) unhex(p, b, n);
        a->buf = b;
        a->buflen = n ? n : 1;
        a->word = (uint32_t)(uintptr_t)b;
        snprintf(a->desc, sizeof(a->desc), "buf:%zu", n);
    } else if (!strncmp(s, "str:", 4)) {
        char* b = strdup(s + 4);
        a->buf = b;
        a->buflen = strlen(s + 4) + 1;
        a->word = (uint32_t)(uintptr_t)b;
        snprintf(a->desc, sizeof(a->desc), "str:%s", s + 4);
    } else {
        a->word = (uint32_t)strtoul(s, NULL, 0);
        snprintf(a->desc, sizeof(a->desc), "0x%08x", a->word);
    }
}

static void resolve_rel(struct arg* args, int nargs) {
    int i;
    for (i = 0; i < nargs && i < 4; i++) {
        if (args[i].word != 0xffffffff) continue;
        int k = 0, off = 0;
        if (sscanf(args[i].desc, "rel:%d:%d", &k, &off) != 2 ||
            k < 0 || k >= i || !args[k].buf) {
            fprintf(stderr, "probe: bad rel: argument '%s'\n", args[i].desc);
            exit(2);
        }
        args[i].word = (uint32_t)(uintptr_t)args[k].buf + off;
        snprintf(args[i].desc, sizeof(args[i].desc), "rel:%d:%d", k, off);
    }
}

typedef uint32_t (*fn4_t)(uint32_t, uint32_t, uint32_t, uint32_t);

static void run_child(const char* libpath, const char* func,
                      struct arg* args, int nargs) {
    void* h = dlopen(libpath, RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        printf("PROBE dlopen failed: %s\n", dlerror());
        fflush(stdout);
        _exit(2);
    }
    dlerror();
    fn4_t fn = (fn4_t)dlsym(h, func);
    const char* err = dlerror();
    if (err || !fn) {
        printf("PROBE dlsym failed: %s\n", err ? err : "null symbol");
        fflush(stdout);
        _exit(3);
    }
    uint32_t w[4] = {0, 0, 0, 0};
    int i;
    for (i = 0; i < nargs && i < 4; i++) w[i] = args[i].word;
    printf("PROBE call %s(", func);
    for (i = 0; i < nargs && i < 4; i++)
        printf("%s%s", i ? ", " : "", args[i].desc);
    printf(")\n");
    fflush(stdout);
    uint32_t ret = fn(w[0], w[1], w[2], w[3]);
    /* dump any buffer arguments: the library may fill them in */
    for (i = 0; i < nargs && i < 4; i++) {
        if (!args[i].buf) continue;
        unsigned char* b = args[i].buf;
        size_t n = args[i].buflen < 260 ? args[i].buflen : 260, j;
        printf("PROBE buf%d=", i);
        for (j = 0; j < n; j++) printf("%02x", b[j]);
        printf("\n");
    }
    printf("PROBE ret=0x%08x\n", ret);
    fflush(stdout);
    _exit(0);
}

int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: probe <libpath> <function> [args...]\n");
        return 2;
    }
    struct arg args[4];
    int nargs = argc - 3;
    if (nargs > 4) nargs = 4;
    int i;
    for (i = 0; i < nargs; i++) parse_arg(argv[3 + i], &args[i]);
    resolve_rel(args, nargs);

    pid_t pid = fork();
    if (pid == 0) {
        run_child(argv[1], argv[2], args, nargs);
        _exit(127);
    }
    int st = 0;
    if (waitpid(pid, &st, 0) < 0) {
        perror("waitpid");
        return 2;
    }
    if (WIFSIGNALED(st))
        printf("PROBE status signal=%d\n", WTERMSIG(st));
    else if (WIFEXITED(st))
        printf("PROBE status exit=%d\n", WEXITSTATUS(st));
    else
        printf("PROBE status other=0x%x\n", st);
    fflush(stdout);
    return 0;
}
