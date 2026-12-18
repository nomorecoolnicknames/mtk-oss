// SPDX-License-Identifier: Apache-2.0
/*
 * libnvram remaining entry points: journal logs, sequence numbers, backup
 * flags, restore paths, boot/permission helpers.  Restore paths verify their
 * inputs and refuse without writing (SPEC.md, "Deliberate differences").
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "mtkoss_config.h"
#include "nvram.h"
#include "nvram_log.h"

/* ------------------------------------------------------------ journal */

/* Journal geometry (NVM_HistoryLog 0x8698):
 *   pages_per_block = erasesize / writesize
 *   slots           = (log_block - 1) * pages_per_block
 *   base            = size - log_block * erasesize
 *   record          = base + writesize * (sequence % slots)
 *   super page      = size - erasesize
 * The history family uses g_LOG_DEVICE with magic 0x5a5a7b7b; the misc family
 * uses g_MISC_DEVICE with magic "NVRM" and stores its super page in its log
 * block.  The record layout is magic, flag, sequence, time, function at 0x10,
 * line at 0x40, length at 0x44 and the formatted log at 0x48 (SPEC.md). */
#define JOURNAL_PAGE_SIZE 512
#define JOURNAL_MAGIC_HISTORY 0x5a5a7b7bu
#define JOURNAL_MAGIC_MISC 0x4d52564eu /* "NVRM" as stored */
#define MAX_FUNC_NAME_LENGTH 48
#define MAX_LOG_LENGTH \
    (JOURNAL_PAGE_SIZE - 5 * sizeof(unsigned int) - sizeof(time_t) - MAX_FUNC_NAME_LENGTH)

struct nvram_journal_handle {
    unsigned int h_magic;
    unsigned int h_type;
    unsigned int h_sequence;
    time_t h_utc_time;
    char h_func_name[MAX_FUNC_NAME_LENGTH];
    unsigned int h_func_line;
    unsigned int h_log_lengeh;
    char h_log[MAX_LOG_LENGTH];
};

/* The geometry both families share.  False with a log line when the platform
 * layout is one this code does not know (layout_version is 0 on the phone:
 * libnvram_platform.so answers it, and the blob refuses anything else -
 * "could't support in nvram layout version %d", NVM_HistoryLog 0x86f4). */
static bool journal_geometry(const char* device, struct mtd_info_user* info) {
    if (device == NULL || device[0] == 0) {
        NVRAM_LOGD("journal: no device configured");
        return false;
    }
    if (nvram_platform_layout_version != 0) {
        NVRAM_LOGD("journal: could't support in nvram layout version %d",
                   nvram_platform_layout_version);
        return false;
    }
    if (!NVM_GetDeviceInfo(device, info)) {
        NVRAM_LOGD("journal: get device info failed!!!");
        return false;
    }
    if (info->writesize < JOURNAL_PAGE_SIZE || info->size == 0 ||
        info->erasesize < info->writesize) {
        NVRAM_LOGD("journal: journal size is larger than device write size!!!");
        return false;
    }
    return true;
}

/* The history family keeps its super page in the last block (size -
 * erasesize, 0x834c); the misc family keeps it at the start of its log block
 * (size - misc_log_block * erasesize, 0x8ab8). */
static off_t journal_super_offset(const struct mtd_info_user* info, bool misc) {
    if (misc) return (off_t)(info->size - (unsigned)nvram_misc_log_block_offset * info->erasesize);
    return (off_t)(info->size - info->erasesize);
}

/* base + writesize * slot, or -1 when log_block is unusable.  The misc family
 * shares its block with the super page in slot 0, so its records start at
 * sequence + 1 while carrying that sequence in the header. */
static off_t journal_record_offset(const struct mtd_info_user* info, bool misc, unsigned int slot) {
    unsigned int pages_per_block = info->erasesize / info->writesize;
    unsigned int log_block =
            (unsigned int)(misc ? nvram_misc_log_block_offset : nvram_platform_log_block);
    unsigned int slots;

    if (log_block == 0) {
        NVRAM_LOGD("journal: log_block is 0");
        return -1;
    }
    slots = (log_block - 1) * pages_per_block;
    if (slots == 0) {
        NVRAM_LOGD("journal: no slot in log block %u", log_block);
        return -1;
    }
    return (off_t)(info->size - log_block * info->erasesize) +
           (off_t)info->writesize * (off_t)(slot % slots);
}

