// SPDX-License-Identifier: Apache-2.0
/*
 * libnvram file format: checksums, default contents and the version table.
 * A record file is i4RecSize * i4RecNum data bytes followed by [0xAA][sum],
 * where even offsets are added and odd offsets XORed, eight bits throughout
 * (NVM_ComputeCheckNo 0x43fc, NVM_SetCheckNo 0x459c, NVM_CheckFile 0x46d8).
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "nvram.h"
#include "nvram_log.h"

#define VER_RECO_SIZE (FILENAMELENGTH + FILEVERLENGTH) /* 74 */
#define VER_RECO_MAGIC "NVRAM_VER_INFO"

/* ------------------------------------------------ crash-safe file write */

/* Write a whole file through a temporary file, fsync, rename and fsync the
 * directory.  The destination is never opened with O_TRUNC, so a failed write
 * leaves the old file intact (SPEC.md, "Deliberate differences").
 * mode/uid/gid are the destination's own when it exists. */
static bool write_file_atomic(const char* path, const void* buf, size_t len, mode_t mode,
                              int have_owner, uid_t uid, gid_t gid) {
    char tmp[FILENAMELENGTH + 48];
    char dir[FILENAMELENGTH + 32];
    const char* slash;
    int fd;

    if (snprintf(tmp, sizeof tmp, "%s.tmp%d", path, (int)getpid()) >= (int)sizeof tmp) {
        NVRAM_LOGD("write_file_atomic: path too long: %s", path);
        return false;
    }
    fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
    if (fd < 0) {
        NVRAM_LOGD("write_file_atomic: open %s: %s", tmp, strerror(errno));
        return false;
    }
    size_t done = 0;
    while (done < len) {
        ssize_t w = write(fd, (const char*)buf + done, len - done);
        if (w <= 0) {
            NVRAM_LOGD("write_file_atomic: short write on %s (%zu of %zu): %s", tmp, done, len,
                       w < 0 ? strerror(errno) : "short");
            close(fd);
            unlink(tmp);
            return false;
        }
        done += (size_t)w;
    }
    /* A replaced file keeps its own mode and owner.  A new file keeps the mode
     * open() made; NVM_GetFileDesc chmods records to 0660 afterwards. */
    if (have_owner) {
        if (fchown(fd, uid, gid) != 0)
            NVRAM_LOGD("write_file_atomic: fchown %s: %s", tmp, strerror(errno));
        if (fchmod(fd, mode) != 0)
            NVRAM_LOGD("write_file_atomic: fchmod %s: %s", tmp, strerror(errno));
    }
    if (fsync(fd) != 0) {
        NVRAM_LOGD("write_file_atomic: fsync %s: %s", tmp, strerror(errno));
        close(fd);
        unlink(tmp);
        return false;
    }
    if (close(fd) != 0) {
        NVRAM_LOGD("write_file_atomic: close %s: %s", tmp, strerror(errno));
        unlink(tmp);
        return false;
    }
    if (rename(tmp, path) != 0) {
        NVRAM_LOGD("write_file_atomic: rename %s: %s", tmp, strerror(errno));
        unlink(tmp);
        return false;
    }
    /* Make the rename itself durable.  A failure here is not fatal: the data
     * is already on disk, only the directory entry could be lost. */
    snprintf(dir, sizeof dir, "%s", path);
    slash = strrchr(dir, '/');
    if (slash) {
        if (slash == dir)
            dir[1] = 0;
        else
            dir[slash - dir] = 0;
        int dfd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (dfd >= 0) {
            fsync(dfd);
            close(dfd);
        }
    }
    return true;
}

/* The checksum rule, one place: even offsets are added, odd offsets XORed,
 * eight bits throughout. */
static unsigned int checksum_of(const unsigned char* buf, size_t len) {
    unsigned int sum = 0;
    for (size_t i = 0; i < len; i++) {
        if (i & 1)
            sum ^= buf[i];
        else
            sum = (sum + buf[i]) & 0xff;
    }
    return sum;
}

