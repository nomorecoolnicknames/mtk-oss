// SPDX-License-Identifier: Apache-2.0
/*
 * __xlog_buf_printf - MTK's xlog entry point on top of liblog.
 *
 * The packed tag level comes from /proc/xlog/setfil through XLOGF_GET_LEVEL and
 * falls back to XLOGF_DEFAULT_LEVEL when the node is missing.  The write back
 * end uses liblog.  See SPEC.md, "libccci_util".
 */
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <log/log.h>

#include "ccci_util.h"

unsigned int xlogf_get_level(void) {
    unsigned int level = CCCI_XLOG_DEFAULT_LEVEL;
    int fd;

    fd = open(CCCI_XLOG_SETFIL_NODE, O_RDONLY);
    if (fd >= 0) {
        ioctl(fd, CCCI_XLOG_GET_LEVEL, &level);
        close(fd);
    }
    return level;
}

/* Each helper reads one nibble of the packed level word. */
static int xlog_is_on(int bit, int level) {
    unsigned int packed = xlogf_get_level();

    return (unsigned int)level >= ((packed >> bit) & 0xf);
}

int xlogf_native_tag_is_on(const char* tag, int level) {
    (void)tag;
    return xlog_is_on(8, level);
}

int xlogf_native_xtag_is_on(const char* tag, int level) {
    (void)tag;
    return xlog_is_on(12, level);
}

int xlogf_java_tag_is_on(const char* tag, int level) {
    (void)tag;
    return xlog_is_on(16, level);
}

int xlogf_java_xtag_is_on(const char* tag, int level) {
    (void)tag;
    return xlog_is_on(20, level);
}

int __xlog_buf_printf(int log_id, const struct xlog_record* rec, ...) {
    char tmp[1024];
    const char* tag;
    va_list ap;
    int ret;

    tag = rec->tag_str ? rec->tag_str : "";

    if (!xlogf_native_xtag_is_on(tag, rec->prio)) return -1;

    va_start(ap, rec);
    vsnprintf(tmp, sizeof(tmp), rec->fmt_str, ap);
    va_end(ap);

    ret = __android_log_buf_write(log_id, rec->prio, tag, tmp);

    if (rec->prio == ANDROID_LOG_FATAL) abort();
    return ret;
}