static unsigned int journal_get(const char* device, unsigned int magic, bool misc) {
    struct mtd_info_user info;
    unsigned char page[JOURNAL_PAGE_SIZE];
    unsigned int sequence;

    if (!journal_geometry(device, &info)) return 0;
    int fd = open(device, O_RDWR);
    if (fd < 0) {
        NVRAM_LOGD("journal: open %s fail!!! %s", device, strerror(errno));
        return 0;
    }
    ssize_t n = pread(fd, page, sizeof page, journal_super_offset(&info, misc));
    close(fd);
    if (n != (ssize_t)sizeof page) {
        NVRAM_LOGD("journal: read nvram super page fail, iResult = %d !!!", (int)n);
        return 0;
    }
    memcpy(&sequence, page, sizeof sequence);
    if (sequence != magic) return 0;
    memcpy(&sequence, page + 8, sizeof sequence);
    return sequence;
}

/* Write the super page: magic, 0, sequence + 1, the time (NVM_IncSequenceNum
 * 0x8538..0x548 stores sequence + 1 at +8 and time at +0xc, and leaves +4
 * zero). */
static bool journal_inc(const char* device, unsigned int magic, unsigned int sequence, bool misc) {
    struct mtd_info_user info;
    struct nvram_journal_handle page;
    unsigned int next = sequence + 1;

    if (!journal_geometry(device, &info)) return false;
    memset(&page, 0, sizeof page);
    page.h_magic = magic;
    page.h_sequence = next;
    page.h_utc_time = time(NULL);
    int fd = open(device, O_RDWR);
    if (fd < 0) {
        NVRAM_LOGD("journal: open %s fail!!! %s", device, strerror(errno));
        return false;
    }
    ssize_t w = pwrite(fd, &page, sizeof page, journal_super_offset(&info, misc));
    close(fd);
    if (w != (ssize_t)sizeof page) {
        NVRAM_LOGD("journal: write super page fail, iResult = %d !!!", (int)w);
        return false;
    }
    return true;
}

/* One journal record.  `flag` is what the blob writes at offset 4: 1 for a
 * history record (0x8802), 0 for a misc record (0x8f2c). */
static bool journal_record(const char* device, unsigned int magic, bool misc, unsigned int sequence,
                           const char* func, unsigned int line, const char* log) {
    struct mtd_info_user info;
    struct nvram_journal_handle page;
    char stamp[64];

    if (!journal_geometry(device, &info)) return false;
    off_t off = journal_record_offset(&info, misc, misc ? sequence + 1 : sequence);
    if (off < 0) return false;

    memset(&page, 0, sizeof page);
    page.h_magic = magic;
    page.h_type = 1; /* a record, not a super page */
    page.h_sequence = sequence;
    page.h_utc_time = time(NULL);
    if (func)
        memcpy(page.h_func_name, func,
               strlen(func) < sizeof page.h_func_name ? strlen(func) : sizeof page.h_func_name - 1);
    page.h_func_line = line;
    /* "%s:%s" of ctime() and the caller's text (HistoryLog 0x882c..0x854). */
    if (ctime_r(&page.h_utc_time, stamp) == NULL) stamp[0] = 0;
    snprintf(page.h_log, sizeof page.h_log, "%s:%s", stamp, log ? log : "");
    page.h_log_lengeh = (unsigned int)strlen(page.h_log);

    int fd = open(device, O_RDWR);
    if (fd < 0) {
        NVRAM_LOGD("journal: open log device fail!!! %s", strerror(errno));
        return false;
    }
    ssize_t w = pwrite(fd, &page, sizeof page, off);
    close(fd);
    if (w != (ssize_t)sizeof page) {
        NVRAM_LOGD("journal: write log device fail, iResult = %d !!!", (int)w);
        return false;
    }
    return true;
}

bool NVM_HistoryLog(unsigned int level, const char* func, unsigned int line, const char* log) {
    unsigned int sequence;

    if (level == 0) /* 0x86b0: level 0 answers true and writes */
        return true;
    sequence = NVM_GetSequenceNum();
    if (!journal_record(g_LOG_DEVICE, JOURNAL_MAGIC_HISTORY, false, sequence, func, line, log))
        return false;
    return journal_inc(g_LOG_DEVICE, JOURNAL_MAGIC_HISTORY, sequence, false);
}

