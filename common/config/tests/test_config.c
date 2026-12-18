// SPDX-License-Identifier: Apache-2.0

#include <stdio.h>
#include <string.h>

#include "mtkoss_config.h"

static int failures;

#define CHECK(cond)                                                \
    do {                                                           \
        if (!(cond)) {                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                            \
        }                                                          \
    } while (0)

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    struct mtkoss_config* c = mtkoss_config_load_path(argv[1]);
    CHECK(c != NULL);
    CHECK(strcmp(mtkoss_config_str(c, "node", "x"), "/dev/example0") == 0);
    CHECK(strcmp(mtkoss_config_str(c, "spaced", "x"), "a value with spaces") == 0);
    CHECK(strcmp(mtkoss_config_str(c, "missing", "def"), "def") == 0);
    CHECK(strcmp(mtkoss_config_str(c, "empty", "def"), "") == 0);
    CHECK(mtkoss_config_int(c, "hex", 0) == 0x40);
    CHECK(mtkoss_config_int(c, "negative", 0) == -3);
    CHECK(mtkoss_config_int(c, "junk", 7) == 7);
    CHECK(mtkoss_config_int(c, "empty", 9) == 9);
    CHECK(mtkoss_config_int(c, "repeated", 0) == 2);
    CHECK(mtkoss_config_bool(c, "on", 0) == 1);
    CHECK(mtkoss_config_bool(c, "off", 1) == 0);
    CHECK(mtkoss_config_bool(c, "junk", 1) == 1);
    CHECK(strcmp(mtkoss_config_str(c, "# not a key", "def"), "def") == 0);

    char buf[64];
    const char* w[4];
    CHECK(mtkoss_config_words(c, "list", buf, sizeof(buf), w, 4) == 3);
    CHECK(strcmp(w[0], "one") == 0 && strcmp(w[2], "three") == 0);
    CHECK(mtkoss_config_words(c, "list", buf, sizeof(buf), w, 2) == 2);
    CHECK(mtkoss_config_words(c, "list", buf, 4, w, 4) == 0);
    mtkoss_config_free(c);

    // Absent files and bad names give an empty configuration, never NULL.
    c = mtkoss_config_load_path("/nonexistent/x.conf");
    CHECK(c && strcmp(mtkoss_config_str(c, "node", "def"), "def") == 0);
    mtkoss_config_free(c);
    c = mtkoss_config_load("../escape");
    CHECK(c && mtkoss_config_int(c, "hex", 5) == 5);
    mtkoss_config_free(c);
    mtkoss_config_free(NULL);

    printf("%s\n", failures ? "config: FAILED" : "config: all checks passed");
    return failures ? 1 : 0;
}
