// SPDX-License-Identifier: Apache-2.0
/*
 * libnvram core: start-up, device discovery and the file-handle API.
 * Function addresses refer to the stock blob; see SPEC.md.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <cutils/properties.h>

#include "mtkoss_config.h"
#include "nvram.h"
#include "nvram_log.h"

/* Exported state.  The sizes are ABI: the stock blob has 128-byte device-name
 * buffers and other blobs read them. */
char g_NVRAM_PROINFO_DEVICE[128];
char g_LOG_DEVICE[128];
char g_NVRAM_BACKUP_DEVICE[128];
char g_MISC_DEVICE[128];
char g_NVRAM_NVDATA_DEVICE[128];

int nvram_platform_log_block;
int nvram_platform_resv_block;
int nvram_platform_DM_block;
int nvram_platform_layout_version;
int nvram_platform_header_offset;
int nvram_gpt_flag;
int nvram_init_flag;
int NvRamBlockNum;
int BinRegionBlockTotalNum;
int g_i4MaxNvRamLid;

/* Name -> LID cache, built on first use (NVM_GetLIDByName, offset 0x3350). */
int* gFileNameArray;
static int gFileNameArrayCount;

int gFileStartAddr;
pthread_mutex_t dirlock = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t gFileStartAddrlock = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t recoverlock = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t backuplock = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t generateFileVerlock = PTHREAD_MUTEX_INITIALIZER;

/* ---------------------------------------------------------------- helpers */

/* Create missing parent directories with mode 0771 (0x2284).  The record file
 * itself is created by write_file_atomic() only when data is complete. */
int nvram_mkdir_for_file(const char* path) {
    char tmp[FILENAMELENGTH + 32];
    char* p;
    size_t len;

    if (strlen(path) >= sizeof tmp) {
        errno = ENAMETOOLONG;
        return -1;
    }
    strcpy(tmp, path);
    len = strlen(tmp);
    for (p = tmp + 1; p < tmp + len; p++) {
        if (*p != '/') continue;
        *p = 0;
        if (access(tmp, F_OK) != 0) {
            if (mkdir(tmp, 0771) != 0 && errno != EEXIST) {
                NVRAM_LOGD("mkdir error! %s", strerror(errno));
                *p = '/';
                return -1;
            }
        }
        *p = '/';
    }
    return 0;
}

int open_file_with_dirs(const char* path, int flags, mode_t mode) {
    if (nvram_mkdir_for_file(path) != 0) return -1;
    int fd = open(path, flags, mode);
    /* The stock helper chmods after open (0x22ac, 0x24b6), so the requested
     * mode applies regardless of umask. */
    if (fd >= 0 && (flags & O_CREAT)) {
        if (fchmod(fd, mode) != 0) NVRAM_LOGD("chmod file failed: %s", path);
    }
    return fd;
}

/* ------------------------------------------------------- table and LIDs */

const TCFG_FILE* NVM_GetCfgFileTable(int file_lid) {
    NVRAM_LOGD("NVM_GetCfgFileTable : file_lid = %d", file_lid);
    if (file_lid >= g_i4CFG_File_Count + g_i4CFG_File_Custom_Count) {
        NVRAM_LOGD("NVM_GetCfgFileTable file_lid is over than maximum %d",
                   g_i4CFG_File_Count + g_i4CFG_File_Custom_Count);
        return NULL;
    }
    if (file_lid >= g_i4CFG_File_Count) return &g_akCFG_File_Custom[file_lid - g_i4CFG_File_Count];
    return &g_akCFG_File[file_lid];
}

/* LIDs that live in the platform's separate storage partition. */
bool NVM_InSpecialLidList(int file_lid, int* index) {
    for (int i = 0; i < g_new_nvram_lid_count; i++) {
        if (g_new_nvram_lid[i] == file_lid) {
            if (index) *index = i;
            return true;
        }
    }
    return false;
}

/* Build the name -> LID map once: 132-byte { char name[128]; int lid; }
 * entries in table order. */