bool NVM_MiscLog(unsigned int level, const char* func, unsigned int line, const char* log) {
    unsigned int sequence;

    if (level == 0) return true;
    /* The misc record stores the sequence the getter reports and sits one slot
     * further on; journal_record applies the +1 to the slot. */
    sequence = NVM_MiscGetSeqNum();
    if (!journal_record(g_MISC_DEVICE, JOURNAL_MAGIC_MISC, true, sequence, func, line, log))
        return false;
    return journal_inc(g_MISC_DEVICE, JOURNAL_MAGIC_MISC, sequence, true);
}

unsigned int NVM_GetSequenceNum(void) {
    return journal_get(g_LOG_DEVICE, JOURNAL_MAGIC_HISTORY, false);
}

bool NVM_IncSequenceNum(unsigned int sequence) {
    return journal_inc(g_LOG_DEVICE, JOURNAL_MAGIC_HISTORY, sequence, false);
}

unsigned int NVM_MiscGetSeqNum(void) {
    return journal_get(g_MISC_DEVICE, JOURNAL_MAGIC_MISC, true);
}

bool NVM_MiscIncSeqNum(unsigned int sequence) {
    return journal_inc(g_MISC_DEVICE, JOURNAL_MAGIC_MISC, sequence, true);
}

/* --------------------------------------------------------- backup flags */

/* The last block of the nvram partition holds a small header: the number of
 * AP and MD files that have been backed up.  The stock code reads it back and
 * checks it with the same 0xAA + checksum scheme as the files. */
bool NVM_ComputeBackflagCheckSum(int iFileDesc) {
    if (iFileDesc < 0) {
        NVRAM_LOGD("NVM_ComputeBackflagCheckSum:File desc is wrong");
        return false;
    }
    if (lseek(iFileDesc, 0, SEEK_SET) < 0) {
        NVRAM_LOGD("NVM_ComputeBackflagCheckSum:(check sum)lseek error");
        return false;
    }
    unsigned char buf[JOURNAL_PAGE_SIZE];
    ssize_t n = read(iFileDesc, buf, sizeof buf);
    if (n <= 0) {
        NVRAM_LOGD("NVM_ComputeBackflagCheckSum:Err read Fail(checksum)(ignore):%d", (int)n);
        return false;
    }
    return true;
}

/* The stock check requires a five-byte file, reads five bytes with xor/add
 * alternation starting with xor, then reads a sixth byte as the checksum
 * (0x269c..0x2780).  A five-byte file has no sixth byte, so every regular file
 * answers false; this repeats that behaviour. */
static bool check_back_flag(int iFileDesc, const char* what) {
    struct stat st;
    unsigned int sum = 0;
    int parity = 1;

    if (iFileDesc < 0) {
        NVRAM_LOGD("%s:file desc is wrong(ignore)", what);
        return false;
    }
    if (fstat(iFileDesc, &st) != 0) {
        NVRAM_LOGD("%s:Err fstat(checksum)(ignore)", what);
        return false;
    }
    if (st.st_size != 5) {
        NVRAM_LOGD("%s:file size is wrong", what);
        return false;
    }
    if (lseek(iFileDesc, 0, SEEK_SET) < 0) {
        NVRAM_LOGD("%s:Err seek(checksum)(ignore)", what);
        return false;
    }
    for (int i = 0; i < 5; i++) {
        unsigned char b;
        if (read(iFileDesc, &b, 1) != 1) {
            NVRAM_LOGD("%s:Err read Fail(checksum)(ignore):%d", what, 0);
            return false;
        }
        if (parity)
            sum ^= b;
        else
            sum = (sum + b) & 0xff;
        parity ^= 1;
    }
    unsigned char check;
    if (read(iFileDesc, &check, 1) != 1) {
        NVRAM_LOGD("[NVRAM]:can not read BackupFlag check sum:%d", 0);
        return false;
    }
    return check == (unsigned char)sum;
}

bool NVM_CheckBackFlag(int iFileDesc) {
    return check_back_flag(iFileDesc, "NVM_CheckBackFlag");
}

bool NVM_CheckMDBackFlag(int iFileDesc) {
    return check_back_flag(iFileDesc, "NVM_CheckMDBackFlag");
}

/* NVM_GetBackupFileNum (0x2974) computes BinRegionBlockTotalNum, reads the
 * last block, checks a 4-byte header and reads a 4-byte AP and 2-byte MD
 * count.  The block layout has not been checked against a phone dump, so this
 * refuses and leaves the outputs untouched (SPEC.md, Unknown). */