int NVM_ComputeCheckNo(char* filepath, unsigned char* pCheckFlag, int skipTrailer) {
    struct stat st;

    if (stat(filepath, &st) != 0) {
        NVRAM_LOGD("NVM_ComputeCheckNo stat!");
        *pCheckFlag = 0xff;
        return 0;
    }
    int fd = open(filepath, O_RDONLY);
    if (fd < 0) {
        NVRAM_LOGD("NVM_ComputeCheckNo:Open file failed!");
        *pCheckFlag = 0xff;
        return 0;
    }
    long len = (long)st.st_size;
    if (skipTrailer) len -= 2;
    if (len < 0) len = 0;
    unsigned char* buf = malloc((size_t)len + 1);
    if (buf == NULL) {
        *pCheckFlag = 0xff;
        close(fd);
        return 0;
    }
    ssize_t got = 0;
    while (got < len) {
        ssize_t n = read(fd, buf + got, (size_t)(len - got));
        if (n <= 0) {
            NVRAM_LOGD("NVM_ComputeCheckNo:Read file failed!");
            *pCheckFlag = 0xff;
            free(buf);
            close(fd);
            return 0;
        }
        got += n;
    }
    close(fd);
    unsigned int sum = checksum_of(buf, (size_t)len);
    free(buf);
    return (int)sum;
}

/* Append the trailer, or rewrite it when the file already has one. */
bool NVM_SetCheckNo(char* filepath, int hasTrailer) {
    unsigned char checkFlag = 0;
    unsigned char magic = 0xAA;
    unsigned char sum;

    int value = NVM_ComputeCheckNo(filepath, &checkFlag, hasTrailer);
    sum = (unsigned char)value;
    NVRAM_LOGD("NVM_SetCheckNo: CheckNo:%x", sum);
    NVRAM_LOGD("NVM_SetCheckNo: CheckFlag:%x", checkFlag);
    if (checkFlag == 0xff) {
        NVRAM_LOGD("NVM_SetCheckNo: ComputeCheckNoFail!!");
        return false;
    }
    int fd = open(filepath, O_RDWR | O_DSYNC | O_CLOEXEC);
    if (fd < 0) {
        NVRAM_LOGD("NVM_SetCheckNo:Open file failed!");
        return false;
    }
    if (hasTrailer) {
        if (lseek(fd, -2, SEEK_END) < 0) {
            NVRAM_LOGD("NVM_SetCheckNo: (OldFile) lseek Fail!!");
            close(fd);
            return false;
        }
    } else {
        if (lseek(fd, 0, SEEK_END) < 0) {
            NVRAM_LOGD("NVM_SetCheckNo: (Newfile) lseek Fail!!");
            close(fd);
            return false;
        }
    }
    if (write(fd, &magic, 1) != 1) {
        NVRAM_LOGD("NVM_SetCheckNo: write Check flag Fail!!");
        close(fd);
        return false;
    }
    if (write(fd, &sum, 1) != 1) {
        NVRAM_LOGD("NVM_SetCheckNo: write Check flag Fail!!");
        close(fd);
        return false;
    }
    NVRAM_LOGD("NVM_SetCheckNo: CheckNo generate successfully!");
    close(fd);
    return true;
}

bool NVM_CheckFile(const char* filepath) {
    unsigned char checkFlag = 0;
    unsigned char trailer[2] = {0, 0};

    int sum = NVM_ComputeCheckNo((char*)filepath, &checkFlag, 1);
    if (checkFlag == 0xff) {
        NVRAM_LOGD("NVM_CheckFile: ComputeCheckNo Fail!!");
        return false;
    }
    int fd = open(filepath, O_RDONLY);
    if (fd < 0) {
        NVRAM_LOGD("NVM_CheckFile:Open file failed!");
        return false;
    }
    if (lseek(fd, -2, SEEK_END) < 0) {
        NVRAM_LOGD("NVM_CheckFile: lseek Fail!!");
        close(fd);
        return false;
    }
    if (read(fd, trailer, 2) != 2) {
        NVRAM_LOGD("NVM_CheckFile: Read file Fail!!");
        close(fd);
        return false;
    }
    if (trailer[0] != 0xAA) {
        NVRAM_LOGD("NVM_CheckFile: Check flag in File has been destroyed!!");
        close(fd);
        return false;
    }
    if (trailer[1] != (unsigned char)sum) {
        NVRAM_LOGD("NVM_CheckFile: File has been modified!!");
        close(fd);
        return false;
    }
    NVRAM_LOGD("NVM_CheckFile: File is correct!");
    close(fd);
    return true;
}

