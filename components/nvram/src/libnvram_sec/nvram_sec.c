// SPDX-License-Identifier: Apache-2.0
/*
 * libnvram_sec: write permission check and the unimplemented encryption hooks.
 * The protect list is empty and the weak encryption hooks return 0 (SPEC.md).
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

#include "nvram.h"
#include "nvram_log.h"

int sec_nvram_enc(int file_lid, char* buf, int len) {
    (void)file_lid;
    (void)buf;
    (void)len;
    return 0;
}

int sec_nvram_dec(int file_lid, char* buf, int len) {
    (void)file_lid;
    (void)buf;
    (void)len;
    return 0;
}

int NVM_CheckWritePermission(int isRead, int file_lid) {
    char mode[4];
    int allowed = 0;

    int fd = open(NVRAM_BOOT_MODE_PATH, O_RDONLY);
    if (fd < 0) {
        NVRAM_LOGD("fail to open %s: ", NVRAM_BOOT_MODE_PATH);
        return 0;
    }
    ssize_t n = read(fd, mode, 3);
    if (n <= 0) {
        NVRAM_LOGD("fail to read %s", NVRAM_BOOT_MODE_PATH);
        close(fd);
        return 0;
    }
    close(fd);
    allowed = (mode[0] != NVRAM_BOOT_MODE_ADVMETA);
    if (allowed) return 1;
    if (isRead != 0) return 1;
    for (int i = 0; i < g_i4CFG_File_Protect_Count; i++) {
        if (i == file_lid) break;
    }
    return 1;
}

int NVM_Enc_Dnc_File(int file_lid, int encOrDnc) {
    (void)file_lid;
    (void)encOrDnc;
    NVRAM_LOGD("no need to enc/dnc");
    return 1;
}
