// SPDX-License-Identifier: Apache-2.0
/*
 * memtrack HAL: GPU memory from the Mali kbase debugfs file and graphics
 * memory from the ION clients directory. SPEC.md §8 has the parsing rules;
 * the kernel formats are in platform/mt6735-k3.18/graphics_memtrack.h.
 */
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <hardware/hardware.h>
#include <hardware/memtrack.h>
#include <log/log.h>

#include "graphics_config.h"
#include "graphics_memtrack.h"
#include "mtkoss_config.h"

#define LOG_TAG_GRAPHIC "memtrack_graphic"
#define FUNC_GRAPHIC "graphic_memtrack_get_memory"

/* Slot limits; exceeding them is refused instead of overflowing (SPEC.md §8). */
#define SLOT_LEN 256
#define MAX_SLOTS 260
#define MAX_NAMES 256
#define LINE_LEN 1024

/* Record flags of the stock HAL (SPEC.md §8). */
#define FLAG_RECORD_0 0x122u
#define FLAG_RECORD_1 0x124u
#define FLAG_GRAPHICS 0x14cu

/* Runtime configuration (graphics.conf) and the strings it owns. */
static struct mtkoss_config* g_cfg;
static int g_cfg_loaded;
static char g_gpu_memory[PATH_MAX];
static char g_ion_clients_dir[PATH_MAX];
static char g_ion_clients_log[PATH_MAX];

/* Exported data of the stock module: directory walk state and record templates. */
char* dir_path = (char*)GRAPHICS_DEFAULT_MEMTRACK_ION_CLIENTS_DIR;
int file_num;
char filename[65536];
struct memtrack_record record_templates[2] = {
        {.size_in_bytes = 0, .flags = FLAG_RECORD_0},
        {.size_in_bytes = 0, .flags = FLAG_RECORD_1},
};

static void copy_setting(char* dst, size_t size, const char* key, const char* def) {
    const char* v;

    if (size == 0) return;
    v = mtkoss_config_str(g_cfg, key, def);
    snprintf(dst, size, "%s", v ? v : def);
}

static void graphics_load_config(void) {
    size_t n;

    if (g_cfg_loaded) return;
    g_cfg_loaded = 1;
    g_cfg = mtkoss_config_load(GRAPHICS_CONFIG_NAME);

    copy_setting(g_gpu_memory, sizeof(g_gpu_memory), GRAPHICS_CFG_MEMTRACK_GPU_MEMORY,
                 GRAPHICS_DEFAULT_MEMTRACK_GPU_MEMORY);
    copy_setting(g_ion_clients_dir, sizeof(g_ion_clients_dir),
                 GRAPHICS_CFG_MEMTRACK_ION_CLIENTS_DIR, GRAPHICS_DEFAULT_MEMTRACK_ION_CLIENTS_DIR);
    n = strlen(g_ion_clients_dir);
    if (n > 0 && g_ion_clients_dir[n - 1] != '/' && n + 1 < sizeof(g_ion_clients_dir)) {
        g_ion_clients_dir[n] = '/';
        g_ion_clients_dir[n + 1] = '\0';
    }
    dir_path = g_ion_clients_dir;
    copy_setting(g_ion_clients_log, sizeof(g_ion_clients_log),
                 GRAPHICS_CFG_MEMTRACK_ION_CLIENTS_LOG, GRAPHICS_DEFAULT_MEMTRACK_ION_CLIENTS_LOG);
    n = strlen(g_ion_clients_log);
    while (n > 0 && g_ion_clients_log[n - 1] == '/') g_ion_clients_log[--n] = '\0';
}

int graphic_memtrack_get_memory(pid_t pid, int type, struct memtrack_record* records,
                                size_t* num_records);

/* Returns 0 on success, -1 when the directory cannot be opened. */
int travel_dir(void) {
    DIR* d;
    struct dirent* e;

    graphics_load_config();
    memset(filename, 0, sizeof(filename));
    file_num = 0;
    d = opendir(dir_path);
    if (d == NULL) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG_GRAPHIC, "open dir: %s.\n", dir_path);
        return -1;
    }
    while ((e = readdir(d)) != NULL) {
        char* slot;

        if (e->d_name[0] == '.') continue;
        if (file_num >= MAX_NAMES) continue;
        slot = filename + (size_t)file_num * SLOT_LEN;
        strcpy(slot, e->d_name);
        file_num++;
    }
    closedir(d);
    return 0;
}

int gl_memtrack_init(void) {
    graphics_load_config();
    return 0;
}

int graphic_memtrack_init(void) {
    graphics_load_config();
    return 0;
}

int mtk_memtrack_init(const struct memtrack_module* module) {
    (void)module;
    gl_memtrack_init();
    graphic_memtrack_init();
    return 0;
}