bool NVM_GetBackupFileNum(unsigned int* iAPBackupFileNum, unsigned short* iMDBackupFileNum) {
    NVRAM_LOGD("Get BackupFileNum:");
    if (iAPBackupFileNum == NULL || iMDBackupFileNum == NULL) {
        NVRAM_LOGD("[NVRAM]:BackupFileNum: bad arg");
        return false;
    }
    if (g_NVRAM_BACKUP_DEVICE[0] == 0) {
        NVRAM_LOGD("[NVRAM]:BackupFileNum: no backup device");
        return false;
    }
    NVRAM_LOGD(
            "[NVRAM]:BackupFileNum: not read, the block that holds the "
            "counters is not decoded (SPEC.md)");
    return false;
}

bool NVM_AddBackupNum(unsigned int iModifiedFileNum, int iSrc) {
    (void)iModifiedFileNum;
    (void)iSrc;
    /* The stock library counts modified files in RAM and folds it into the
     * backup header; the header layout is not decoded (SPEC.md). */
    return true;
}

bool NVM_AddBackupFileNum(unsigned int iLid) {
    (void)iLid;
    return true;
}

/* ------------------------------------------------------------ restore */

/* Deliberate difference: restore entry points check the request and refuse
 * without writing (SPEC.md). */
bool NVM_RestoreFromFiles_OneFile(int file_lid, const char* filename) {
    NVRAM_LOGD("NVM_RestoreFromFiles_OneFile : %d ++", file_lid);
    if (NVM_GetCfgFileTable(file_lid) == NULL) {
        NVRAM_LOGD("NVM_RestoreFromFiles_OneFile: NVM_GetCfgFileTable Fail!!!");
        return false;
    }
    (void)filename;
    NVRAM_LOGD(
            "NVM_RestoreFromFiles_OneFile: not restored, replacing a file "
            "from the backup set is not implemented");
    return false;
}

bool NVM_RestoreFromBinRegion_OneFile(int file_lid, const char* filename) {
    struct mtd_info_user info;
    int fd;

    NVRAM_LOGD("[NVRAM]:NVM_RestoreFromBinRegion_OneFile");
    /* Argument check from 0x64ea: a negative LID needs a file name, any other
     * LID must be in the table. */
    if (file_lid < 0 && filename == NULL) {
        NVRAM_LOGD("[NVRAM]:NVM_RestoreFromBinRegion_OneFile bad arg");
        return false;
    }
    if (file_lid >= 0 && NVM_GetCfgFileTable(file_lid) == NULL) {
        NVRAM_LOGD("[NVRAM]:NVM_RestoreFromBinRegion_OneFile bad arg");
        return false;
    }
    /* Open the backup device where the stock library does (0x6516..0x6552),
     * then stop before the map block whose layout is not verified here. */
    if (g_NVRAM_BACKUP_DEVICE[0] == 0) {
        NVRAM_LOGD("[NVRAM]:NVM_RestoreFromBinRegion_OneFile no backup device");
        return false;
    }
    if (!NVM_GetDeviceInfo(g_NVRAM_BACKUP_DEVICE, &info))
        NVRAM_LOGD("[NVRAM]:NVM_RestoreFromBinRegion_OneFile get device info fail!!!");
    fd = open(g_NVRAM_BACKUP_DEVICE, O_RDWR);
    if (fd < 0) {
        NVRAM_LOGD("[NVRAM]:NVM_RestoreFromBinRegion_OneFile open %s fail!!! %s",
                   g_NVRAM_BACKUP_DEVICE, strerror(errno));
        return false;
    }
    close(fd);
    NVRAM_LOGD(
            "[NVRAM]:NVM_RestoreFromBinRegion_OneFile: not restored, the "
            "map block is not decoded (SPEC.md)");
    return false;
}

/* Data version conversion: a LID without a converter or outside the table
 * answers 0; a LID with a converter is refused here and also answers 0
 * (SPEC.md). */
int NVM_DataVerConvert(int file_lid) {
    NVRAM_LOGD("NVM_DataVerConvert %d  ", file_lid);
    const TCFG_FILE* e = NVM_GetCfgFileTable(file_lid);
    if (e == NULL || e->NVM_DataConvertFunc == NULL) return 0;
    NVRAM_LOGD("Error NVM_DataVerConvert: converting %s is not implemented", e->cFileName);
    return 0;
}

