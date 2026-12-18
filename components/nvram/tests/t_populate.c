// SPDX-License-Identifier: Apache-2.0
/*
 * Fill a sandbox tree with every record file present, right size, non-default
 * bytes and valid checksum.  Usage: t_populate <libcustom_nvram.so> <form> [root]
 * Forms: new, update, missing, truncate, garbage, legacy, oldver, wrongcs, badsize.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define FILENAMELENGTH 70
#define FILEVERLENGTH 4

typedef struct {
    char cFileName[FILENAMELENGTH];
    char cFileVer[FILEVERLENGTH];
    int i4RecSize;
    int i4RecNum;
    int stDefualType;
    char* pDefualtVaule;
    int bDataProcessingType;
    void* NVM_DataConvertFunc;
} TCFG_FILE;

static const int *p_common_count, *p_custom_count;
static const TCFG_FILE *p_table, *p_table_custom;

/* The stock checksum: add the even offsets, xor the odd ones. */
static unsigned char checksum(const unsigned char* b, long n) {
    unsigned int s = 0;
    for (long i = 0; i < n; i++) {
        if (i & 1)
            s ^= b[i];
        else
            s = (s + b[i]) & 0xff;
    }
    return (unsigned char)s;
}

static void mkdirs(const char* path) {
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char* p = tmp + 1; *p; p++) {
        if (*p != '/') continue;
        *p = 0;
        mkdir(tmp, 0771);
        *p = '/';
    }
}

/* Content no default in the table produces: byte at offset i of record set
 * <lid> is (lid*7 + i*13) | 1. */
static unsigned char payload_byte(int lid, long i) {
    return (unsigned char)(((lid * 7 + i * 13) % 251) | 1);
}

static int write_record_file(const char* path, int lid, int recsize, int recnum,
                             int break_checksum) {
    long n = (long)recsize * recnum;
    unsigned char* buf = malloc((size_t)n + 2);
    if (!buf) return -1;
    for (long i = 0; i < n; i++) buf[i] = payload_byte(lid, i);
    buf[n] = 0xAA;
    buf[n + 1] = checksum(buf, n);
    if (break_checksum) buf[n + 1] ^= 0x5a;
    mkdirs(path);
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0660);
    if (fd < 0) {
        free(buf);
        return -1;
    }
    ssize_t w = write(fd, buf, (size_t)n + 2);
    close(fd);
    free(buf);
    return w == (ssize_t)n + 2 ? 0 : -1;
}

static const TCFG_FILE* entry_at(int lid) {
    int common = p_common_count ? *p_common_count : 49;
    if (!p_common_count && !p_custom_count) return NULL;
    if (lid < common) return &p_table[lid];
    return &p_table_custom[lid - common];
}

/* One record of the version file: name + 4 version bytes. */
static void put_record(unsigned char* p, const char* name, const char* ver) {
    memset(p, 0, FILENAMELENGTH + FILEVERLENGTH);
    snprintf((char*)p, FILENAMELENGTH, "%s", name);
    memcpy(p + FILENAMELENGTH, ver, 4);
}

