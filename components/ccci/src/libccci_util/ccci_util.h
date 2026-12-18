// SPDX-License-Identifier: Apache-2.0
/*
 * libccci_util - the parts of the MediaTek CCCI userspace support library that
 * other blobs still bind to.  See SPEC.md, "libccci_util".
 *
 * Exported symbols: query_kcfg_setting, query_prj_cfg_setting, __xlog_buf_printf,
 * property_get, property_set, property_get_bool, property_get_int32,
 * property_get_int64, property_list, xlogf_get_level and the four is_on helpers.
 */
#ifndef CCCI_UTIL_H
#define CCCI_UTIL_H

#include <stdint.h>
#include <sys/cdefs.h>
#include <sys/system_properties.h>

#include <log/log.h>

#include <ccci_framework.h>
#include <ccci_sysfs.h>
#include <ccci_xlog.h>

#define CCCI_LOG(prio, ...) __android_log_print(prio, "ccci_lib", __VA_ARGS__)

__BEGIN_DECLS

int property_get(const char* key, char* value, const char* default_value);
int property_set(const char* key, const char* value);
int property_get_bool(const char* key, int default_value);
int32_t property_get_int32(const char* key, int32_t default_value);
int64_t property_get_int64(const char* key, int64_t default_value);
int property_list(void (*propfn)(const char* key, const char* value, void* cookie), void* cookie);

int query_kcfg_setting(const char* name, char* buf, int len);
int query_prj_cfg_setting(const char* name, char* buf, int len);

/* struct xlog_record; field order inferred from the stock call sites. */
struct xlog_record {
    const char* tag_str;
    const char* fmt_str;
    int prio;
};

int __xlog_buf_printf(int log_id, const struct xlog_record* rec, ...);
unsigned int xlogf_get_level(void);
int xlogf_native_tag_is_on(const char* tag, int level);
int xlogf_native_xtag_is_on(const char* tag, int level);
int xlogf_java_tag_is_on(const char* tag, int level);
int xlogf_java_xtag_is_on(const char* tag, int level);

__END_DECLS

#endif