/* (0, 0) needs no conversion and answers true; any other pair is refused and
 * answers false (SPEC.md). */
bool NVM_DataVerConvertAll(unsigned int iOldCommonFileNum, unsigned int iOldCustomFileNum) {
    NVRAM_LOGD("Enter DataConvert All");
    NVRAM_LOGD("iOldCommonFileNum %u iOldCustomFileNum %u", iOldCommonFileNum, iOldCustomFileNum);
    if (iOldCommonFileNum == 0 && iOldCustomFileNum == 0) return true;
    NVRAM_LOGD("Error NVM_DataVerConvert stat: not implemented, no file changed");
    return false;
}

/* NVM_ProtectDataFile (0x6f50): check the size, optionally rewrite the
 * trailer, then verify the file; a LID outside the table answers -1. */
int NVM_ProtectDataFile(int file_lid, bool Setflag) {
    const TCFG_FILE* e = NVM_GetCfgFileTable(file_lid);
    if (e == NULL) {
        NVRAM_LOGD("NVM_CheckFileSize:Wrong file_lid Fail!!!");
        return -1;
    }
    NVRAM_LOGD("NVM_ProtectUserData");
    if (!NVM_CheckFileSize(file_lid, e)) {
        /* 0x7014: repair the record from the backup area or table, then answer
         * 1. */
        NVRAM_LOGD("NVM_ProtectUserData:File Size Error!!!");
        NVRAM_LOGD("NVM_ProtectUserData: Restore or Reset!");
        if (!NVM_RestoreFromFiles_OneFile(file_lid, NULL)) {
            NVRAM_LOGD("NVM_ProtectUserData Restore Fail! Reset!!");
            if (!NVM_ResetFileToDefault(file_lid)) {
                NVRAM_LOGD("NVM_ProtectUserData Reset Fail!!!");
                return 0;
            }
            NVRAM_LOGD("NVM_ProtectUserData Reset Success");
        }
    }
    if (Setflag) {
        NVRAM_LOGD("NVM_ProtectUserData:Set Check Num");
        if (!NVM_SetCheckNo((char*)e->cFileName, 1)) {
            NVRAM_LOGD("NVM_ProtectUserData:Set Check Num Fail!!!");
            return 0;
        }
        NVRAM_LOGD("NVM_ProtectUserData:Set Check Num Success");
    }
    NVRAM_LOGD("NVM_ProtectUserData:Check File");
    if (!NVM_CheckFile(e->cFileName)) {
        NVRAM_LOGD("NVM_ProtectUserData:Check Failed!!!");
        return 0;
    }
    return 1;
}

/* --------------------------------------------- the AllMap/AllFile check */

/*
 * NVM_CheckData_OneFile (0x61c0) walks the old whole-nvram dump files AllMap
 * and AllFile.  Missing files log and return 0; when both exist it compares
 * AllMap's first word with (checksum ^ size), then would restore through
 * NVM_RestoreFromFiles_OneFile, which refuses here.  The checksum alternates
 * XOR/ADD over 32-bit words starting with XOR, plus the trailing 1..3 bytes as
 * one little-endian word (SPEC.md).
 */
#define ALLMAP_PATH NVRAM_DATA_ALLMAP
#define ALLFILE_PATH NVRAM_DATA_ALLFILE

/* 32-bit words, xor on the first one, and the tail bytes as one word. */
static bool allfile_checksum(int fd, long len, unsigned int* out) {
    unsigned char w[4];
    unsigned int sum = 0, parity = 1, tail = 0;
    long words = len / 4;

    for (long i = 0; i < words; i++) {
        unsigned int v;
        if (read(fd, w, 4) != 4) return false;
        memcpy(&v, w, 4);
        if (parity)
            sum ^= v;
        else
            sum += v;
        parity ^= 1;
    }
    long rest = len & 3;
    if (rest) {
        memset(w, 0, sizeof w);
        if (read(fd, w, rest) != rest) return false;
        memcpy(&tail, w, 4);
    }
    *out = sum + tail;
    return true;
}

