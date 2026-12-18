// SPDX-License-Identifier: Apache-2.0
/*
 * Drives the stock fuel-gauge library the way the stock fuelgauged daemon
 * does: dlopen() the library, resolve the setup symbol from the generated
 * stock symbol table, call it once and report the return value.  On the
 * reference kernel the call blocks after the socket fails, so the alarm set
 * by PROBE_ALARM ends the process; the trace carries what crossed the kernel
 * boundary before that.
 *
 *   harness <libfgauge.so>
 */

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "fgauge_stock_symbols.h"

int main(int argc, char** argv) {
    void* h;
    int (*setup)(void);
    int ret;

    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc < 2) {
        fprintf(stderr, "usage: %s <libfgauge.so>\n", argv[0]);
        return 2;
    }
    if (getenv("PROBE_ALARM")) alarm((unsigned)atoi(getenv("PROBE_ALARM")));

    h = dlopen(argv[1], RTLD_NOW);
    if (!h) {
        printf("RESULT dlopen failed: %s\n", dlerror());
        return 1;
    }
    setup = (int (*)(void))dlsym(h, FGAUGE_STOCK_SETUP_SYMBOL);
    if (!setup) {
        printf("RESULT no %s\n", FGAUGE_STOCK_SETUP_SYMBOL);
        return 1;
    }
    printf("CALL %s\n", FGAUGE_STOCK_SETUP_SYMBOL);
    ret = setup();
    printf("RESULT %s ret=%d\n", FGAUGE_STOCK_SETUP_SYMBOL, ret);
    return 0;
}
