// SPDX-License-Identifier: Apache-2.0
/*
 * Resolve NVM_CheckData_OneFile by name and call it in two scenarios: AllMap
 * absent, and AllMap/AllFile present with a bad checksum.  Exit 3 if missing.
 */
#include <dlfcn.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "nvram_platform.h"

/* Arguments are passed through as NULL; the restore loop is not reached. */
typedef int (*checkdata_fn)(void*, void*);

int main(int argc, char** argv) {
    const char* scen = argc > 2 ? argv[2] : "nomap";
    void* h;
    checkdata_fn fn;
    int r;

    if (argc < 2) {
        fprintf(stderr, "usage: t_checkdata <libnvram.so> [nomap|badsum]\n");
        return 2;
    }
    h = dlopen(argv[1], RTLD_NOW);
    if (h == NULL) {
        printf("dlopen failed: %s\n", dlerror());
        return 2;
    }
    dlerror();
    fn = (checkdata_fn)dlsym(h, "NVM_CheckData_OneFile");
    if (fn == NULL) {
        printf("MISSING NVM_CheckData_OneFile\n");
        return 3;
    }
    printf("resolved NVM_CheckData_OneFile at %p\n", (void*)fn);

    if (strcmp(scen, "badsum") == 0) {
        int map[3] = {0x12345678, 0, 0};
        int file[16];
        int fd;

        memset(file, 0, sizeof file);
        fd = open(NVRAM_DATA_ALLMAP, O_WRONLY | O_CREAT | O_TRUNC, 0660);
        if (fd >= 0) {
            if (write(fd, map, sizeof map) != (ssize_t)sizeof map)
                printf("short write on AllMap\n");
            close(fd);
        }
        fd = open(NVRAM_DATA_ALLFILE, O_WRONLY | O_CREAT | O_TRUNC, 0660);
        if (fd >= 0) {
            if (write(fd, file, sizeof file) != (ssize_t)sizeof file)
                printf("short write on AllFile\n");
            close(fd);
        }
    }

    r = fn(NULL, NULL);
    printf("NVM_CheckData_OneFile -> %d\n", r);
    return 0;
}