static int write_version_file(const char* path, const char* form, int nlid) {
    char buf[256];
    if (strcmp(form, "missing") == 0) {
        unlink(path);
        return 0;
    }
    if (strcmp(form, "legacy") == 0) {
        /* The old shape: one 4-byte version number per LID, no names. */
        unsigned char* d = calloc((size_t)nlid, 4);
        if (!d) return -1;
        for (int i = 0; i < nlid; i++) memcpy(d + i * 4, entry_at(i)->cFileVer, 4);
        int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0660);
        ssize_t w = fd >= 0 ? write(fd, d, (size_t)nlid * 4) : -1;
        if (fd >= 0) close(fd);
        free(d);
        return w == (ssize_t)nlid * 4 ? 0 : -1;
    }
    int header = strcmp(form, "update") == 0 ? 2 : 1;
    if (strcmp(form, "garbage") == 0) header = 2; /* same size as "update", different content */
    long total = (long)(header + nlid) * 74;
    unsigned char* d = calloc(1, (size_t)total);
    if (!d) return -1;
    if (strcmp(form, "garbage") == 0) {
        for (long i = 0; i < total; i++) d[i] = (unsigned char)(0x5a + i * 3);
    } else {
        if (header == 2) {
            /* Uninitialised leading record, as the stock library leaves it. */
            for (int i = 70; i < 74; i++) d[i] = (unsigned char)(0xc0 + i);
        }
        put_record(d + (header - 1) * 74, "NVRAM_VER_INFO", entry_at(0)->cFileVer);
        for (int i = 0; i < nlid; i++) {
            const TCFG_FILE* e = entry_at(i);
            const char* slash = strrchr(e->cFileName, '/');
            const char* ver = e->cFileVer;
            if (strcmp(form, "oldver") == 0) ver = "000";
            put_record(d + (long)(header + i) * 74, slash ? slash + 1 : e->cFileName, ver);
        }
    }
    snprintf(buf, sizeof buf, "%.400s", path);
    mkdirs(buf);
    if (strcmp(form, "truncate") == 0) total = 1000;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0660);
    ssize_t w = fd >= 0 ? write(fd, d, (size_t)total) : -1;
    if (fd >= 0) close(fd);
    free(d);
    return w == (ssize_t)total ? 0 : -1;
}

int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s <libcustom_nvram.so> <form> [root]\n", argv[0]);
        return 2;
    }
    if (argc > 3) setenv("NVRAM_ROOT", argv[3], 1);
    void* h = dlopen(argv[1], RTLD_NOW);
    if (!h) {
        fprintf(stderr, "dlopen %s: %s\n", argv[1], dlerror());
        return 1;
    }
    p_common_count = dlsym(h, "g_i4CFG_File_Count");
    p_custom_count = dlsym(h, "g_i4CFG_File_Custom_Count");
    p_table = dlsym(h, "g_akCFG_File");
    p_table_custom = dlsym(h, "g_akCFG_File_Custom");
    if (!p_common_count || !p_custom_count || !p_table || !p_table_custom) {
        fprintf(stderr, "record table not found in %s\n", argv[1]);
        return 1;
    }
    int nlid = *p_common_count + *p_custom_count;
    int bad = 0;

    for (int lid = 0; lid < nlid; lid++) {
        const TCFG_FILE* e = entry_at(lid);
        if (e->i4RecSize <= 0 || e->i4RecNum <= 0) continue;
        if (write_record_file(e->cFileName, lid, e->i4RecSize, e->i4RecNum,
                              strcmp(argv[2], "wrongcs") == 0) != 0) {
            fprintf(stderr, "cannot write %s: %s\n", e->cFileName, strerror(errno));
            bad++;
        }
    }
    if (strcmp(argv[2], "badsize") == 0) {
        /* Two records the phone needs: cut them short without touching the
         * version file, which is what a crash during somebody else's write
         * leaves behind.  The LIDs come from the library, so this works for
         * any table. */
        const int* bt = dlsym(h, "iFileBTAddrLID");
        const int* aux = dlsym(h, "iFileAuxADCLID");
        const int cut[] = {bt ? *bt : 1, aux ? *aux : 2};
        for (unsigned i = 0; i < sizeof cut / sizeof cut[0]; i++) {
            const TCFG_FILE* e = entry_at(cut[i]);
            /* Through the shim: open() is redirected, truncate() is not. */
            int fd = open(e->cFileName, O_WRONLY);
            if (fd < 0 || ftruncate(fd, 5) != 0) {
                fprintf(stderr, "cannot truncate %s: %s\n", e->cFileName, strerror(errno));
                bad++;
            }
            if (fd >= 0) close(fd);
        }
    }
    const char* verpath = entry_at(0)->cFileName;
    if (write_version_file(verpath, argv[2], nlid) != 0) {
        fprintf(stderr, "cannot write %s: %s\n", verpath, strerror(errno));
        bad++;
    }
    printf("populate %s: %d lids, form %s\n", argv[2], nlid, argv[2]);
    return bad ? 1 : 0;
}
