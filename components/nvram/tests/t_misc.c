// SPDX-License-Identifier: Apache-2.0
/*
 * Drive libnvram entry points: partition counters/flags, journal, restore and
 * convert, special LIDs, permission repair and cross-call state.
 * Usage: t_misc <libnvram.so> <command>.  Output is a deterministic transcript.
 */
#include <dlfcn.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "nvram.h"

#define LID_BT 1
#define LID_AUXADC 2

static void hexdump(const char* what, const char* path, long off, int n) {
    unsigned char buf[64];
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        printf("  %s %s: <no file>\n", what, path);
        return;
    }
    ssize_t got = pread(fd, buf, (size_t)n, off);
    close(fd);
    printf("  %s %s @%ld: ", what, path, off);
    if (got <= 0) {
        printf("<%zd>\n", got);
        return;
    }
    for (ssize_t i = 0; i < got; i++) printf("%02x", buf[i]);
    printf("\n");
}

/* Find journal records by magic in a raw partition and print offset and head. */
static void scan_magic(const char* path, unsigned int magic, const char* name) {
    unsigned char buf[4096];
    unsigned char pat[4];
    int found = 0;
    int fd;
    pat[0] = (unsigned char)(magic);
    pat[1] = (unsigned char)(magic >> 8);
    pat[2] = (unsigned char)(magic >> 16);
    pat[3] = (unsigned char)(magic >> 24);
    fd = open(path, O_RDONLY);
    if (fd < 0) {
        printf("  %s %s: <no file>\n", name, path);
        return;
    }
    for (long off = 0; off < 16L * 1024 * 1024; off += 4096) {
        ssize_t n = pread(fd, buf, sizeof buf, off);
        if (n <= 0) break;
        for (ssize_t i = 0; i + 4 <= n; i++) {
            if (memcmp(buf + i, pat, 4) != 0) continue;
            printf("  %s at %ld: ", name, off + i);
            for (int k = 0; k < 32; k++) printf("%02x", buf[i + k]);
            printf("  \"");
            for (int k = 0x10; k < 0x30; k++) {
                unsigned char ch = buf[i + k];
                printf("%c", ch >= 0x20 && ch < 0x7f ? ch : '.');
            }
            printf("\"\n");
            found++;
        }
    }
    if (!found) printf("  %s: none\n", name);
    close(fd);
}

static void file_state(const char* path) {
    struct stat st;
    if (stat(path, &st) != 0) {
        printf("  file %-50s <absent>\n", path);
        return;
    }
    printf("  file %-50s %6lld bytes mode %04o uid %d gid %d\n", path, (long long)st.st_size,
           st.st_mode & 07777, (int)st.st_uid, (int)st.st_gid);
}

static void dump_info(const char* what, const struct mtd_info_user* i) {
    printf("  %s type=%u flags=%#x size=%u erasesize=%#x writesize=%#x "
           "oobsize=%u\n",
           what, i->type, i->flags, i->size, i->erasesize, i->writesize, i->oobsize);
}