/* Compare the file size with the table geometry.  False for a data-only or
 * data+trailer size, true for a missing file or any other size (SPEC.md). */
bool NVM_CheckFileSize(int iRealFileLid, const TCFG_FILE* pCfgFileTable) {
    struct stat st;
    long long expected;

    NVRAM_LOGD("NVM_CheckFileSize : %d ++", iRealFileLid);
    if (pCfgFileTable == NULL) {
        NVRAM_LOGD("NVM_CheckFileSize: NVM_GetCfgFileTable Fail!!!");
        return true;
    }
    if (stat(pCfgFileTable->cFileName, &st) != 0) {
        /* A missing record fails the size check, which makes
         * NVM_ProtectDataFile recreate it. */
        NVRAM_LOGD("NVM_CheckFileSize:stat Fail!!!");
        return false;
    }
    expected = (long long)pCfgFileTable->i4RecSize * pCfgFileTable->i4RecNum;
    NVRAM_LOGD("NVM_CheckFileSize:stat_size:%lld,size in table:%d", (long long)st.st_size,
               (int)expected);
    if ((long long)st.st_size == expected) return false;
    if ((long long)st.st_size == expected + 2) return true;
    NVRAM_LOGD("NVM_CheckFileSize:File size not match!!!");
    return true;
}

/* Fill a buffer with the default content of one record set. */
static int fill_default(const TCFG_FILE* entry, unsigned char* buf, int size) {
    int rec = entry->i4RecSize;
    int num = entry->i4RecNum;

    switch (entry->stDefualType) {
        case MULTIPLE_DEFUALT_REC:
            if (entry->pDefualtVaule == NULL)
                memset(buf, 0, size);
            else
                for (int i = 0; i < num; i++)
                    memcpy(buf + (size_t)i * rec, entry->pDefualtVaule, rec);
            break;
        case SIGNLE_DEFUALT_REC:
            if (entry->pDefualtVaule == NULL) {
                memset(buf, 0, size);
            } else {
                int n = size < rec ? size : rec;
                memcpy(buf, entry->pDefualtVaule, n);
                if (size > n) memset(buf + n, 0, (size_t)(size - n));
            }
            break;
        case DEFAULT_ZERO:
            memset(buf, 0, size);
            break;
        case DEFAULT_FF:
            memset(buf, 0xFF, size);
            break;
        default:
            return 0;
    }
    return 1;
}

/* Rewrite one file with its default content and a fresh trailer.  The write is
 * atomic, so a failure leaves the previous file in place. */
bool NVM_ResetFileToDefault(int file_lid) {
    NVRAM_LOGD("NVM_ResetFileToDefault : %d ++", file_lid);

    const TCFG_FILE* entry = NVM_GetCfgFileTable(file_lid);
    if (entry == NULL) {
        NVRAM_LOGD("NVM_GetCfgFileTable Fail!!!");
        return false;
    }
    /* The version file is not a record file: the stock library answers this
     * LID by generating the version file from the record table. */
    if (file_lid == iFileVerInfoLID) {
        NVRAM_LOGD("iCustomBeginLID = %d", iCustomBeginLID);
        (void)NVM_CheckVerFile(1);
        return NVM_GenerateFileVer(true);
    }
    int size = entry->i4RecSize * entry->i4RecNum;
    unsigned char* buf = malloc((size_t)size + 2);
    if (buf == NULL) {
        NVRAM_LOGD("malloc databuf failed!");
        return false;
    }
    if (!fill_default(entry, buf, size)) {
        NVRAM_LOGD("NVM_ResetFileToDefault Mulitple para is error ");
        free(buf);
        return false;
    }
    buf[size] = 0xAA;
    buf[size + 1] = (unsigned char)checksum_of(buf, size);

    struct stat st;
    bool have_owner = (stat(entry->cFileName, &st) == 0);
    mode_t mode = have_owner ? (st.st_mode & 07777) : 0660;
    bool ok = write_file_atomic(entry->cFileName, buf, (size_t)size + 2, mode, have_owner,
                                have_owner ? st.st_uid : 0, have_owner ? st.st_gid : 0);
    free(buf);
    if (!ok) {
        NVRAM_LOGD("NVM_ResetFileToDefault : write failed, file left as it was");
        return false;
    }
    /* Record the table version in the version file, as the stock library's
     * NVM_ResetFileToDefault leaves one behind. */
    (void)NVM_UpdateFileVerNo(file_lid, 2 /* VerAdd */);
    NVRAM_LOGD("NVM_ResetFileToDefault Success!!");
    return true;
}

