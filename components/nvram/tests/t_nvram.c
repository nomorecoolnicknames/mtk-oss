// SPDX-License-Identifier: Apache-2.0
/*
 * Differential test for libnvram.so: init state, handles and geometry for a
 * fixed list of LIDs, created file contents and a write attempt.  The same
 * binary is run against the stock and replacement libraries.
 */
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "mtkoss_config.h"
#include "nvram_platform.h"

typedef struct {
    int iFileDesc;
    int ifile_lid;
    unsigned char bIsRead;
} F_ID;

/* Fixed properties make the run reproducible; needs -Wl,--export-dynamic. */
int property_get(const char* key, char* value, const char* def) {
    (void)def;
    if (strcmp(key, NVRAM_PROP_HARDWARE) == 0) {
        struct mtkoss_config* cfg = mtkoss_config_load("nvram");
        strcpy(value, mtkoss_config_str(cfg, "hardware", NVRAM_DEFAULT_HARDWARE));
        mtkoss_config_free(cfg);
        return (int)strlen(value) + 1;
    }
    if (value) value[0] = 0;
    return 0;
}

static void dump_head(const char* path, int n) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        printf("    %s: <missing>\n", path);
        return;
    }
    unsigned char buf[64];
    int got = (int)read(fd, buf, n < 64 ? n : 64);
    close(fd);
    printf("    %s: %d bytes:", path, got);
    for (int i = 0; i < got; i++) printf(" %02x", buf[i]);
    printf("\n");
}

static void dump_file(const char* path) {
    struct stat st;
    if (stat(path, &st) != 0) {
        printf("file %-52s <missing>\n", path);
        return;
    }
    printf("file %-52s %6lld bytes ", path, (long long)st.st_size);
    int fd = open(path, O_RDONLY);
    unsigned char buf[32];
    int n = fd >= 0 ? (int)read(fd, buf, sizeof buf) : 0;
    if (fd >= 0) close(fd);
    for (int i = 0; i < n; i++) printf("%02x", buf[i]);
    if (st.st_size > n) printf("...");
    /* last two bytes are the trailer */
    if (fd >= 0 && st.st_size >= 2) {
        fd = open(path, O_RDONLY);
        if (fd >= 0) {
            pread(fd, buf, 2, st.st_size - 2);
            close(fd);
        }
        printf(" trailer=%02x%02x", buf[0], buf[1]);
    }
    printf("\n");
}

int main(int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <libnvram.so> [--write]\n", argv[0]);
        return 2;
    }
    setvbuf(stdout, NULL, _IONBF, 0);
    int doWrite = (argc > 2 && strcmp(argv[2], "--write") == 0);
    void* h = dlopen(argv[1], RTLD_NOW);
    if (!h) {
        printf("dlopen failed: %s\n", dlerror());
        return 1;
    }
    int (*p_init)(void) = dlsym(h, "NVM_Init");
    F_ID (*p_get)(int, int*, int*, int) = dlsym(h, "NVM_GetFileDesc");
    int (*p_close)(F_ID) = dlsym(h, "NVM_CloseFileDesc");
    int* def = 0;
    (void)def;

    printf("init=%d\n", p_init ? p_init() : -999);

    struct {
        const char* name;
        int size;
    } objs[] = {
            {"g_i4MaxNvRamLid", 4},
            {"nvram_init_flag", 4},
            {"nvram_platform_log_block", 4},
            {"nvram_platform_resv_block", 4},
            {"nvram_platform_DM_block", 4},
            {"nvram_platform_layout_version", 4},
            {"nvram_platform_header_offset", 4},
            {"nvram_gpt_flag", 4},
            {"NvRamBlockNum", 4},
            {"BinRegionBlockTotalNum", 4},
            {"g_NVRAM_BACKUP_DEVICE", 128},
            {"g_NVRAM_NVDATA_DEVICE", 128},
            {"g_NVRAM_PROINFO_DEVICE", 128},
            {"g_MISC_DEVICE", 128},
            {"g_LOG_DEVICE", 128},
    };
    for (unsigned i = 0; i < sizeof(objs) / sizeof(objs[0]); i++) {
        void* p = dlsym(h, objs[i].name);
        if (!p) {
            printf("%s=<not exported>\n", objs[i].name);
        } else if (objs[i].size == 4) {
            printf("%s=%d\n", objs[i].name, *(int*)p);
        } else {
            const char* s = (const char*)p;
            printf("%s=\"%s\"\n", objs[i].name, s);
        }
    }

    const int lids[] = {0, 1, 2, 9, 10, 11, 12, 18, 19, 25, 49, 53, 54, 59, 64, 73, 74, -1, 1000};
    for (unsigned i = 0; i < sizeof(lids) / sizeof(lids[0]); i++) {
        int rs = -1, rn = -1;
        F_ID id = {0, 0, 0};
        if (p_get) id = p_get(lids[i], &rs, &rn, 1);
        printf("get(lid=%d,read) fd=%d lid=%d isread=%d recsize=%d recnum=%d", lids[i],
               id.iFileDesc, id.ifile_lid, id.bIsRead, rs, rn);
        if (id.iFileDesc >= 0) {
            struct stat st;
            char link[256];
            snprintf(link, sizeof link, "/proc/self/fd/%d", id.iFileDesc);
            printf(" size=%lld\n", fstat(id.iFileDesc, &st) == 0 ? (long long)st.st_size : -1LL);
            (void)link;
        } else {
            printf("\n");
        }
        if (p_close) printf("  close -> %d\n", p_close(id));
    }

    dump_file("/nvdata/APCFG/APRDEB/BT_Addr");
    dump_file("/nvdata/APCFG/APRDCL/AUXADC");
    dump_file("/nvdata/APCFG/APRDCL/UART");
    dump_file("/nvdata/APCFG/APRDCL/FILE_VER");
    dump_file("/nvdata/media/Audio_Sph");
    dump_file("/nvdata/APCFG/APRDEB/PRODUCT_INFO");
    dump_file("/nvdata/media/HWMON_ACC");

    if (doWrite) {
        int rs = -1, rn = -1;
        F_ID id = p_get(1, &rs, &rn, 0); /* BT_Addr, write */
        printf("get(lid=1,write) fd=%d recsize=%d recnum=%d\n", id.iFileDesc, rs, rn);
        if (id.iFileDesc >= 0) {
            unsigned char b[64];
            memset(b, 0xa5, sizeof b);
            ssize_t w = write(id.iFileDesc, b, rs > 0 ? rs : 64);
            printf("  write -> %zd\n", w);
            p_close(id);
        }
        dump_file("/nvdata/APCFG/APRDEB/BT_Addr");
    }

    /* Record-identity check that other blobs use for sanity. */
    int (*p_chkid)(int, int) = dlsym(h, "NVM_CheckFileID");
    if (p_chkid)
        printf("CheckFileID(1,0)=%d CheckFileID(1,1)=%d CheckFileID(99,0)=%d\n", p_chkid(1, 0),
               p_chkid(1, 1), p_chkid(99, 0));

    int (*p_lidname)(char*) = dlsym(h, "NVM_GetLIDByName");
    if (p_lidname) {
        char n1[] = "/data/nvram/APCFG/APRDEB/BT_Addr";
        char n2[] = "APCFG/APRDCL/AUXADC";
        char n3[] = "/data/nvram/nonexistent";
        printf("GetLIDByName(bt)=%d\n", p_lidname(n1));
        printf("GetLIDByName(auxadc-short)=%d\n", p_lidname(n2));
        printf("GetLIDByName(none)=%d\n", p_lidname(n3));
    }
    printf("done\n");
    return 0;
}