int NVM_CheckData_OneFile(void* arg0, void* arg1) {
    unsigned int map[3];
    unsigned int sum = 0;
    struct stat st;
    unsigned char stop = 0;
    int skip[17];
    int fd, ret = 0;

    NVRAM_LOGD("[NVM_CheckData_OneFile] start !");

    /* Slots whose files are not checked on this platform (0x61e8..0x6238). */
    memset(skip, 0, sizeof skip);
    if (!nvram_md5_support() && !nvram_evdo_support()) {
        skip[5] = skip[6] = skip[10] = skip[11] = skip[12] = skip[13] = 1;
    } else if (!nvram_md5_support()) {
        skip[5] = skip[6] = skip[13] = 1;
    } else {
        skip[5] = skip[6] = 1;
    }
    if (!nvram_ecci_c2k_support()) skip[14] = skip[15] = skip[16] = 1;

    fd = open(ALLMAP_PATH, O_RDONLY);
    if (fd < 0) {
        NVRAM_LOGD("NVM_GetCheckSum cannot open/create map data");
        goto sum_fail;
    }
    for (int i = 0; i < 3; i++) {
        if (read(fd, &map[i], 4) != 4) {
            NVRAM_LOGD("NVM_GetCheckSum cannot read checksum data");
            close(fd);
            goto sum_fail;
        }
    }
    close(fd);

    if (stat(ALLFILE_PATH, &st) < 0) {
        NVRAM_LOGD("Error NVM_ComputeCheckSum stat ");
        goto sum_fail;
    }
    fd = open(ALLFILE_PATH, O_RDWR);
    if (fd < 0) {
        NVRAM_LOGD("NVM_ComputeCheckSum cannot open data file");
    } else {
        if (!allfile_checksum(fd, (long)st.st_size, &sum))
            NVRAM_LOGD("NVM_GetCheckSum cannot read last checksum data");
        close(fd);
    }
    NVRAM_LOGD("ulCheckSun:%ld", (long)sum);

    if (stat(ALLFILE_PATH, &st) < 0) {
        NVRAM_LOGD("Error NVM_CheckData_OneFile stat ");
        goto sum_fail;
    }
    NVRAM_LOGD("iFileSize:%d", (int)st.st_size);
    NVRAM_LOGD("NVM_CheckData_OneFile:%lx,%lx", (unsigned long)map[0],
               (unsigned long)(sum ^ (unsigned int)st.st_size));
    if (map[0] != (sum ^ (unsigned int)st.st_size)) {
        NVRAM_LOGD("check sum not match!");
        return 0;
    }

    /* On a match the stock code restores the unmarked slots and stops at the
     * first result; here the restore refuses and touches no file. */
    for (int i = 0; i < 17; i++) {
        if (skip[i]) continue;
        if (stop) break;
        ret = NVM_RestoreFromFiles_OneFile(i, NULL) ? 1 : 0;
        stop = 1;
    }
    NVRAM_LOGD("[NVM_CheckData_OneFile] end !");
    return ret;

sum_fail:
    NVRAM_LOGD("[NVM_CheckData_OneFile] GetCheckSum Fail !");
    return 0;
}

/* -------------------------------------------------- boot / permission */

/* Check_FileVerinFirstBoot (0x9818): with a restore flag present the version
 * file is trusted; otherwise regenerate it only when missing, not regular, or
 * not 74 * (max_lid + 1) bytes.  A valid file is left alone. */
bool Check_FileVerinFirstBoot(void) {
    struct stat st;
    const TCFG_FILE* entry;
    int max_lid;

    max_lid = NVM_Init();
    NVRAM_LOGD("Check FILE_VER in first boot");
    if (stat(RESTORE_FLAG_PATH, &st) == 0) return true;
    NVRAM_LOGD("No RestoreFlag");
    entry = NVM_GetCfgFileTable(iFileVerInfoLID);
    if (entry != NULL && stat(entry->cFileName, &st) == 0 && S_ISREG(st.st_mode) &&
        (long long)st.st_size == 74LL * (max_lid + 1))
        return true;
    NVRAM_LOGD("FILE_VER is invalid, generate it manually");
    return NVM_GenerateFileVer(true);
}

/* Change_DataNvramPermission (0x98c8): popen the command, log its output and
 * pclose status, and answer true unless popen/pclose fails. */
