// SPDX-License-Identifier: Apache-2.0
/*
 * libperfservicenative: stub of MediaTek's PerfService client library.
 *
 * The stock library is a binder proxy to the PerfService framework service
 * (SPEC.md section 4). The functions return 0, which keeps the callers on
 * their "no handle / no hint" path; getPackName returns a static empty string
 * because libgas passes its return value to String16(char const*) and never
 * writes through an argument. No binder transaction or file is touched.
 */
#include <stdio.h>

#include "stubs_kernel.h"

#define PS_LOG(...) fprintf(stderr, "libperfservicenative(stub): " __VA_ARGS__)

int PerfServiceNative_userEnable(void) {
    return 0;
}

int PerfServiceNative_userDisable(void) {
    return 0;
}

int PerfServiceNative_userReg(void) {
    return 0;
}

int PerfServiceNative_userUnreg(void) {
    return 0;
}

int PerfServiceNative_userRegScn(void) {
    return 0;
}

int PerfServiceNative_userUnregScn(void) {
    return 0;
}

int PerfServiceNative_userRegScnConfig(void) {
    return 0;
}

int PerfServiceNative_userRegBigLittle(void) {
    return 0;
}

int PerfServiceNative_notifyDisplayType(void) {
    PS_LOG("notifyDisplayType ignored\n");
    return 0;
}

/* The caller uses this as a char const*; returning NULL or -1 would fault in
 * String16(char const*) (SPEC.md section 4). */
const char* PerfServiceNative_getPackName(void) {
    PS_LOG("getPackName: %s unavailable, empty name\n", STUBS_PERF_SERVICE_NAME);
    return "";
}
