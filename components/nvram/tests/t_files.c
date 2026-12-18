// SPDX-License-Identifier: Apache-2.0
/*
 * Drive one libnvram.so over a populated tree:
 *   t_files <lib.so> get|put <lid>[,<lid>...] | ver | write <lid>
 * The script compares handles/geometry and hashes the files before and after.
 */
#include <dlfcn.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    int iFileDesc;
    int ifile_lid;
    unsigned char bIsRead;
} F_ID;

/* Same layout as F_INFO in include/nvram.h, which is MTK's. */
typedef struct {
    char cFileVer[4];
    char cFileName[70];
    int i4RecSize;
    int i4RecNum;
    int i4MaxFileLid;
} F_INFO;

static int parse_lids(const char* spec, int* lids, int max) {
    int n = 0;
    const char* p = spec;
    while (*p && n < max) {
        lids[n++] = (int)strtol(p, (char**)&p, 0);
        if (*p == ',')
            p++;
        else
            break;
    }
    return n;
}

int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s <libnvram.so> get|put|ver|write ...\n", argv[0]);
        return 2;
    }
    setvbuf(stdout, NULL, _IONBF, 0);
    void* h = dlopen(argv[1], RTLD_NOW);
    if (!h) {
        printf("dlopen failed: %s\n", dlerror());
        return 1;
    }
    int (*p_init)(void) = dlsym(h, "NVM_Init");
    F_ID (*p_get)(int, int*, int*, int) = dlsym(h, "NVM_GetFileDesc");
    int (*p_close)(F_ID) = dlsym(h, "NVM_CloseFileDesc");
    int (*p_cmp)(int) = dlsym(h, "NVM_CmpFileVerNo");
    F_INFO (*p_info)(int) = (F_INFO(*)(int))dlsym(h, "NVM_ReadFileVerInfo");
    int (*p_check)(int, int) = dlsym(h, "NVM_CheckFileInfo");
    int (*p_checkver)(int) = dlsym(h, "NVM_CheckVerFile");
    const char* cmd = argv[2];

    printf("init=%d\n", p_init ? p_init() : -999);

    if (strcmp(cmd, "ver") == 0) {
        if (p_checkver) printf("CheckVerFile=%d\n", p_checkver(1));
        for (int lid = 0; lid < 74; lid++) {
            int cmp = p_cmp ? p_cmp(lid) : -1;
            printf("lid=%d cmp=%d", lid, cmp);
            if (p_info) {
                F_INFO i = p_info(lid);
                printf(" info=\"%s\" ver=%02x%02x%02x%02x size=%d num=%d max=%d", i.cFileName,
                       i.cFileVer[0], i.cFileVer[1], i.cFileVer[2], i.cFileVer[3], i.i4RecSize,
                       i.i4RecNum, i.i4MaxFileLid);
            }
            printf("\n");
        }
        if (p_check) printf("CheckFileInfo(1,0)=%d\n", p_check(1, 0));
        printf("done\n");
        return 0;
    }

    int lids[128];
    int nlid = argc > 3 ? parse_lids(argv[3], lids, 128) : 0;
    int isWrite = strcmp(cmd, "put") == 0 || strcmp(cmd, "write") == 0;
    for (int i = 0; i < nlid; i++) {
        int rs = -1, rn = -1;
        F_ID id = {0, 0, 0};
        if (p_get) id = p_get(lids[i], &rs, &rn, isWrite ? 0 : 1);
        printf("%s lid=%d fd=%d recsize=%d recnum=%d\n", isWrite ? "put" : "get", lids[i],
               id.iFileDesc, rs, rn);
        if (id.iFileDesc >= 0) {
            if (strcmp(cmd, "write") == 0) {
                unsigned char b[64];
                for (int k = 0; k < 64; k++) b[k] = (unsigned char)(0xa5 + k);
                ssize_t w = write(id.iFileDesc, b, rs > 0 && rs < 64 ? rs : 64);
                printf("  write=%zd\n", w);
            }
            unsigned char head[8] = {0};
            ssize_t n = pread(id.iFileDesc, head, sizeof head, 0);
            printf("  first=%02x%02x%02x%02x%02x%02x%02x%02x n=%zd\n", head[0], head[1], head[2],
                   head[3], head[4], head[5], head[6], head[7], n);
            if (p_close) p_close(id);
        }
    }
    printf("done\n");
    return 0;
}
