// SPDX-License-Identifier: Apache-2.0
/*
 * libaed: stub of MediaTek's Android Exception Dump library.
 *
 * Callers in the image import these symbols (SPEC.md sections 1 and 2). The
 * replacement exports the same set, returns the values the stock library
 * returns for the getters, and does not write a dump, start a debugger or
 * touch a kernel node. The report and RTT entry points log one line and
 * return; the getters read stubs.conf with the platform defaults from
 * stubs_kernel.h (CONFIG.md).
 */
#include <stdarg.h>
#include <stdio.h>

#include "mtkoss_config.h"
#include "stubs_kernel.h"

#define AED_LOG(...) fprintf(stderr, "libaed(stub): " __VA_ARGS__)

static int config_int(const char* key, int def) {
    struct mtkoss_config* cfg = mtkoss_config_load("stubs");
    int value = (int)mtkoss_config_int(cfg, key, def);

    mtkoss_config_free(cfg);
    return value;
}

/* The stock functions are variadic and void; they forward to an internal
 * report routine that needs the AED driver, which no replacement needs. */
void aee_system_warning(char* module, char* file, int line, char* fmt, ...) {
    (void)fmt;
    AED_LOG("warning %s:%d from %s\n", file ? file : "?", line, module ? module : "(null)");
}

void aee_system_exception(char* module, char* file, int line, char* fmt, ...) {
    (void)fmt;
    AED_LOG("exception %s:%d from %s\n", file ? file : "?", line, module ? module : "(null)");
}

void aee_modem_warning(char* module, char* file, int line, char* fmt, ...) {
    (void)fmt;
    AED_LOG("modem warning %s:%d from %s\n", file ? file : "?", line, module ? module : "(null)");
}

void aee_system_report_JNI(void) {
    AED_LOG("system_report_JNI ignored\n");
}

void aee_aed_raise_exception(void) {
    AED_LOG("raise_exception ignored\n");
}

/* The stock returns -1 (measured) while it looks for the debuggerd pipe and
 * the AED state; -1 is also the value that keeps the exceptionlog callers on
 * their error branch (SPEC.md section 2). */
int aee_exception_running(void) {
    return -1;
}

int aee_exception_running_64(void) {
    return -1;
}

/* Stock reads persist.mtk.aee.mode and maps it; 4 is the measured value for
 * the default ("0"). The resulting value is a phone setting (CONFIG.md). */
int aee_get_mode(void) {
    return config_int("aee_mode", STUBS_DEFAULT_AEE_MODE);
}

/* Stock returned 1 on the reference build; the value only gates extra dump
 * detail. */
int aee_load_is_customer_built(void) {
    return config_int("aee_customer_built", STUBS_DEFAULT_AEE_CUSTOMER_BUILT);
}

int rtt_dump_backtrace(int pid) {
    (void)pid;
    AED_LOG("rtt_dump_backtrace ignored\n");
    return 0;
}

int rtt_dump_all_backtrace(void) {
    AED_LOG("rtt_dump_all_backtrace ignored\n");
    return 0;
}

int rtt_dump_all_backtrace_by_name(void* name) {
    (void)name;
    AED_LOG("rtt_dump_all_backtrace_by_name ignored\n");
    return 0;
}