bool Change_DataNvramPermission(const char* cmd) {
    char buf[1024];
    char line[1024];
    FILE* p;

    NVRAM_LOGD("Change folder or file permission begin!!");
    snprintf(buf, sizeof buf, "%s", cmd);
    p = popen(buf, "r");
    if (p == NULL) {
        NVRAM_LOGD("exec cmd fail:%s", strerror(errno));
        return false;
    }
    while (fgets(line, sizeof line, p) != NULL) {
        size_t n = strlen(line);
        if (n > 0 && line[n - 1] == '\n') line[n - 1] = 0;
        NVRAM_LOGD("cmd:%s,output:%s", buf, line);
    }
    int status = pclose(p);
    if (status == -1) {
        NVRAM_LOGD("Close file pointer fail:%s", strerror(errno));
        return false;
    }
    NVRAM_LOGD("cmd:%s,child process end status:%d,cmd return value:%d", buf, status,
               (status >> 8) & 0xff);
    return true;
}

/* Check_UpdateStatus (0x9a04): repair the ownership and mode of the record
 * tree when its ids do not match what init sets (SPEC.md). */
bool Check_UpdateStatus(void) {
    static const char data_cmds[4][100] = {
            "chmod 0771 " NVRAM_DATA_APCFG_DIR,
            "chmod 0771 " NVRAM_DATA_APRDEB_DIR,
            "chmod 0771 " NVRAM_DATA_APRDCL_DIR,
            "chmod 0664 " NVRAM_DATA_FILE_VER,
    };
    static const char nvdata_cmds[4][100] = {
            "chmod 0771 " NVDATA_APCFG_DIR,
            "chmod 0771 " NVDATA_APRDEB_DIR,
            "chmod 0771 " NVDATA_APRDCL_DIR,
            "chmod 0664 " NVDATA_FILE_VER,
    };
    struct stat st, st_md, st_bt;
    bool need_fix = true;
    bool ok = true;
    bool md_seen;
    int fd;
    struct mtkoss_config* cfg;
    long system_gid;
    long net_bt_stack_gid;

    NVRAM_LOGD("Check if upgrade status");
    if (stat(NVRAM_DATA_DIR, &st) != 0) {
        NVRAM_LOGD("No data/nvram folder and no need to change permission");
        return true;
    }
    cfg = mtkoss_config_load("nvram");
    system_gid = mtkoss_config_int(cfg, "system_gid", NVRAM_GID_SYSTEM);
    net_bt_stack_gid = mtkoss_config_int(cfg, "net_bt_stack_gid", NVRAM_GID_NET_BT_STACK);
    md_seen = (stat(NVRAM_DATA_MD_NVRAM_DIR, &st_md) == 0);
    if (st.st_gid == (gid_t)system_gid) {
        if (!md_seen) {
            need_fix = false;
        } else if ((st_md.st_uid == 0 || st_md.st_uid == 1000 || st_md.st_uid == 1001) &&
                   (st_md.st_gid == 1000 || st_md.st_gid == 1001)) {
            need_fix = false;
        }
    }
    if (need_fix) {
        NVRAM_LOGD("Upgrade status, need to change all files' permission!!");
        if (!Change_DataNvramPermission("chown -R root:system " NVRAM_DATA_DIR)) {
            NVRAM_LOGD("Fail to change all files' permission when upgrade");
            mtkoss_config_free(cfg);
            return false;
        }
    }

    if (stat(NVRAM_DATA_BT_ADDR, &st_bt) != 0) {
        mtkoss_config_free(cfg);
        return true;
    }
    if (st_bt.st_gid != (gid_t)net_bt_stack_gid) {
        NVRAM_LOGD("Upgrade status, need to change BT file permission!!");
        if (!Change_DataNvramPermission("chown root:net_bt_stack " NVRAM_DATA_BT_ADDR)) {
            NVRAM_LOGD("Fail to change BT group permission when upgrade");
            mtkoss_config_free(cfg);
            return false;
        }
    }
    mtkoss_config_free(cfg);

    /* Use the nvdata paths when its block device can be opened, the data
     * mount symlink paths otherwise. */
    fd = open(g_NVRAM_NVDATA_DEVICE, O_RDONLY);
    for (int i = 0; i < 4; i++) {
        const char* cmd = (fd < 0) ? data_cmds[i] : nvdata_cmds[i];
        if (!Change_DataNvramPermission(cmd)) {
            NVRAM_LOGD(fd < 0 ? "Fail to change BT folder permission when upgrade "
                                "for /data/nvram"
                              : "Fail to change BT folder permission when upgrade "
                                "for /nvdata");
            ok = false;
            break;
        }
    }
    if (fd >= 0) close(fd);
    return ok;
}