static void build_lid_names(void) {
    if (gFileNameArray) return;
    int count = g_i4CFG_File_Count + g_i4CFG_File_Custom_Count;
    char* arr = malloc((size_t)count * 132);
    if (!arr) {
        NVRAM_LOGD("Filename array malloc fail ");
        return;
    }
    int n = 0;
    for (int i = 0; i < g_i4CFG_File_Count; i++, n++) {
        strncpy(arr + n * 132, g_akCFG_File[i].cFileName, 127);
        NVRAM_LOGD("deal with cfgfile =%s,%d", g_akCFG_File[i].cFileName, i);
        memcpy(arr + n * 132 + 128, &i, 4);
    }
    for (int i = 0; i < g_i4CFG_File_Custom_Count; i++, n++) {
        strncpy(arr + n * 132, g_akCFG_File_Custom[i].cFileName, 127);
        NVRAM_LOGD("deal with cfgcustfile =%s,%d", g_akCFG_File_Custom[i].cFileName,
                   g_i4CFG_File_Count + i);
        int lid = g_i4CFG_File_Count + i;
        memcpy(arr + n * 132 + 128, &lid, 4);
    }
    gFileNameArrayCount = n;
    gFileNameArray = (int*)arr;
}

/* Accepts either the full table path or any suffix of it: the stock code
 * compares with strstr(), so "APRDCL/AUXADC" finds the AUXADC record too. */
int NVM_GetLIDByName(char* filename) {
    NVRAM_LOGD("NVM_GetLIDByName %s ", filename);
    NVM_Init();
    build_lid_names();
    if (!gFileNameArray) return -1;
    if (filename == NULL) return -1;
    const char* arr = (const char*)gFileNameArray;
    for (int i = 0; i < gFileNameArrayCount; i++) {
        const char* name = arr + i * 132;
        int lid;
        memcpy(&lid, arr + i * 132 + 128, 4);
        if (strstr(filename, name) || strstr(name, filename)) {
            NVRAM_LOGD("NVRAM: NVM_GetLIDByName Lid =%d ", lid);
            return lid;
        }
    }
    NVRAM_LOGD("NVRAM: Invalide argument for find LID name array! ");
    return -1;
}

/* ---------------------------------------------------------- start-up */

/* Read the block devices of the wanted mount points from an fstab.  The stock
 * binary uses fs_mgr_read_fstab(), whose C API is gone in Android 11, so this
 * parses the same fields directly. */
struct wanted_mount {
    const char* mount_point;
    char* out;
    size_t outlen;
};

static void fstab_read(const char* fstab_path, struct wanted_mount* w, int nw) {
    FILE* f = fopen(fstab_path, "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof line, f) != NULL) {
        char* p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\n' || *p == 0) continue;
        char* save = NULL;
        char* dev = strtok_r(p, " \t\r\n", &save);
        char* mnt = strtok_r(NULL, " \t\r\n", &save);
        if (!dev || !mnt) continue;
        for (int i = 0; i < nw; i++) {
            if (strcmp(mnt, w[i].mount_point) == 0) snprintf(w[i].out, w[i].outlen, "%s", dev);
        }
    }
    fclose(f);
}

/* Address of the backup area inside the raw nvram partition is computed by
 * libfile_op; these two counters are shared with it. */

