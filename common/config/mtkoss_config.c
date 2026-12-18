// SPDX-License-Identifier: Apache-2.0

#include "mtkoss_config.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

// Configuration files are a few dozen lines; anything past this is ignored.
#define MAX_FILE (64 * 1024)
#define MAX_ENTRIES 512

struct entry {
    const char* key;
    const char* value;
};

struct mtkoss_config {
    char* text;
    int count;
    struct entry entries[MAX_ENTRIES];
};

static char* trim(char* s) {
    while (*s == ' ' || *s == '\t') s++;
    char* end = s + strlen(s);
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r')) end--;
    *end = '\0';
    return s;
}

static char* read_file(const char* path) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return NULL;
    char* buf = malloc(MAX_FILE + 1);
    size_t len = 0;
    while (buf && len < MAX_FILE) {
        ssize_t n = read(fd, buf + len, MAX_FILE - len);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        len += (size_t)n;
    }
    close(fd);
    if (buf) buf[len] = '\0';
    return buf;
}

struct mtkoss_config* mtkoss_config_load_path(const char* path) {
    struct mtkoss_config* cfg = calloc(1, sizeof(*cfg));
    if (!cfg) return NULL;
    cfg->text = path ? read_file(path) : NULL;
    if (!cfg->text) return cfg;

    char* save = NULL;
    for (char* line = strtok_r(cfg->text, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char* s = trim(line);
        if (*s == '\0' || *s == '#') continue;
        char* eq = strchr(s, '=');
        if (!eq) continue;
        *eq = '\0';
        char* key = trim(s);
        if (*key == '\0') continue;
        // A repeated key replaces the earlier value.
        int i;
        for (i = 0; i < cfg->count; i++) {
            if (strcmp(cfg->entries[i].key, key) == 0) break;
        }
        if (i == cfg->count) {
            if (cfg->count == MAX_ENTRIES) continue;
            cfg->count++;
        }
        cfg->entries[i].key = key;
        cfg->entries[i].value = trim(eq + 1);
    }
    return cfg;
}

struct mtkoss_config* mtkoss_config_load(const char* name) {
    char path[PATH_MAX];
    if (!name || strchr(name, '/') ||
        snprintf(path, sizeof(path), "%s/%s.conf", MTKOSS_CONFIG_DIR, name) >= (int)sizeof(path)) {
        return mtkoss_config_load_path(NULL);
    }
    return mtkoss_config_load_path(path);
}

void mtkoss_config_free(struct mtkoss_config* cfg) {
    if (!cfg) return;
    free(cfg->text);
    free(cfg);
}

static const char* lookup(const struct mtkoss_config* cfg, const char* key) {
    if (!cfg || !key) return NULL;
    for (int i = 0; i < cfg->count; i++) {
        if (strcmp(cfg->entries[i].key, key) == 0) return cfg->entries[i].value;
    }
    return NULL;
}

const char* mtkoss_config_str(const struct mtkoss_config* cfg, const char* key, const char* def) {
    const char* v = lookup(cfg, key);
    return v ? v : def;
}

long mtkoss_config_int(const struct mtkoss_config* cfg, const char* key, long def) {
    const char* v = lookup(cfg, key);
    if (!v || *v == '\0') return def;
    char* end;
    errno = 0;
    long n = strtol(v, &end, 0);
    return (errno || *end != '\0') ? def : n;
}

int mtkoss_config_bool(const struct mtkoss_config* cfg, const char* key, int def) {
    const char* v = lookup(cfg, key);
    if (!v) return def;
    static const char* yes[] = {"1", "true", "yes", "on"};
    static const char* no[] = {"0", "false", "no", "off"};
    for (unsigned i = 0; i < sizeof(yes) / sizeof(yes[0]); i++) {
        if (strcasecmp(v, yes[i]) == 0) return 1;
        if (strcasecmp(v, no[i]) == 0) return 0;
    }
    return def;
}

int mtkoss_config_words(const struct mtkoss_config* cfg, const char* key, char* buf,
                        unsigned long buflen, const char** out, int max) {
    const char* v = lookup(cfg, key);
    if (!v || !buf || buflen == 0) return 0;
    if (strlen(v) >= buflen) return 0;
    strcpy(buf, v);
    int n = 0;
    char* save = NULL;
    for (char* w = strtok_r(buf, " \t", &save); w && n < max; w = strtok_r(NULL, " \t", &save)) {
        out[n++] = w;
    }
    return n;
}
