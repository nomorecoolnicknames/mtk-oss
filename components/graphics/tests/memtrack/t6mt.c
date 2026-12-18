// SPDX-License-Identifier: Apache-2.0
/*
 * Differential driver for the memtrack HAL: dlopens one module, checks its
 * metadata, then calls getMemory() for a fixed matrix of pids, types and
 * record-buffer sizes, printing every answer and record word.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <hardware/hardware.h>
#include <hardware/memtrack.h>

#define MAX_RECORDS 8

static int g_fail;

static void print_record(int i, const struct memtrack_record* r) {
    printf("   rec%d size=%llu flags=0x%08x\n", i, (unsigned long long)r->size_in_bytes, r->flags);
}

int main(int argc, char** argv) {
    void* h;
    const memtrack_module_t* m;
    static const int pids[] = {0, 1, 1234, 5678, 4242, 5555, 9876, 9999, -1, 2147483647};
    static const int types[] = {-1, 0, 1, 2, 3, 4, 5};
    static const size_t nrs[] = {0, 1, 2, 8};
    size_t pi, ti, ni;

    if (argc != 2) {
        fprintf(stderr, "usage: %s <memtrack.so>\n", argv[0]);
        return 2;
    }
    h = dlopen(argv[1], RTLD_NOW);
    if (h == NULL) {
        printf("DLOPEN failed: %s\n", dlerror());
        return 2;
    }
    m = (const memtrack_module_t*)dlsym(h, HAL_MODULE_INFO_SYM_AS_STR);
    if (m == NULL) {
        printf("DLSYM %s failed: %s\n", HAL_MODULE_INFO_SYM_AS_STR, dlerror());
        return 2;
    }

    printf("MODULE tag=0x%08x api=0x%04x hal=0x%04x id=%s\n", m->common.tag,
           m->common.module_api_version, m->common.hal_api_version,
           m->common.id ? m->common.id : "(null)");
    printf("MODULE name=%s\n", m->common.name ? m->common.name : "(null)");
    printf("MODULE author=%s\n", m->common.author ? m->common.author : "(null)");
    printf("MODULE methods=%s open=%s\n", m->common.methods ? "set" : "NULL",
           (m->common.methods && m->common.methods->open) ? "set" : "NULL");
    printf("MODULE init=%s getMemory=%s\n", m->init ? "set" : "NULL",
           m->getMemory ? "set" : "NULL");
    if (m->init) printf("INIT ret=%d\n", m->init(m));
    if (m->init) printf("INIT ret=%d\n", m->init(m)); /* second call, as hw_get_module users do */

    for (ti = 0; ti < sizeof(types) / sizeof(types[0]); ti++) {
        for (pi = 0; pi < sizeof(pids) / sizeof(pids[0]); pi++) {
            for (ni = 0; ni < sizeof(nrs) / sizeof(nrs[0]); ni++) {
                struct memtrack_record records[MAX_RECORDS];
                size_t num = nrs[ni];
                size_t in = num;
                struct memtrack_record* rp = NULL;
                int ret;
                int i;

                memset(records, 0xa5, sizeof(records));
                if (num != 0) rp = records;
                ret = m->getMemory(m, (pid_t)pids[pi], types[ti], rp, &num);
                printf("GET type=%d pid=%d nrin=%u -> ret=%d nrout=%u\n", types[ti], pids[pi],
                       (unsigned)in, ret, (unsigned)num);
                if (rp == NULL) {
                    printf("   recs=NULL\n");
                } else {
                    for (i = 0; i < MAX_RECORDS; i++) print_record(i, &records[i]);
                }
            }
        }
    }

    dlclose(h);
    return g_fail;
}