int NVM_Init(void) {
    NVRAM_PLATFORM_T platform;

    memset(&platform, 0, sizeof platform);
    if (nvram_init_flag) return g_i4MaxNvRamLid;

    if (nvram_emmc_support()) {
        char hw[PROPERTY_VALUE_MAX];
        char path[FILENAMELENGTH];
        property_get(NVRAM_PROP_HARDWARE, hw, "");
        snprintf(path, sizeof path, NVRAM_DATA_FSTAB_FORMAT, hw);
        struct wanted_mount want[] = {
                {NVRAM_MNT_POINT, g_NVRAM_BACKUP_DEVICE, sizeof g_NVRAM_BACKUP_DEVICE},
                {MISC_MNT_POINT, g_MISC_DEVICE, sizeof g_MISC_DEVICE},
                {NVDATA_MNT_POINT, g_NVRAM_NVDATA_DEVICE, sizeof g_NVRAM_NVDATA_DEVICE},
                {PROINFO_MNT_POINT, g_NVRAM_PROINFO_DEVICE, sizeof g_NVRAM_PROINFO_DEVICE},
        };
        fstab_read(path, want, 4);
        if (g_NVRAM_BACKUP_DEVICE[0] == 0 && g_MISC_DEVICE[0] == 0 &&
            g_NVRAM_NVDATA_DEVICE[0] == 0 && g_NVRAM_PROINFO_DEVICE[0] == 0) {
            /* An unreadable fstab is fatal in the stock code. */
            NVRAM_LOGD("failed to read fstab ");
            return -1;
        }
        if (g_NVRAM_BACKUP_DEVICE[0] == 0)
            NVRAM_LOGD("failed to get partition path %s ", NVRAM_MNT_POINT);
        if (g_MISC_DEVICE[0] == 0) NVRAM_LOGD("failed to get misc path %s ", MISC_MNT_POINT);
        if (g_NVRAM_NVDATA_DEVICE[0] == 0)
            NVRAM_LOGD("failed to get nvdata path %s ", NVDATA_MNT_POINT);
        if (g_NVRAM_PROINFO_DEVICE[0] == 0)
            NVRAM_LOGD("failed to get proinfo path %s ", PROINFO_MNT_POINT);
        NVRAM_LOGD("length of g_NVRAM_BACKUP_DEVICE=%d", (int)strlen(g_NVRAM_BACKUP_DEVICE));
        /* With mount points from the fstab the stock code takes the GPT
         * branch of NVM_GetDeviceInfo. */
        nvram_gpt_flag = 1;
    } else {
        struct mtkoss_config* cfg = mtkoss_config_load("nvram");
        snprintf(g_NVRAM_BACKUP_DEVICE, sizeof g_NVRAM_BACKUP_DEVICE, "%s",
                 mtkoss_config_str(cfg, "fallback_nvram_node", NVRAM_DEV_NODE));
        snprintf(g_NVRAM_NVDATA_DEVICE, sizeof g_NVRAM_NVDATA_DEVICE, "%s",
                 mtkoss_config_str(cfg, "fallback_nvram_node", NVRAM_DEV_NODE));
        snprintf(g_MISC_DEVICE, sizeof g_MISC_DEVICE, "%s",
                 mtkoss_config_str(cfg, "fallback_misc_node", MISC_DEV_NODE));
        snprintf(g_NVRAM_PROINFO_DEVICE, sizeof g_NVRAM_PROINFO_DEVICE, "%s",
                 mtkoss_config_str(cfg, "fallback_proinfo_node", PROINFO_DEV_NODE));
        mtkoss_config_free(cfg);
        nvram_gpt_flag = 0;
    }

    /* Probe the backup device geometry at start-up (NVM_GetDeviceInfo at
     * 0x2559) and log the flag when it succeeds. */
    {
        struct mtd_info_user probe;
        if (NVM_GetDeviceInfo(g_NVRAM_BACKUP_DEVICE, &probe))
            NVRAM_LOGD("info nvram_gpt_flag =%d", nvram_gpt_flag);
    }

    nvram_platform_callback(&platform);
    nvram_platform_log_block = platform.log_block;
    nvram_platform_resv_block = platform.resv_block;
    nvram_platform_DM_block = platform.DM_block;
    nvram_platform_layout_version = platform.layout_version;
    nvram_platform_header_offset = platform.header_offset;
    strcpy(g_LOG_DEVICE, g_NVRAM_BACKUP_DEVICE);

    NVRAM_LOGD("nvram_platform_log_block: %d", nvram_platform_log_block);
    NVRAM_LOGD("nvram_platform_resv_block: %d", nvram_platform_resv_block);
    NVRAM_LOGD("nvram_platform_DM_block: %d", nvram_platform_DM_block);
    NVRAM_LOGD("nvram_platform_layout_version: %d", nvram_platform_layout_version);
    NVRAM_LOGD("nvram_platform_header_offset: %d", nvram_platform_header_offset);
    NVRAM_LOGD("g_i4CFG_File_Count: %d", g_i4CFG_File_Count);

    /* Start-up does not read the backup header; the block counters belong to
     * libfile_op, which fills them during a bin-region restore. */

    g_i4MaxNvRamLid = g_i4CFG_File_Count + g_i4CFG_File_Custom_Count;
    NVRAM_LOGD("NVM_Init Max Lid: %d", g_i4MaxNvRamLid);
    nvram_init_flag = 1;
    return g_i4MaxNvRamLid;
}

/* Device geometry (NVM_GetDeviceInfo at 0x2558).  With a GPT platform the
 * sizes are fixed; without one the dumchar driver answers MEMGETINFO. */