int gl_memtrack_get_memory(pid_t pid, int type, struct memtrack_record* records,
                           size_t* num_records) {
    FILE* f;
    char line[LINE_LEN];
    size_t n = *num_records;

    (void)type;
    if (n > 2) n = 2;
    *num_records = 2;
    if (n == 0) return 0;

    graphics_load_config();
    f = fopen(g_gpu_memory, "r");
    if (f == NULL) return -errno;

    memcpy(records, record_templates, n * sizeof(record_templates[0]));
    while (fgets(line, sizeof(line), f) != NULL) {
        unsigned int pages, tgid;

        if (line[0] != ' ' || line[1] != ' ') continue;
        if (sscanf(line, MTK_MALI_GPU_MEMORY_SCAN_FMT, &pages, &tgid) != 2) continue;
        if ((unsigned int)pid != tgid) continue;
        records[0].size_in_bytes = 0;
        if (n == 2) records[1].size_in_bytes = (size_t)(unsigned int)(pages << 12);
        break; /* first match only; the stock does not sum */
    }
    fclose(f);
    return 0;
}

int graphic_memtrack_get_memory(pid_t pid, int type, struct memtrack_record* records,
                                size_t* num_records) {
    static char slots[MAX_SLOTS][SLOT_LEN];
    size_t nslots = 0;
    size_t total = 0;
    int i;

    (void)type;
    if (*num_records == 0) {
        *num_records = 1;
        return 0;
    }

    travel_dir(); /* result ignored, as in the stock module */

    for (i = 0; i < file_num && i < MAX_NAMES; i++) {
        char tmp[LINE_LEN];
        const char* name = filename + (size_t)i * SLOT_LEN;

        int v;

        snprintf(tmp, sizeof(tmp), "%s", name);
        strtok(tmp, "-");
        v = atoi(tmp);
        if (v == 0 || v != (int)pid) continue;
        if (nslots >= MAX_SLOTS) break;
        snprintf(slots[nslots], SLOT_LEN, "%s", name);
        nslots++;
    }

    for (i = 0; i < (int)nslots; i++) {
        char path[LINE_LEN];
        char line[LINE_LEN];
        FILE* f;

        snprintf(path, sizeof(path), "%s%s", dir_path, slots[i]);
        f = fopen(path, "r");
        if (f == NULL) {
            int e = errno;

            __android_log_print(ANDROID_LOG_ERROR, LOG_TAG_GRAPHIC, "%s error to open %s/%d: %s\n",
                                FUNC_GRAPHIC, g_ion_clients_log, (int)pid, strerror(e));
            return -e;
        }
        while (fgets(line, sizeof(line), f) != NULL) {
            char token[LINE_LEN];
            int id = 0;
            size_t size = 0;
            int count = 0;

            if (sscanf(line, MTK_ION_CLIENT_SCAN_FMT, token, &id, &size, &count) != 4) continue;
            if (strcmp(token, MTK_ION_MM_HEAP_NAME) != 0) continue;
            /* A zero divisor contributes 0, as in the stock. */
            if (count != 0) total += size / (unsigned int)count;
            __android_log_print(ANDROID_LOG_INFO, LOG_TAG_GRAPHIC,
                                "%s match %d: %s : %d %d %zu %d %d\n", FUNC_GRAPHIC, 4, line,
                                (int)pid, id, size, count, (int)total);
        }
        fclose(f);
    }

    if (*num_records != 0) {
        records[0].size_in_bytes = total;
        records[0].flags = FLAG_GRAPHICS;
    }
    *num_records = 1;
    return 0;
}

int mtk_memtrack_get_memory(const struct memtrack_module* module, pid_t pid, int type,
                            struct memtrack_record* records, size_t* num_records) {
    (void)module;
    switch (type) {
        case MEMTRACK_TYPE_GL:
            return gl_memtrack_get_memory(pid, type, records, num_records);
        case MEMTRACK_TYPE_GRAPHICS:
            return graphic_memtrack_get_memory(pid, type, records, num_records);
        default:
            return -EINVAL;
    }
}

static struct hw_module_methods_t memtrack_module_methods = {
        .open = NULL,
};

struct memtrack_module HAL_MODULE_INFO_SYM = {
        .common =
                {
                        .tag = HARDWARE_MODULE_TAG,
                        .module_api_version = MEMTRACK_MODULE_API_VERSION_0_1,
                        .hal_api_version = HARDWARE_HAL_API_VERSION,
                        .id = MEMTRACK_HARDWARE_MODULE_ID,
                        .name = "MediaTek Memory Tracker HAL",
                        .author = "The Android Open Source Project",
                        .methods = &memtrack_module_methods,
                },
        .init = mtk_memtrack_init,
        .getMemory = mtk_memtrack_get_memory,
};
