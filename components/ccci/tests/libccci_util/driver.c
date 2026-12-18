// SPDX-License-Identifier: Apache-2.0
/*
 * Differential driver for libccci_util.so.
 *
 * dlopen()s one implementation and calls the exported functions it is supposed
 * to provide, printing a deterministic line per case.  The shell wrapper runs it
 * twice - once for the stock blob, once for our build - under the same LD_PRELOAD
 * shim and compares the two outputs.
 *
 * Usage: driver <path-to-libccci_util.so> [section]
 *        section = all|kcfg|prj|prop|xlog|lenbad   (default: all)
 */
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

struct xlog_record {
    const char* tag_str;
    const char* fmt_str;
    int prio;
};

static void esc(const char* s) {
    const unsigned char* p = (const unsigned char*)s;

    if (!s) {
        printf("(null)");
        return;
    }
    while (*p) {
        if (*p == '\n')
            printf("\\n");
        else if (*p == '\r')
            printf("\\r");
        else if (*p >= 32 && *p < 127)
            putchar(*p);
        else
            printf("\\x%02x", *p);
        p++;
    }
}

static int kcfg(int (*fn)(const char*, char*, int), const char* name, int len) {
    char buf[256];
    int ret;

    memset(buf, 0x41, sizeof(buf));
    ret = fn(name, buf, len);
    buf[255] = 0;
    printf("kcfg name='%s' len=%d ret=%d buf='", name, len, ret);
    esc(buf);
    printf("'\n");
    return 0;
}

static int prj(int (*fn)(const char*, char*, int), const char* name, int len) {
    char buf[256];
    int ret;

    memset(buf, 0x41, sizeof(buf));
    ret = fn(name, buf, len);
    buf[255] = 0;
    printf("prj name='%s' len=%d ret=%d buf='", name, len, ret);
    esc(buf);
    printf("'\n");
    return 0;
}