bool NVM_GetDeviceInfo(const char* path, struct mtd_info_user* device_info) {
    int fd = open(path, O_RDWR);
    if (fd < 0) {
        NVRAM_LOGD("NVM_GetDeviceInfo : open  %s fail!!! %s", path, strerror(errno));
        return false;
    }
    if (nvram_gpt_flag == 1) {
        memset(device_info, 0, sizeof *device_info);
        device_info->type = NVRAM_MTD_TYPE_NANDFLASH;
        device_info->flags = NVRAM_MTD_FLAG_WRITEABLE;
        device_info->size = (unsigned int)lseek(fd, 0, SEEK_END);
        device_info->erasesize = NVRAM_MTD_ERASE_SIZE;
        device_info->writesize = NVRAM_MTD_WRITE_SIZE;
        device_info->oobsize = NVRAM_MTD_OOB_SIZE;
        close(fd);
        return true;
    }
    if (ioctl(fd, MEMGETINFO, device_info) < 0) {
        NVRAM_LOGD("NVM_GetDeviceInfo : dumchar ioctl fail %s", strerror(errno));
        close(fd);
        return false;
    }
    close(fd);
    return true;
}

bool NVM_EraseDeviceBlock(const char* path, struct erase_info_user erase_info) {
    int fd = open(path, O_RDWR);
    if (fd < 0) {
        NVRAM_LOGD("NVM_EraseDeviceBlock: dumchar open fail!!! %s", strerror(errno));
        return false;
    }
    if (ioctl(fd, MEMERASE, &erase_info) < 0) {
        NVRAM_LOGD("NVM_EraseDeviceBlock: dumchar erase fail! %s", strerror(errno));
        close(fd);
        return false;
    }
    close(fd);
    return true;
}

/* ------------------------------------------------------- file handles */

