// SPDX-License-Identifier: Apache-2.0
//
// Per-device values read at run time, so one build of a component serves every phone of a
// platform. A device ships /vendor/etc/mtkoss/<name>.conf; a missing file or key gives the
// caller's default, which is the platform's usual value.
//
// File format, one setting per line:
//     # comment
//     key = value with spaces
// Keys are case-sensitive; leading and trailing blanks are dropped; later lines win.

#ifndef MTKOSS_CONFIG_H
#define MTKOSS_CONFIG_H

#ifdef __cplusplus
extern "C" {
#endif

#ifndef MTKOSS_CONFIG_DIR
#define MTKOSS_CONFIG_DIR "/vendor/etc/mtkoss"
#endif

struct mtkoss_config;

// Never returns NULL: an absent or unreadable file gives an empty configuration.
struct mtkoss_config* mtkoss_config_load(const char* name);
// Same, from an explicit path (tests, tools).
struct mtkoss_config* mtkoss_config_load_path(const char* path);
void mtkoss_config_free(struct mtkoss_config* cfg);

const char* mtkoss_config_str(const struct mtkoss_config* cfg, const char* key, const char* def);
long mtkoss_config_int(const struct mtkoss_config* cfg, const char* key, long def);
// true/yes/on/1 and false/no/off/0; anything else gives def.
int mtkoss_config_bool(const struct mtkoss_config* cfg, const char* key, int def);

// Splits a value on blanks: returns the number of words stored in out (at most max).
// The words point into buf, which receives a copy of the value.
int mtkoss_config_words(const struct mtkoss_config* cfg, const char* key, char* buf,
                        unsigned long buflen, const char** out, int max);

#ifdef __cplusplus
}
#endif

#endif  // MTKOSS_CONFIG_H