int main(int argc, char** argv) {
    const char* section = argc > 2 ? argv[2] : "all";
    int do_all;
    void* h;
    int (*q_kcfg)(const char*, char*, int);
    int (*q_prj)(const char*, char*, int);
    int (*p_get)(const char*, char*, const char*);
    int (*p_set)(const char*, const char*);
    int (*p_bool)(const char*, int);
    int32_t (*p_i32)(const char*, int32_t);
    int64_t (*p_i64)(const char*, int64_t);
    int (*xlogf)(int, const struct xlog_record*, ...);
    int (*x_native_xtag)(const char*, int);
    unsigned int (*x_get_level)(void);
    char buf[256];
    int ret;
    static const char* const kcfg_names[] = {
            "modem num",
            "modem en",
            "EVDO_DT_SUPPORT",
            "MTK_LTE_DC_SUPPORT",
            "MTK_ECCI_C2K",
            "total",
            "modem",
            "nope",
            "",
            "[modem en]",
    };
    static const char* const prj_names[] = {
            "BOOTUP_MODE_SLOT1", "BOOTUP_MODE_SLOT2", "MTK_IMS_SUPPORT",
            "MTK_VOLTE_SUPPORT", "MTK_IMS_SUPPORT2",  "",
    };
    static const char* const prop_keys[] = {
            "ro.mtk_enable_md1",    "ro.mtk_ims_support",  "ro.mtk_volte_support",
            "vold.encryption.type", "ril.mux.report.case", "no.such.property.shm",
    };
    unsigned i;

    if (argc < 2) {
        fprintf(stderr, "usage: %s <lib>\n", argv[0]);
        return 2;
    }

    do_all = !strcmp(section, "all");

    h = dlopen(argv[1], RTLD_NOW);
    if (!h) {
        printf("dlopen failed: %s\n", dlerror());
        return 1;
    }

    q_kcfg = (int (*)(const char*, char*, int))dlsym(h, "query_kcfg_setting");
    q_prj = (int (*)(const char*, char*, int))dlsym(h, "query_prj_cfg_setting");
    p_get = (int (*)(const char*, char*, const char*))dlsym(h, "property_get");
    p_set = (int (*)(const char*, const char*))dlsym(h, "property_set");
    p_bool = (int (*)(const char*, int))dlsym(h, "property_get_bool");
    p_i32 = (int32_t(*)(const char*, int32_t))dlsym(h, "property_get_int32");
    p_i64 = (int64_t(*)(const char*, int64_t))dlsym(h, "property_get_int64");
    xlogf = (int (*)(int, const struct xlog_record*, ...))dlsym(h, "__xlog_buf_printf");
    x_native_xtag = (int (*)(const char*, int))dlsym(h, "xlogf_native_xtag_is_on");
    x_get_level = (unsigned int (*)(void))dlsym(h, "xlogf_get_level");

    printf("symbols kcfg=%d prj=%d prog=%d pset=%d pbool=%d pi32=%d pi64=%d xlog=%d\n",
           q_kcfg != NULL, q_prj != NULL, p_get != NULL, p_set != NULL, p_bool != NULL,
           p_i32 != NULL, p_i64 != NULL, xlogf != NULL);

    if (q_kcfg && (do_all || !strcmp(section, "kcfg"))) {
        for (i = 0; i < sizeof(kcfg_names) / sizeof(kcfg_names[0]); i++)
            kcfg(q_kcfg, kcfg_names[i], 92);
        kcfg(q_kcfg, "modem en", 4);
        kcfg(q_kcfg, "modem en", 1);
        kcfg(q_kcfg, "modem en", 0);
    }

    /* negative length: FORTIFY aborts inside vsnprintf in both builds */
    if (q_kcfg && !strcmp(section, "lenbad")) {
        kcfg(q_kcfg, "modem en", -1);
        printf("unreachable\n");
    }

    if (q_prj && (do_all || !strcmp(section, "prj"))) {
        for (i = 0; i < sizeof(prj_names) / sizeof(prj_names[0]); i++) prj(q_prj, prj_names[i], 92);
        prj(q_prj, "BOOTUP_MODE_SLOT1", 2);
        prj(q_prj, "BOOTUP_MODE_SLOT1", 0);
    }

    if (p_get && (do_all || !strcmp(section, "prop"))) {
        for (i = 0; i < sizeof(prop_keys) / sizeof(prop_keys[0]); i++) {
            memset(buf, 0x41, sizeof(buf));
            ret = p_get(prop_keys[i], buf, "deflt");
            buf[255] = 0;
            printf("pget key='%s' ret=%d buf='", prop_keys[i], ret);
            esc(buf);
            printf("'\n");

            memset(buf, 0x41, sizeof(buf));
            ret = p_get(prop_keys[i], buf, "");
            buf[255] = 0;
            printf("pget-empty key='%s' ret=%d buf='", prop_keys[i], ret);
            esc(buf);
            printf("'\n");
        }
    }

    if (p_set && (do_all || !strcmp(section, "prop")))
        printf("pset ret=%d\n", p_set("test.set.key", "value9"));

    if (p_bool && (do_all || !strcmp(section, "prop"))) {
        static const char* const bool_keys[] = {
                "bool.true",    "bool.false", "bool.on",    "bool.off", "bool.yes",
                "bool.no",      "bool.one",   "bool.zero",  "bool.y",   "bool.n",
                "bool.garbage", "bool.empty", "bool.unset",
        };

        for (i = 0; i < sizeof(bool_keys) / sizeof(bool_keys[0]); i++)
            printf("pbool key='%s' def1=%d def0=%d\n", bool_keys[i], p_bool(bool_keys[i], 1),
                   p_bool(bool_keys[i], 0));
    }

    if (p_i32 && (do_all || !strcmp(section, "prop"))) {
        printf("pi32 num=%d hex=%d bad=%d unset=%d\n", p_i32("int.num", 7), p_i32("int.hex", 7),
               p_i32("int.bad", 7), p_i32("int.unset", 7));
    }

    if (p_i64 && (do_all || !strcmp(section, "prop"))) {
        printf("pi64 num=%lld hex=%lld bad=%lld unset=%lld\n", (long long)p_i64("int.num", 7),
               (long long)p_i64("int.hex", 7), (long long)p_i64("int.bad", 7),
               (long long)p_i64("int.unset", 7));
    }

    /*
     * The filter decision is comparable exactly: below the packed default level
     * 0x00223222 (xtag nibble = 2) nothing may be written and -1 is returned.
     */
    if (xlogf && !strcmp(section, "xlogfilter")) {
        static const struct xlog_record rec0 = {"CCCI_TEST", "filtered %d", 0};
        static const struct xlog_record rec1 = {"CCCI_TEST", "filtered %d", 1};
        static const struct xlog_record recNULL = {NULL, "filtered", 1};

        printf("xlog prio0=%d\n", xlogf(3, &rec0, 0));
        printf("xlog prio1=%d\n", xlogf(3, &rec1, 1));
        printf("xlog notag prio1=%d\n", xlogf(0, &recNULL));
    }

    /*
     * Above the threshold both builds try to write; the back end differs (the
     * stock writes xlog pmsg records to /dev/pmsg0, ours goes through liblog),
     * so only "a write was attempted" is compared here.
     */
    if (xlogf && !strcmp(section, "xloglog")) {
        static const struct xlog_record rec2 = {"CCCI_TEST", "xlog %d %s", 2};
        static const struct xlog_record rec4 = {"CCCI_TEST", "xlog %d %s", 4};
        int r2;
        int r4;

        r2 = xlogf(3, &rec2, 42, "arg");
        r4 = xlogf(0, &rec4, 7, "x");
        printf("xlog prio2 attempted=%d\n", r2 < 0 ? 0 : 1);
        printf("xlog prio4 attempted=%d\n", r4 < 0 ? 0 : 1);
    }

    /*
     * The filter decision itself: which of the eight Android priorities pass
     * the packed level word. __xlog_buf_printf uses the native_xtag nibble
     * (bits 12..15 of 0x00223222 = 3), so 0, 1 and 2 are filtered out and 3
     * and above are not. Both values are also printed (the level word, and
     * the same decisions when the level word is read from the node).
     */
    if (!strcmp(section, "xlogthresh")) {
        printf("level=0x%08x\n", x_get_level ? x_get_level() : 0);
        for (i = 0; i < 8; i++)
            printf("prio%d=%d\n", i, x_native_xtag ? x_native_xtag("CCCI_TEST", i) : -1);
        printf("prio4 notag=%d\n", x_native_xtag ? x_native_xtag(NULL, 4) : -1);
    }

    if (xlogf && !strcmp(section, "xlogfatal")) {
        static const struct xlog_record rec7 = {"CCCI_TEST", "fatal", 7};

        printf("xlog prio7=%d\n", xlogf(3, &rec7));
        printf("unreachable\n");
    }

    dlclose(h);
    return 0;
}