int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s <libnvram.so> <command> [probe_lid probe_lid2]\n", argv[0]);
        return 2;
    }
    /* The two out-of-range LIDs the "state" command probes.  They default to
     * the CT07 table (74 LIDs: 74 and 99 are both past the end); run_misc.sh
     * passes the device's own first-past-the-end LID and one far beyond, so
     * the same probe meaning holds on a phone with a different table. */
    int probe1 = argc > 3 ? atoi(argv[3]) : 74;
    int probe2 = argc > 4 ? atoi(argv[4]) : 99;
    setvbuf(stdout, NULL, _IONBF, 0);

    void* h = dlopen(argv[1], RTLD_NOW);
    if (!h) {
        printf("dlopen failed: %s\n", dlerror());
        return 1;
    }

    int (*p_init)(void) = dlsym(h, "NVM_Init");
    bool (*p_devinfo)(const char*, struct mtd_info_user*) = dlsym(h, "NVM_GetDeviceInfo");
    bool (*p_erase)(const char*, struct erase_info_user) = dlsym(h, "NVM_EraseDeviceBlock");
    bool (*p_chnum)(unsigned int*, unsigned short*) = dlsym(h, "NVM_GetBackupFileNum");
    bool (*p_addnum)(unsigned int, int) = dlsym(h, "NVM_AddBackupNum");
    bool (*p_addfile)(unsigned int) = dlsym(h, "NVM_AddBackupFileNum");
    bool (*p_chback)(int) = dlsym(h, "NVM_CheckBackFlag");
    bool (*p_chmdback)(int) = dlsym(h, "NVM_CheckMDBackFlag");
    bool (*p_chsum)(int) = dlsym(h, "NVM_ComputeBackflagCheckSum");
    unsigned int (*p_getseq)(void) = dlsym(h, "NVM_GetSequenceNum");
    bool (*p_incseq)(unsigned int) = dlsym(h, "NVM_IncSequenceNum");
    unsigned int (*p_getmseq)(void) = dlsym(h, "NVM_MiscGetSeqNum");
    bool (*p_incmseq)(unsigned int) = dlsym(h, "NVM_MiscIncSeqNum");
    bool (*p_hlog)(unsigned int, const char*, unsigned int, const char*) =
            dlsym(h, "NVM_HistoryLog");
    bool (*p_mlog)(unsigned int, const char*, unsigned int, const char*) = dlsym(h, "NVM_MiscLog");
    bool (*p_rfiles)(int, const char*) = dlsym(h, "NVM_RestoreFromFiles_OneFile");
    bool (*p_rbin)(int, const char*) = dlsym(h, "NVM_RestoreFromBinRegion_OneFile");
    int (*p_convert)(int) = dlsym(h, "NVM_DataVerConvert");
    bool (*p_convertall)(unsigned int, unsigned int) = dlsym(h, "NVM_DataVerConvertAll");
    int (*p_protect)(int, bool) = dlsym(h, "NVM_ProtectDataFile");
    bool (*p_special)(int, int*) = dlsym(h, "NVM_InSpecialLidList");
    bool (*p_chsize)(int, const void*) = dlsym(h, "NVM_CheckFileSize");
    F_INFO (*p_verinfo)(int) = dlsym(h, "NVM_ReadFileVerInfo");
    bool (*p_reset)(int) = dlsym(h, "NVM_ResetFileToDefault");
    bool (*p_updver)(int, int) = dlsym(h, "NVM_UpdateFileVerNo");
    bool (*p_genver)(bool) = dlsym(h, "NVM_GenerateFileVer");
    bool (*p_chver)(bool) = dlsym(h, "NVM_CheckVerFile");
    bool (*p_updstat)(void) = dlsym(h, "Check_UpdateStatus");
    bool (*p_verfirst)(void) = dlsym(h, "Check_FileVerinFirstBoot");
    int (*p_perm)(const char*) = dlsym(h, "Change_DataNvramPermission");
    F_ID (*p_get)(int, int*, int*, int) = dlsym(h, "NVM_GetFileDesc");
    bool (*p_close)(F_ID) = dlsym(h, "NVM_CloseFileDesc");
    int (*p_mkdirs)(const char*, int, mode_t) = dlsym(h, "open_file_with_dirs");

    const char* cmd = argv[2];
    char* backup_dev = (char*)dlsym(h, "g_NVRAM_BACKUP_DEVICE");
    char* log_dev = (char*)dlsym(h, "g_LOG_DEVICE");

    if (strcmp(cmd, "boot") == 0) {
        int max = p_init ? p_init() : -999;
        printf("init=%d second_init=%d\n", max, p_init ? p_init() : -999);
        printf("  backup_device=\"%s\" log_device=\"%s\"\n", backup_dev ? backup_dev : "(none)",
               log_dev ? log_dev : "(none)");
        char** gv[] = {&backup_dev, &log_dev};
        (void)gv;
        int* gpt = dlsym(h, "nvram_gpt_flag");
        printf("  nvram_gpt_flag=%d\n", gpt ? *gpt : -1);
        struct mtd_info_user info;
        memset(&info, 0, sizeof info);
        bool ok = p_devinfo ? p_devinfo(backup_dev ? backup_dev : "", &info) : false;
        printf("GetDeviceInfo(backup)=%d\n", ok);
        dump_info("info", &info);
        memset(&info, 0, sizeof info);
        ok = p_devinfo ? p_devinfo("/dev/block/mmcblk0p18", &info) : false;
        printf("GetDeviceInfo(nvdata)=%d\n", ok);
        dump_info("info", &info);
        memset(&info, 0, sizeof info);
        ok = p_devinfo ? p_devinfo("/dev/block/mmcblk0p99", &info) : false;
        printf("GetDeviceInfo(missing)=%d\n", ok);
        printf("Check_UpdateStatus=%d\n", p_updstat ? p_updstat() : -999);
        printf("Check_FileVerinFirstBoot=%d\n", p_verfirst ? p_verfirst() : -999);
        file_state("/nvdata/APCFG/APRDCL/FILE_VER");
        return 0;
    }

    if (strcmp(cmd, "backup") == 0) {
        printf("init=%d\n", p_init ? p_init() : -999);
        unsigned int ap = 0xdeadbeef;
        unsigned short md = 0xbeef;
        bool ok = p_chnum ? p_chnum(&ap, &md) : false;
        printf("GetBackupFileNum=%d ap=%u md=%u\n", ok, ap, md);
        printf("AddBackupNum(2,0)=%d\n", p_addnum ? p_addnum(2, 0) : -999);
        printf("AddBackupFileNum(3)=%d\n", p_addfile ? p_addfile(3) : -999);
        ap = 0xdeadbeef;
        md = 0xbeef;
        ok = p_chnum ? p_chnum(&ap, &md) : false;
        printf("GetBackupFileNum(again)=%d ap=%u md=%u\n", ok, ap, md);
        /* Two files shaped like a backup flag page: one with the 0xAA trailer,
         * one without, and an empty one. */
        int fd = open("/nvdata/flag_ok", O_RDWR | O_CREAT | O_TRUNC, 0660);
        unsigned char page[512];
        memset(page, 0x5a, sizeof page);
        page[510] = 0xAA;
        page[511] = 0x17;
        if (write(fd, page, sizeof page) < 0) printf("  write failed\n");
        printf("CheckBackFlag(0xaa trailer)=%d\n", p_chback ? p_chback(fd) : -999);
        printf("CheckMDBackFlag(0xaa trailer)=%d\n", p_chmdback ? p_chmdback(fd) : -999);
        printf("ComputeBackflagCheckSum(0xaa)=%d\n", p_chsum ? p_chsum(fd) : -999);
        close(fd);
        fd = open("/nvdata/flag_bad", O_RDWR | O_CREAT | O_TRUNC, 0660);
        memset(page, 0x5a, sizeof page);
        page[510] = 0x55;
        if (write(fd, page, sizeof page) < 0) printf("  write failed\n");
        printf("CheckBackFlag(0x55 trailer)=%d\n", p_chback ? p_chback(fd) : -999);
        printf("ComputeBackflagCheckSum(0x55)=%d\n", p_chsum ? p_chsum(fd) : -999);
        close(fd);
        fd = open("/nvdata/flag_empty", O_RDWR | O_CREAT | O_TRUNC, 0660);
        printf("CheckBackFlag(empty)=%d\n", p_chback ? p_chback(fd) : -999);
        printf("CheckMDBackFlag(empty)=%d\n", p_chmdback ? p_chmdback(fd) : -999);
        printf("ComputeBackflagCheckSum(empty)=%d\n", p_chsum ? p_chsum(fd) : -999);
        printf("CheckBackFlag(-1)=%d\n", p_chback ? p_chback(-1) : -999);
        printf("CheckBackFlag(999)=%d\n", p_chback ? p_chback(999) : -999);
        close(fd);
        /* The five shapes the blob distinguishes: 5 and 6 bytes, with the
         * add/xor parity the same rule as a record file's trailer (xor first)
         * and one wrong parity.  bytes 01 02 03 04 05 -> parity 01. */
        static const unsigned char shapes[4][6] = {
                {0x01, 0x02, 0x03, 0x04, 0x05, 0x01}, /* 6 bytes, right parity */
                {0x01, 0x02, 0x03, 0x04, 0x05, 0x02}, /* 6 bytes, wrong parity */
                {0x01, 0x02, 0x03, 0x04, 0x05, 0x00}, /* 5 bytes, no checksum */
                {0x01, 0x02, 0x03, 0x04, 0x05, 0x01}, /* 5+1, right parity again */
        };
        const int sizes[4] = {6, 6, 5, 6};
        for (int k = 0; k < 4; k++) {
            char path[64];
            snprintf(path, sizeof path, "/nvdata/shape%d", k);
            fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0660);
            if (write(fd, shapes[k], (size_t)sizes[k]) < (ssize_t)sizes[k])
                printf("  write failed\n");
            printf("CheckBackFlag(shape%d, %d bytes, parity %02x)=%d\n", k, sizes[k], shapes[k][5],
                   p_chback ? p_chback(fd) : -999);
            printf("CheckMDBackFlag(shape%d)=%d\n", k, p_chmdback ? p_chmdback(fd) : -999);
            close(fd);
        }
        printf("GetBackupFileNum(NULL,NULL)=%d\n", p_chnum ? p_chnum(NULL, NULL) : -999);
        hexdump("partition head", "/dev/block/mmcblk0p2", 0, 32);
        hexdump("partition tail", "/dev/block/mmcblk0p2", 16 * 1024 * 1024 - 32, 32);
        return 0;
    }

    if (strcmp(cmd, "logs") == 0) {
        printf("init=%d\n", p_init ? p_init() : -999);
        printf("GetSequenceNum=%u\n", p_getseq ? p_getseq() : 0);
        printf("IncSequenceNum(0x11)=%d\n", p_incseq ? p_incseq(0x11) : -999);
        printf("GetSequenceNum(after)=%u\n", p_getseq ? p_getseq() : 0);
        printf("MiscGetSeqNum=%u\n", p_getmseq ? p_getmseq() : 0);
        printf("MiscIncSeqNum(0x22)=%d\n", p_incmseq ? p_incmseq(0x22) : -999);
        printf("MiscGetSeqNum(after)=%u\n", p_getmseq ? p_getmseq() : 0);
        printf("HistoryLog=%d\n", p_hlog ? p_hlog(3, "t_misc", 42, "hello") : -999);
        printf("MiscLog=%d\n", p_mlog ? p_mlog(3, "t_misc", 43, "world") : -999);
        int* logblk = dlsym(h, "nvram_platform_log_block");
        int* resvblk = dlsym(h, "nvram_platform_resv_block");
        int* layout = dlsym(h, "nvram_platform_layout_version");
        int* hdr = dlsym(h, "nvram_platform_header_offset");
        printf("  platform log_block=%d resv_block=%d layout_version=%d "
               "header_offset=%d\n",
               logblk ? *logblk : -1, resvblk ? *resvblk : -1, layout ? *layout : -1,
               hdr ? *hdr : -1);
        /* Where the journal went, in both raw partitions. */
        scan_magic("/dev/block/mmcblk0p2", 0x5a5a7b7bu, "history record");
        scan_magic("/dev/block/mmcblk0p2", 0x4d52564eu, "misc record on nvram");
        scan_magic("/dev/block/mmcblk0p6", 0x4d52564eu, "misc record on misc");
        scan_magic("/dev/block/mmcblk0p6", 0x5a5a7b7bu, "history record on misc");
        return 0;
    }

    if (strcmp(cmd, "restore") == 0) {
        printf("init=%d\n", p_init ? p_init() : -999);
        int lids[] = {0, LID_BT, LID_AUXADC, 53, 54, 74, 99, -1};
        for (unsigned i = 0; i < sizeof lids / sizeof lids[0]; i++) {
            printf("RestoreFromFiles_OneFile(%d,NULL)=%d\n", lids[i],
                   p_rfiles ? p_rfiles(lids[i], NULL) : -999);
            printf("RestoreFromBinRegion_OneFile(%d,NULL)=%d\n", lids[i],
                   p_rbin ? p_rbin(lids[i], NULL) : -999);
        }
        printf("RestoreFromBinRegion_OneFile(-1,md path)=%d\n",
               p_rbin ? p_rbin(-1, "/nvdata/md/NVRAM/CONFIG") : -999);
        printf("RestoreFromBinRegion_OneFile(-1,NULL)=%d\n", p_rbin ? p_rbin(-1, NULL) : -999);
        printf("DataVerConvert(%d)=%d\n", LID_BT, p_convert ? p_convert(LID_BT) : -999);
        printf("DataVerConvert(%d)=%d\n", LID_AUXADC, p_convert ? p_convert(LID_AUXADC) : -999);
        printf("DataVerConvert(99)=%d\n", p_convert ? p_convert(99) : -999);
        printf("DataVerConvertAll(52,25)=%d\n", p_convertall ? p_convertall(52, 25) : -999);
        printf("DataVerConvertAll(0,0)=%d\n", p_convertall ? p_convertall(0, 0) : -999);
        file_state("/nvdata/APCFG/APRDEB/BT_Addr");
        return 0;
    }

    if (strcmp(cmd, "flags") == 0) {
        printf("init=%d\n", p_init ? p_init() : -999);
        for (int lid = 0; lid <= 4; lid++) {
            int idx = -1;
            bool in = p_special ? p_special(lid, &idx) : false;
            printf("InSpecialLidList(%d)=%d index=%d\n", lid, in, idx);
        }
        int idx = -1;
        printf("InSpecialLidList(99)=%d index=%d\n", p_special ? p_special(99, &idx) : -999, idx);
        printf("InSpecialLidList(1,NULL)=%d\n", p_special ? p_special(1, NULL) : -999);
        printf("ProtectDataFile(%d,true)=%d\n", LID_BT, p_protect ? p_protect(LID_BT, true) : -999);
        printf("ProtectDataFile(%d,false)=%d\n", LID_BT,
               p_protect ? p_protect(LID_BT, false) : -999);
        printf("ProtectDataFile(99,true)=%d\n", p_protect ? p_protect(99, true) : -999);
        /* The entry has to be the one for this LID: NVM_GetCfgFileTable is the
         * exported way to get it, and passing the array base would ask about
         * LID 0's record (which is a different file, a different answer). */
        {
            const void* (*p_table)(int) = dlsym(h, "NVM_GetCfgFileTable");
            const void* entry = p_table ? p_table(LID_BT) : NULL;
            printf("CheckFileSize(%d,entry)=%d\n", LID_BT,
                   p_chsize && entry ? p_chsize(LID_BT, entry) : -999);
        }
        F_INFO fi;
        memset(&fi, 0, sizeof fi);
        if (p_verinfo) {
            fi = p_verinfo(LID_BT);
            printf("ReadFileVerInfo(%d) ver=%02x%02x%02x%02x name=\"%.*s\" "
                   "recsize=%d recnum=%d maxlid=%d\n",
                   LID_BT, (unsigned char)fi.cFileVer[0], (unsigned char)fi.cFileVer[1],
                   (unsigned char)fi.cFileVer[2], (unsigned char)fi.cFileVer[3], FILENAMELENGTH,
                   fi.cFileName, fi.i4RecSize, fi.i4RecNum, fi.i4MaxFileLid);
        }
        printf("ResetFileToDefault(%d)=%d\n", LID_BT, p_reset ? p_reset(LID_BT) : -999);
        file_state("/nvdata/APCFG/APRDEB/BT_Addr");
        printf("ResetFileToDefault(99)=%d\n", p_reset ? p_reset(99) : -999);
        printf("ResetFileToDefault(-1)=%d\n", p_reset ? p_reset(-1) : -999);
        return 0;
    }

    if (strcmp(cmd, "version") == 0) {
        printf("init=%d\n", p_init ? p_init() : -999);
        printf("CheckVerFile(false)=%d\n", p_chver ? p_chver(false) : -999);
        printf("UpdateFileVerNo(1,0)=%d\n", p_updver ? p_updver(1, 0) : -999);
        file_state("/nvdata/APCFG/APRDCL/FILE_VER");
        printf("UpdateFileVerNo(1,1)=%d\n", p_updver ? p_updver(1, 1) : -999);
        file_state("/nvdata/APCFG/APRDCL/FILE_VER");
        printf("GenerateFileVer(false)=%d\n", p_genver ? p_genver(false) : -999);
        file_state("/nvdata/APCFG/APRDCL/FILE_VER");
        printf("CheckVerFile(true)=%d\n", p_chver ? p_chver(true) : -999);
        printf("Change_DataNvramPermission(true)=%d\n", p_perm ? p_perm("true") : -999);
        printf("Change_DataNvramPermission(false)=%d\n", p_perm ? p_perm("false") : -999);
        return 0;
    }

    if (strcmp(cmd, "erase") == 0) {
        printf("init=%d\n", p_init ? p_init() : -999);
        hexdump("before", backup_dev ? backup_dev : "", 0x20000, 16);
        struct erase_info_user e;
        e.start = 0x20000;
        e.length = 0x20000;
        printf("EraseDeviceBlock(backup, 0x20000+0x20000)=%d\n",
               p_erase ? p_erase(backup_dev ? backup_dev : "", e) : -999);
        hexdump("after", backup_dev ? backup_dev : "", 0x20000, 16);
        e.start = 0;
        e.length = 0;
        printf("EraseDeviceBlock(backup, 0+0)=%d\n",
               p_erase ? p_erase(backup_dev ? backup_dev : "", e) : -999);
        printf("EraseDeviceBlock(missing, 0+4096)=%d\n",
               p_erase ? p_erase("/dev/block/mmcblk0p99", e) : -999);
        return 0;
    }

    if (strcmp(cmd, "state") == 0) {
        int max = p_init ? p_init() : -999;
        printf("init=%d\n", max);
        int rs = -1, rn = -1;
        F_ID a = p_get(LID_BT, &rs, &rn, 1);
        printf("get(read) fd=%d lid=%d isread=%d recsize=%d recnum=%d\n", a.iFileDesc, a.ifile_lid,
               (int)a.bIsRead, rs, rn);
        F_ID b = p_get(LID_BT, &rs, &rn, 1);
        printf("get(read,second) fd=%d lid=%d same_fd=%d\n", b.iFileDesc, b.ifile_lid,
               b.iFileDesc == a.iFileDesc);
        F_ID c = p_get(LID_BT, &rs, &rn, 0);
        printf("get(write,while read open) fd=%d lid=%d recsize=%d\n", c.iFileDesc, c.ifile_lid,
               rs);
        printf("close(read1)=%d\n", p_close(a));
        printf("close(read1,again)=%d\n", p_close(a));
        printf("close(write)=%d\n", p_close(c));
        printf("close(read2)=%d\n", p_close(b));
        F_ID bad;
        bad.iFileDesc = -1;
        bad.ifile_lid = LID_BT;
        bad.bIsRead = 1;
        printf("close(fd=-1)=%d\n", p_close(bad));
        bad.iFileDesc = 41;
        printf("close(fd=41)=%d\n", p_close(bad));
        printf("get(lid=-1)=%d\n", p_get(-1, &rs, &rn, 1).iFileDesc);
        printf("get(lid=%d)=%d\n", probe1, p_get(probe1, &rs, &rn, 1).iFileDesc);
        printf("get(lid=%d)=%d\n", probe2, p_get(probe2, &rs, &rn, 1).iFileDesc);
        int r = p_mkdirs ? p_mkdirs("/nvdata/APCFG/APRDCL/deep/er/file", O_RDWR | O_CREAT, 0660)
                         : -999;
        printf("open_file_with_dirs(new)=%d\n", r);
        if (r >= 0) close(r);
        file_state("/nvdata/APCFG/APRDCL/deep/er/file");
        return 0;
    }

    fprintf(stderr, "unknown command %s\n", cmd);
    return 2;
}
