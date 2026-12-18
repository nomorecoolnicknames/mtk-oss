// SPDX-License-Identifier: Apache-2.0
/*
 * Differential probe for the stub libraries.
 *
 *   probe <lib.so> <aed|mrdump|perf|perfstr>
 *
 * Loads the library, reports which imported symbols it exports (the list is
 * generated from the stock system tree by tools/stubs-extract.py), then calls
 * the getters, status functions and PerfService entry points with fixed
 * arguments and prints their return values. The stock library and the stub
 * run in the same emulated world, so their SYM/CALL/RET lines can be diffed.
 * Only calls that are safe in the sandbox are made; the report/RTT entry
 * points of libaed are checked for presence, not invoked with a live dump.
 *
 * The perfstr mode calls getPackName and strlen()s the result, which is how
 * libgas consumes it; returning -1 or NULL faults the caller.
 */
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "stubs_symbols.h"

typedef int (*intfn)(void);

static void* h;

static int report_symbols(const char* const* names, int count) {
    int i, present = 0;

    for (i = 0; i < count; i++) {
        int found = dlsym(h, names[i]) != NULL;
        printf("SYM %-40s %s\n", names[i], found ? "present" : "absent");
        if (found) present++;
    }
    printf("SYMS %d/%d\n", present, count);
    return present;
}

static void call_int(const char* name) {
    intfn f = (intfn)dlsym(h, name);
    printf("CALL %-39s %s\n", name, f ? "called" : "skipped");
    if (f) printf("RET %-40s %d\n", name, f());
}

static void run_aed(void) {
    void (*w)(char*, char*, int, char*, int);
    void (*e)(char*, char*, int, char*, int);

    report_symbols(stubs_libaed_imported_symbols, STUBS_LIBAED_IMPORTED_COUNT);
    w = (void (*)(char*, char*, int, char*, int))dlsym(h, "aee_system_warning");
    e = (void (*)(char*, char*, int, char*, int))dlsym(h, "aee_system_exception");
    if (w) {
        printf("CALL aee_system_warning\n");
        w((char*)"probe", (char*)"probe.c", 42, (char*)"value %d", 7);
    }
    if (e) {
        printf("CALL aee_system_exception\n");
        e((char*)"probe", (char*)"probe.c", 43, (char*)"value %d", 7);
    }
    call_int("aee_get_mode");
    call_int("aee_load_is_customer_built");
    call_int("aee_exception_running");
    call_int("aee_exception_running_64");
}

static void run_mrdump(void) {
    report_symbols(stubs_libmrdump_imported_symbols, STUBS_LIBMRDUMP_IMPORTED_COUNT);
    call_int("mrdump_status_get");
    call_int("mrdump_status_clear");
}

static void run_perf(void) {
    int i;

    report_symbols(stubs_libperfservicenative_imported_symbols,
                   STUBS_LIBPERFSERVICENATIVE_IMPORTED_COUNT);
    for (i = 0; i < STUBS_LIBPERFSERVICENATIVE_IMPORTED_COUNT; i++) {
        const char* name = stubs_libperfservicenative_imported_symbols[i];
        if (!strcmp(name, "PerfServiceNative_getPackName")) continue;
        call_int(name);
    }
}

static void run_perfstr(void) {
    const char* (*g)(void) = (const char* (*)(void))dlsym(h, "PerfServiceNative_getPackName");
    const char* s;

    printf("CALL PerfServiceNative_getPackName\n");
    if (!g) {
        printf("RETSTR skipped\n");
        return;
    }
    s = g();
    printf("RETSTR ptr=%s len=%d\n", s ? "set" : "null", s ? (int)strlen(s) : -1);
}

int main(int argc, char** argv) {
    const char* mode;

    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc != 3) {
        fprintf(stderr, "usage: probe <lib.so> <aed|mrdump|perf|perfstr>\n");
        return 2;
    }
    h = dlopen(argv[1], RTLD_NOW);
    if (!h) {
        printf("DLOPEN %s failed: %s\n", argv[1], dlerror());
        return 1;
    }
    printf("DLOPEN %s ok\n", argv[1]);
    mode = argv[2];
    if (!strcmp(mode, "aed"))
        run_aed();
    else if (!strcmp(mode, "mrdump"))
        run_mrdump();
    else if (!strcmp(mode, "perf"))
        run_perf();
    else if (!strcmp(mode, "perfstr"))
        run_perfstr();
    else {
        fprintf(stderr, "probe: unknown mode %s\n", mode);
        dlclose(h);
        return 2;
    }
    dlclose(h);
    return 0;
}