/* ------------------------------------------------- version file layout
 *
 * One record per file: { char cFileName[70]; char cFileVer[4]; }, 74 bytes,
 * with the basename of the record file.  Two record shapes exist in the wild:
 *
 *   header 1: record 0 is NVRAM_VER_INFO, then one record per LID in table
 *             order; 5550 bytes for this table.  Written by
 *             NVM_GenerateFileVer (0x35a8).
 *   header 2: one leading uninitialised record, then the same array; 5624
 *             bytes.  Written by NVM_UpdateFileVerNo (0x3930).
 *
 * The stock reader understands header 1 and the older 4-byte-per-LID array,
 * but not header 2.  This library reads both record shapes and the 4-byte
 * form, looks records up by name, and always writes header 1 (SPEC.md).
 */

/* The version file is table entry 0. */
static const char* ver_file_path(void) {
    return g_akCFG_File[iFileVerInfoLID].cFileName;
}

/* Number of LIDs in the record table, not g_i4MaxNvRamLid: the stock library
 * writes the whole version file even when NVM_Init failed. */
static int table_lid_count(void) {
    return g_i4CFG_File_Count + g_i4CFG_File_Custom_Count;
}

static const char* base_name(const char* path) {
    const char* p = strrchr(path, '/');
    return p ? p + 1 : path;
}

/* Read the whole version file.  Returns -1 when it cannot be read, otherwise
 * the number of bytes (0 for an empty file). */
