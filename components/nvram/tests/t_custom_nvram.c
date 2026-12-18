// SPDX-License-Identifier: Apache-2.0
/* Differential test for libcustom_nvram: table, switches, converters and BT
 * default records.  property_get is overridden to walk every combo chip id. */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvram_platform.h"

#define FILENAMELENGTH 70
#define FILEVERLENGTH 4
typedef int (*pfConvertFunc)(int, int, char*, char*);
typedef struct {
    char cFileName[FILENAMELENGTH];
    char cFileVer[FILEVERLENGTH];
    int i4RecSize;
    int i4RecNum;
    int stDefualType;
    char* pDefualtVaule;
    int bDataProcessingType;
    pfConvertFunc NVM_DataConvertFunc;
} TCFG_FILE;

static const char* g_prop;
int property_get(const char* key, char* value, const char* def_value) {
    (void)def_value;
    if (strcmp(key, NVRAM_PROP_COMBO_CHIPID) != 0 || !g_prop) {
        if (value) value[0] = 0;
        return 0;
    }
    strcpy(value, g_prop);
    return (int)strlen(value) + 1;
}

static void dump_table(void* h, const char* name, int count) {
    const TCFG_FILE* t = dlsym(h, name);
    if (!t) {
        printf("%s: MISSING\n", name);
        return;
    }
    for (int i = 0; i < count; i++) {
        const TCFG_FILE* e = &t[i];
        printf("%s[%02d] name=%s ver=%02x%02x%02x%02x recsize=%d recnum=%d def=%d"
               " dpt=%d conv=%s defval=%s",
               name, i, e->cFileName, (unsigned char)e->cFileVer[0], (unsigned char)e->cFileVer[1],
               (unsigned char)e->cFileVer[2], (unsigned char)e->cFileVer[3], e->i4RecSize,
               e->i4RecNum, e->stDefualType, e->bDataProcessingType,
               e->NVM_DataConvertFunc ? "set" : "null", e->pDefualtVaule ? "set" : "null");
        if (e->pDefualtVaule) {
            int n = e->i4RecSize < 16 ? e->i4RecSize : 16;
            printf(" first=");
            for (int j = 0; j < n; j++) printf("%02x", (unsigned char)e->pDefualtVaule[j]);
        }
        printf("\n");
    }
}

int main(int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <libcustom_nvram.so>\n", argv[0]);
        return 2;
    }
    void* h = dlopen(argv[1], RTLD_NOW);
    if (!h) {
        printf("dlopen failed: %s\n", dlerror());
        return 1;
    }

    dump_table(h, "g_akCFG_File", 49);
    dump_table(h, "g_akCFG_File_Custom", 25);

    int* counts[4] = {0};
    const char* names[] = {"g_i4CFG_File_Count", "g_i4CFG_File_Custom_Count", "g_i4MaxNvRamLid",
                           "g_i4CFG_File_Protect_Count"};
    for (int i = 0; i < 4; i++) {
        counts[i] = dlsym(h, names[i]);
        printf("%s=%d\n", names[i], counts[i] ? *counts[i] : -999);
    }
    const char* lids[] = {"iFileVerInfoLID",      "iFileBTAddrLID",  "iFileAuxADCLID",
                          "iFileOMADMUSBLID",     "iFileWIFILID",    "iFileCustomWIFILID",
                          "iFilePRODUCT_INFOLID", "iCustomBeginLID", "iNvRamFileMaxLID"};
    for (unsigned i = 0; i < sizeof(lids) / sizeof(lids[0]); i++) {
        int* v = dlsym(h, lids[i]);
        printf("%s=%d\n", lids[i], v ? *v : -999);
    }

    int (*sw[])(void) = {0};
    const char* swn[] = {"nvram_emmc_support", "nvram_evdo_support", "nvram_md5_support",
                         "nvram_ecci_c2k_support", "nvram_new_partition_support"};
    for (int i = 0; i < 5; i++) {
        sw[i] = dlsym(h, swn[i]);
        printf("%s()=%d\n", swn[i], sw[i] ? sw[i]() : -999);
    }
    int (*ms)(void*) = dlsym(h, "nvram_multi_storage_support");
    int platform[5] = {1, 2, 3, 4, 5};
    printf("nvram_multi_storage_support()=%d\n", ms ? ms(platform) : -999);
    void** cb = (void**)dlsym(h, "callback_for_nvram_daemon");
    printf("callback_for_nvram_daemon=%s\n", (cb && *cb) ? "set" : "null");

    /* conversion functions */
    int (*bt)(int, int, char*, char*) = dlsym(h, "BT_ConvertFunc");
    int (*sbp)(int, int, char*, char*) = dlsym(h, "SBP_ConvertFunc");
    for (int oldid = 0; oldid <= 1; oldid++) {
        for (int newid = 0; newid <= 1; newid++) {
            char src[64], dst[64];
            for (int i = 0; i < 64; i++) {
                src[i] = (char)(i + 0x10);
                dst[i] = (char)0xcc;
            }
            int r = bt ? bt(oldid, newid, src, dst) : -999;
            printf("BT_ConvertFunc(%d,%d)=%d dst=", oldid, newid, r);
            for (int i = 0; i < 64; i++) printf("%02x", (unsigned char)dst[i]);
            printf("\n");

            char dst2[32];
            memset(dst2, 0xcc, sizeof dst2);
            r = sbp ? sbp(oldid, newid, src, dst2) : -999;
            printf("SBP_ConvertFunc(%d,%d)=%d dst=", oldid, newid, r);
            for (int i = 0; i < 32; i++) printf("%02x", (unsigned char)dst2[i]);
            printf("\n");
        }
    }
    /* null pointers */
    if (bt) printf("BT_ConvertFunc(NULL)=%d\n", bt(0, 1, NULL, NULL));
    if (sbp) printf("SBP_ConvertFunc(NULL)=%d\n", sbp(0, 1, NULL, NULL));

    /* BT defaults per combo chip id */
    int (*btd)(void*) = dlsym(h, "nvram_bt_default_value");
    const char* ids[] = {"0x321",  "0x335",  "0x337",  "0x6580", "0x6582", "0x6592", "0x6628",
                         "0x6630", "0x6752", "0x6755", "0x0",    "-1",     "0x1234", NULL};
    for (int i = 0; ids[i]; i++) {
        unsigned char buf[64];
        memset(buf, 0xcc, sizeof buf);
        g_prop = ids[i];
        int r = btd ? btd(buf) : -999;
        printf("nvram_bt_default_value(%s)=%d ", ids[i], r);
        for (int j = 0; j < 64; j++) printf("%02x", buf[j]);
        printf("\n");
    }
    /* property unset -> the loop gives up after ten retries */
    g_prop = NULL;
    unsigned char buf[64];
    memset(buf, 0xcc, sizeof buf);
    printf("nvram_bt_default_value(unset)=%d ", btd ? btd(buf) : -999);
    for (int j = 0; j < 64; j++) printf("%02x", buf[j]);
    printf("\n");

    dlclose(h);
    return 0;
}