F_ID NVM_GetFileDesc(int file_lid, int* pRecSize, int* pRecNum, bool IsRead) {
    F_ID id;
    id.iFileDesc = -1;
    id.ifile_lid = file_lid;
    id.bIsRead = IsRead;

    if (!NVM_CheckWritePermission(IsRead, file_lid)) return id;

    /* Deliberate difference: a negative LID is refused instead of reading
     * before the table, as the stock bounds check does (SPEC.md). */
    if (file_lid < 0) {
        NVRAM_LOGD("NVM_GetFileDesc: negative LID %d refused", file_lid);
        return id;
    }

    const TCFG_FILE* entry = NVM_GetCfgFileTable(file_lid);
    if (entry == NULL) {
        NVRAM_LOGD("NVM_GetCfgFileTable Fail!!! ");
        return id;
    }
    (void)NVM_Init();

    if (pRecSize && pRecNum) {
        *pRecSize = entry->i4RecSize;
        *pRecNum = entry->i4RecNum;
    }

    /* The version file is internal bookkeeping: the stock library always
     * returns -1 for this LID, reports the geometry and generates the file if
     * missing. */
    if (file_lid == iFileVerInfoLID) {
        struct stat st;
        if (stat(entry->cFileName, &st) != 0 || st.st_size == 0) {
            if (nvram_mkdir_for_file(entry->cFileName) == 0) (void)NVM_GenerateFileVer(true);
        }
        NVRAM_LOGD("The LID is Reserved, please check lid you used!!!");
        return id;
    }

    /* Special LIDs live in their own partition: open the device and seek to
     * the record's area. */
    int special = -1;
    if (nvram_new_partition_support() && NVM_InSpecialLidList(file_lid, &special)) {
        struct mtd_info_user info;
        char dev[128];
        snprintf(dev, sizeof dev, "%s", g_NVRAM_PROINFO_DEVICE);
        NVRAM_LOGD("New NVRAM partition name is %s.", dev);
        if (!NVM_GetDeviceInfo(dev, &info)) {
            NVRAM_LOGD("[NVRAM]: get device info fail!!!");
            return id;
        }
        unsigned int start = (unsigned int)g_new_nvram_lid[special * 3 + 1];
        unsigned int size = (unsigned int)g_new_nvram_lid[special * 3 + 2];
        if (info.erasesize == 0 || (start % info.erasesize) != 0 || start + size > info.size) {
            NVRAM_LOGD(
                    "Please make sure size for special lid in new nvram "
                    "partition should alignment %d",
                    info.erasesize);
            return id;
        }
        /* Deliberate difference: special LIDs hold identity data, so a write
         * handle is refused (SPEC.md). */
        if (!IsRead) {
            NVRAM_LOGD("NVRAM: refusing a write handle for special lid %d", file_lid);
            return id;
        }
        int sfd = open(dev, O_RDONLY);
        if (sfd < 0) {
            NVRAM_LOGD("Fail to open %s", strerror(errno));
            return id;
        }
        if (lseek(sfd, (off_t)start, SEEK_SET) < 0) {
            close(sfd);
            return id;
        }
        id.iFileDesc = sfd;
        return id;
    }

    if (strcmp(entry->cFileName, "Reserved") == 0) {
        NVRAM_LOGD("The LID is Reserved, please check lid you used!!!");
        return id;
    }
    /* The stock message prints the base name, not the path. */
    {
        const char* slash = strrchr(entry->cFileName, '/');
        NVRAM_LOGD("DEBUG searching LID = %d,%s", file_lid, slash ? slash + 1 : entry->cFileName);
    }

    int fd = open(entry->cFileName, IsRead ? O_RDONLY : O_RDWR);
    if (fd < 0) {
        /* When the restore flag is present the stock library tries the bin
         * region first, then falls through to defaults if the restore fails
         * (0x92ce, 0x9360). */
        if (access(RESTORE_FLAG_PATH, F_OK) == 0) {
            NVRAM_LOGD("File is not exist, try to restore from binregion!!!");
            if (NVM_RestoreFromBinRegion_OneFile(file_lid, NULL)) {
                NVRAM_LOGD("successfully restore.");
                fd = open(entry->cFileName, IsRead ? O_RDONLY : O_RDWR);
                if (fd < 0) {
                    NVRAM_LOGD("Fail to open %s", strerror(errno));
                    return id;
                }
                id.iFileDesc = fd;
                return id;
            }
            NVRAM_LOGD("Restore from binregion failed, writing the defaults");
        }
        NVRAM_LOGD("Create the dir path of %s", entry->cFileName);
        if (nvram_mkdir_for_file(entry->cFileName) != 0) {
            NVRAM_LOGD("Fail to create the path: %s", strerror(errno));
            return id;
        }
        if (!NVM_ResetFileToDefault(file_lid)) {
            NVRAM_LOGD("ResetFileToDefault Failed");
            return id;
        }
        /* Created records from this path are 0660 regardless of umask, as the
         * stock library does. */
        if (chmod(entry->cFileName, 0660) != 0)
            NVRAM_LOGD("chmod %s: %s", entry->cFileName, strerror(errno));
        fd = open(entry->cFileName, IsRead ? O_RDONLY : O_RDWR);
        if (fd < 0) {
            NVRAM_LOGD("Fail to open %s", strerror(errno));
            return id;
        }
    }

    /* An empty record file is filled with defaults atomically.  A file that
     * holds content is never replaced for a size, checksum or version mismatch
     * (SPEC.md, "Deliberate differences"). */
    struct stat fst;
    if (stat(entry->cFileName, &fst) == 0 && fst.st_size == 0) {
        NVRAM_LOGD("%s is empty, writing the default record", entry->cFileName);
        close(fd);
        if (!NVM_ResetFileToDefault(file_lid)) {
            NVRAM_LOGD("ResetFileToDefault Failed");
            return id;
        }
        if (chmod(entry->cFileName, 0660) != 0)
            NVRAM_LOGD("chmod %s: %s", entry->cFileName, strerror(errno));
        (void)NVM_UpdateFileVerNo(file_lid, 2 /* VerAdd */);
        fd = open(entry->cFileName, IsRead ? O_RDONLY : O_RDWR);
        if (fd < 0) {
            NVRAM_LOGD("Fail to open %s", strerror(errno));
            return id;
        }
    }

    /* A version mismatch is recorded but does not replace the file (SPEC.md,
     * "Deliberate differences"). */
    (void)NVM_CmpFileVerNo(file_lid);

    if (!NVM_Enc_Dnc_File(file_lid, 0)) {
        NVRAM_LOGD("Enc/Dnc fail!!!");
        close(fd);
        return id;
    }

    id.iFileDesc = fd;
    return id;
}

bool NVM_CloseFileDesc(F_ID iFileID) {
    if (iFileID.iFileDesc < 0) return false;
    if (close(iFileID.iFileDesc) < 0) return false;
    return true;
}