static long ver_file_load(unsigned char** out) {
    *out = NULL;
    int fd = open(ver_file_path(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size < 0) {
        close(fd);
        return -1;
    }
    long len = (long)st.st_size;
    unsigned char* buf = malloc((size_t)len + 1);
    if (buf == NULL) {
        close(fd);
        return -1;
    }
    long got = 0;
    while (got < len) {
        ssize_t n = read(fd, buf + got, (size_t)(len - got));
        if (n <= 0) {
            free(buf);
            close(fd);
            return -1;
        }
        got += n;
    }
    close(fd);
    *out = buf;
    return len;
}

/* Which shape is this file?  1 and 2 are the record forms above (the number is
 * the index of the magic record), 0 is anything else (the 4-byte form, a
 * damaged file or an empty one). */
static int ver_file_form(const unsigned char* d, long len) {
    if (d == NULL || len < VER_RECO_SIZE) return 0;
    if (strcmp((const char*)d, VER_RECO_MAGIC) == 0) return 1;
    if (len >= 2 * VER_RECO_SIZE && strcmp((const char*)d + VER_RECO_SIZE, VER_RECO_MAGIC) == 0)
        return 2;
    return 0;
}

/* Index of the record that belongs to <want>, or -1.  <hint> is where the form
 * says it should be; the scan that follows covers a file whose records were
 * written in another order, which is what the blob does as well. */
static int ver_find_record(const unsigned char* d, long len, const char* want, int hint) {
    int nrec = (int)(len / VER_RECO_SIZE);
    if (hint >= 0 && hint < nrec) {
        const char* name = (const char*)d + (long)hint * VER_RECO_SIZE;
        if (strncmp(name, want, FILENAMELENGTH) == 0) return hint;
    }
    for (int i = 0; i < nrec; i++) {
        const char* name = (const char*)d + (long)i * VER_RECO_SIZE;
        if (strncmp(name, want, FILENAMELENGTH) == 0) return i;
    }
    return -1;
}

/* The version recorded for one LID.  Returns false when the file does not
 * exist, does not carry a record for this LID, or is in neither shape. */
static bool ver_read_version(int file_lid, char* ver) {
    const TCFG_FILE* e = NVM_GetCfgFileTable(file_lid);
    if (e == NULL) return false;
    unsigned char* d = NULL;
    long len = ver_file_load(&d);
    if (len < 0) {
        NVRAM_LOGD("Check if FILE_VER exists before openning it!");
        return false;
    }
    const char* want = base_name(e->cFileName);
    int form = ver_file_form(d, len);
    bool found = false;
    if (form != 0) {
        int idx = ver_find_record(d, len, want, form + file_lid);
        if (idx >= 0) {
            memcpy(ver, d + (long)idx * VER_RECO_SIZE + FILENAMELENGTH, FILEVERLENGTH);
            found = true;
        }
    } else if (len >= (long)(file_lid + 1) * FILEVERLENGTH &&
               len == (long)table_lid_count() * FILEVERLENGTH) {
        /* The 4-byte shape: one version number per LID, in table order. */
        memcpy(ver, d + (long)file_lid * FILEVERLENGTH, FILEVERLENGTH);
        found = true;
    }
    free(d);
    return found;
}

/* Write the header-1 version file from the record table (0x35a8): magic record,
 * then every LID in table order with the table version. */
static bool ver_file_write(void) {
    int nrec = 1 + table_lid_count();
    long total = (long)nrec * VER_RECO_SIZE;
    unsigned char* buf = calloc(1, (size_t)total);
    if (buf == NULL) return false;

    /* Keep the stock log text, including its trailing space (rodata 0xc533). */
    NVRAM_LOGD("Create/Open the file of %s ", ver_file_path());
    snprintf((char*)buf, FILENAMELENGTH, "%s", VER_RECO_MAGIC);
    const TCFG_FILE* first = NVM_GetCfgFileTable(iFileVerInfoLID);
    if (first) memcpy(buf + FILENAMELENGTH, first->cFileVer, FILEVERLENGTH);

    for (int lid = 0; lid < table_lid_count(); lid++) {
        const TCFG_FILE* e = NVM_GetCfgFileTable(lid);
        if (e == NULL) continue;
        unsigned char* rec = buf + (long)(1 + lid) * VER_RECO_SIZE;
        snprintf((char*)rec, FILENAMELENGTH, "%s", base_name(e->cFileName));
        memcpy(rec + FILENAMELENGTH, e->cFileVer, FILEVERLENGTH);
    }
    /* The stock code owns the version file by group system (1000) and modes it
     * 0664 (0x37da..0x3842). */
    struct stat st;
    bool have = (stat(ver_file_path(), &st) == 0);
    bool ok = write_file_atomic(ver_file_path(), buf, (size_t)total, 0664, !have, 0, 1000);
    if (ok && have) NVRAM_LOGD("NVM_GenerateFileVer: version file rewritten");
    free(buf);
    return ok;
}

/* Rewrite one record of the existing version file, keeping every other byte it
 * holds: the version bytes of <file_lid> are replaced with the table's, or
 * zeroed when <blank>.  Used to record a version number without throwing away
 * the records of the files this library did not look at.  Falls back to a full
 * rewrite when the file is missing or in no shape this code knows. */
static bool ver_file_set_one(int file_lid, bool blank) {
    const TCFG_FILE* e = NVM_GetCfgFileTable(file_lid);
    if (e == NULL) return false;
    unsigned char* d = NULL;
    long len = ver_file_load(&d);
    int form = ver_file_form(d, len);
    if (len < 0 || form == 0 || len % VER_RECO_SIZE != 0 ||
        (len / VER_RECO_SIZE) != form + table_lid_count()) {
        free(d);
        /* No usable file: write the whole thing, as for a missing version
         * file. */
        bool ok = ver_file_write();
        if (ok) NVRAM_LOGD("version file regenerated (was missing or unreadable)");
        return ok;
    }
    /* Rebuild it in the header-1 shape, keeping the versions it records. */
    int nrec = table_lid_count();
    unsigned char* out = calloc(1, (size_t)(1 + nrec) * VER_RECO_SIZE);
    if (out == NULL) {
        free(d);
        return false;
    }
    snprintf((char*)out, FILENAMELENGTH, "%s", VER_RECO_MAGIC);
    memcpy(out + FILENAMELENGTH, d + (long)(form - 1) * VER_RECO_SIZE + FILENAMELENGTH,
           FILEVERLENGTH);
    for (int lid = 0; lid < nrec; lid++) {
        const TCFG_FILE* t = NVM_GetCfgFileTable(lid);
        if (t == NULL) continue;
        unsigned char* dst = out + (long)(1 + lid) * VER_RECO_SIZE;
        int idx = ver_find_record(d, len, base_name(t->cFileName), form + lid);
        if (idx >= 0) {
            memcpy(dst, d + (long)idx * VER_RECO_SIZE, VER_RECO_SIZE);
        } else {
            snprintf((char*)dst, FILENAMELENGTH, "%s", base_name(t->cFileName));
            memcpy(dst + FILENAMELENGTH, t->cFileVer, FILEVERLENGTH);
        }
    }
    unsigned char* rec = out + (long)(1 + file_lid) * VER_RECO_SIZE;
    if (blank) {
        memset(rec, 0, VER_RECO_SIZE);
    } else {
        memcpy(rec + FILENAMELENGTH, e->cFileVer, FILEVERLENGTH);
    }
    struct stat st;
    bool have = (stat(ver_file_path(), &st) == 0);
    bool ok = write_file_atomic(ver_file_path(), out, (size_t)(1 + nrec) * VER_RECO_SIZE, 0664,
                                !have, 0, 1000);
    free(out);
    free(d);
    return ok;
}

F_INFO NVM_ReadFileVerInfo(int file_lid) {
    F_INFO info;
    memset(&info, 0, sizeof info);

    const TCFG_FILE* e = NVM_GetCfgFileTable(file_lid);
    if (e == NULL) {
        NVRAM_LOGD("Error NVM_ReadFileVerInfo Open version file fail");
        return info;
    }
    /* cFileName is the table's full path, not the base name, because callers
     * open what NVM_ReadFileVerInfo returns. */
    char ver[FILEVERLENGTH];
    if (ver_read_version(file_lid, ver))
        memcpy(info.cFileVer, ver, FILEVERLENGTH);
    else
        memcpy(info.cFileVer, e->cFileVer, FILEVERLENGTH);
    snprintf(info.cFileName, sizeof info.cFileName, "%s", e->cFileName);
    info.i4RecSize = e->i4RecSize;
    info.i4RecNum = e->i4RecNum;
    info.i4MaxFileLid = g_i4MaxNvRamLid;
    return info;
}

/* NVM_CheckVerFile (0x38cc): S_ISREG on the version file path, or true without
 * looking when the argument is false. */
bool NVM_CheckVerFile(bool In_NVM) {
    NVRAM_LOGD("NVM_CheckVerFile: %d", In_NVM);
    if (!In_NVM) return true;
    struct stat st;
    if (stat(ver_file_path(), &st) != 0) return false;
    return S_ISREG(st.st_mode);
}

bool NVM_GenerateFileVer(bool CPY_File_To_NVM) {
    NVRAM_LOGD("NVM_GenerateFileVer: CPY_File_To_NVM=%d ++", CPY_File_To_NVM);
    NVRAM_LOGD("iCustomBeginLID = %d", iCustomBeginLID);
    if (!CPY_File_To_NVM) return true;
    pthread_mutex_lock(&generateFileVerlock);
    bool ok = ver_file_write();
    pthread_mutex_unlock(&generateFileVerlock);
    NVRAM_LOGD("NVM_GenerateFileVer: CPY_File_To_NVM =%d --", CPY_File_To_NVM);
    return ok;
}

bool NVM_UpdateFileVerNo(int file_lid, int UpdateFlag) {
    NVRAM_LOGD("NVM_UpdateFileVerNo: %d ++", file_lid);
    if (NVM_GetCfgFileTable(file_lid) == NULL) {
        NVRAM_LOGD("NVM_UpdateFileVerNo find target file fail: %d", file_lid);
        return false;
    }
    /* Flags 0 and 1 need an existing version file.  Flag 2 (VerAdd) creates it,
     * as when NVM_GetFileDesc creates a record. */
    struct stat st;
    if (UpdateFlag != 2 && (stat(ver_file_path(), &st) != 0 || !S_ISREG(st.st_mode))) {
        NVRAM_LOGD("NVM_UpdateFileVerNo: no version file, nothing to update");
        return false;
    }
    bool ok = false;
    switch (UpdateFlag) {
        case 0: /* VerUpdate: the record is there, rewrite the whole file */
        case 2: /* VerAdd: a new record, the whole file is written from the table */
            ok = NVM_GenerateFileVer(true);
            /* This path chmods to 0664; NVM_GenerateFileVer on its own leaves the
             * umask-applied mode. */
            if (ok && chmod(ver_file_path(), 0664) != 0)
                NVRAM_LOGD("NVM_UpdateFileVerNo: chmod %s: %s", ver_file_path(), strerror(errno));
            break;
        case 1: /* VerDel: drop the version of this record, keep the others */
            ok = ver_file_set_one(file_lid, true);
            break;
        default:
            break;
    }
    NVRAM_LOGD("UpdateFileVerNo: %d --", file_lid);
    return ok;
}

bool NVM_CmpFileVerNo(int file_lid) {
    NVRAM_LOGD("NVM_CmpFileVerNo %d  ", file_lid);
    const TCFG_FILE* e = NVM_GetCfgFileTable(file_lid);
    if (e == NULL) return true;

    char ver[FILEVERLENGTH];
    if (!ver_read_version(file_lid, ver)) {
        /* No record for this file: add it without touching the record file. */
        NVRAM_LOGD("New version info file");
        NVM_UpdateFileVerNo(file_lid, 2 /* VerAdd */);
        return false;
    }
    NVRAM_LOGD("Load File Version: %s, NvRam File Version: %s", ver, e->cFileVer);
    if (memcmp(ver, e->cFileVer, FILEVERLENGTH) != 0) {
        /* Deliberate difference: the stock library converts or overwrites on a
         * version mismatch (0x9396).  This keeps the file and records the
         * table version, which also stops a stock library from resetting it
         * later (SPEC.md). */
        NVRAM_LOGD("Old version info file");
        NVRAM_LOGD("Error META_CmpFileVerNo is not same %d, %d ,%d", 0, 0, 0);
        NVRAM_LOGD("version differs for %s: kept, version recorded as %s", e->cFileName,
                   e->cFileVer);
        if (!ver_file_set_one(file_lid, false))
            NVRAM_LOGD("could not record the version of %s", e->cFileName);
        return false;
    }
    return true;
}

bool NVM_CheckFileID(int file_lid, int rec_id) {
    const TCFG_FILE* e = NVM_GetCfgFileTable(file_lid);
    if (e == NULL) {
        NVRAM_LOGD("failed to get entry for %s ", g_akCFG_File[0].cFileName);
        return false;
    }
    /* The stock code accepts rec_id up to and including i4RecNum for LIDs below
     * the table maximum. */
    if (rec_id > e->i4RecNum) return false;
    return file_lid < g_i4MaxNvRamLid;
}

bool NVM_CheckFileInfo(int file_lid, int rec_id) {
    if (!NVM_CheckFileID(file_lid, rec_id)) return false;
    if (NVM_GetCfgFileTable(file_lid) == NULL) return false;
    (void)NVM_CmpFileVerNo(file_lid);
    return true;
}
