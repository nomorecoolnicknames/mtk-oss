// SPDX-License-Identifier: Apache-2.0
/*
 * Differential driver for libfmjni.so.
 *
 * Loads a library, supplies a minimal fake JavaVM/JNIEnv so JNI_OnLoad runs,
 * records the registered native methods, and drives the scenarios named on
 * the command line.  The same binary runs the stock blob and the replacement;
 * stdout and the shim trace are compared by tests/run.sh.
 */
#include <dlfcn.h>
#include <errno.h>
#include <jni.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fm_kernel.h"

struct RegisteredMethod {
    char name[64];
    char signature[64];
    void* fn;
};

static RegisteredMethod g_methods[32];
static int g_nmethods;
static char g_class_name[128];

struct FakeArray {
    int kind; /* 1 byte, 2 short */
    int len;
    unsigned char data[1024];
};

static FakeArray g_arrays[32];
static int g_narrays;

static JNINativeInterface g_iface;
static JNIInvokeInterface g_invoke;
static _JNIEnv g_env_obj;
static _JavaVM g_vm_obj;

static FakeArray* find_array(const void* p) {
    int i;
    for (i = 0; i < g_narrays; i++) {
        if ((const void*)&g_arrays[i] == p) {
            return &g_arrays[i];
        }
    }
    return NULL;
}

static void print_byte_array(const char* what, jbyteArray a) {
    FakeArray* f;
    int i;
    if (!a) {
        printf("%s -> NULL\n", what);
        return;
    }
    f = find_array((const void*)a);
    if (!f) {
        printf("%s -> BADARRAY\n", what);
        return;
    }
    printf("%s -> len=%d hex=", what, f->len);
    for (i = 0; i < f->len; i++) {
        printf("%02x", f->data[i]);
    }
    printf("\n");
}

static void print_short_array(const char* what, jshortArray a) {
    FakeArray* f;
    int i;
    if (!a) {
        printf("%s -> NULL\n", what);
        return;
    }
    f = find_array((const void*)a);
    if (!f) {
        printf("%s -> BADARRAY\n", what);
        return;
    }
    printf("%s -> len=%d vals=", what, f->len);
    for (i = 0; i < f->len; i++) {
        jshort v;
        memcpy(&v, f->data + 2 * i, 2);
        printf("%s%d", i ? "," : "", (int)v);
    }
    printf("\n");
}

static jclass fake_FindClass(JNIEnv* env, const char* name) {
    (void)env;
    strncpy(g_class_name, name ? name : "", sizeof(g_class_name) - 1);
    g_class_name[sizeof(g_class_name) - 1] = 0;
    return (jclass)(uintptr_t)0x1001;
}

static void fake_ExceptionDescribe(JNIEnv* env) {
    (void)env;
}

static void fake_ExceptionClear(JNIEnv* env) {
    (void)env;
}

static jboolean fake_ExceptionCheck(JNIEnv* env) {
    (void)env;
    return JNI_FALSE;
}

static jint fake_RegisterNatives(JNIEnv* env, jclass clazz, const JNINativeMethod* methods,
                                 jint nMethods) {
    int i;
    (void)env;
    (void)clazz;
    g_nmethods = 0;
    for (i = 0; i < (int)nMethods && i < (int)(sizeof(g_methods) / sizeof(g_methods[0])); i++) {
        strncpy(g_methods[i].name, methods[i].name ? methods[i].name : "",
                sizeof(g_methods[i].name) - 1);
        strncpy(g_methods[i].signature, methods[i].signature ? methods[i].signature : "",
                sizeof(g_methods[i].signature) - 1);
        g_methods[i].fn = methods[i].fnPtr;
        g_nmethods++;
    }
    return 0;
}

static jbyteArray fake_NewByteArray(JNIEnv* env, jsize len) {
    FakeArray* f;
    (void)env;
    if (g_narrays >= (int)(sizeof(g_arrays) / sizeof(g_arrays[0])) || len < 0) {
        return NULL;
    }
    f = &g_arrays[g_narrays];
    memset(f, 0, sizeof(*f));
    f->kind = 1;
    f->len = (int)len;
    if (f->len > (int)sizeof(f->data)) {
        f->len = (int)sizeof(f->data);
    }
    g_narrays++;
    return (jbyteArray)(void*)f;
}

static jshortArray fake_NewShortArray(JNIEnv* env, jsize len) {
    FakeArray* f;
    (void)env;
    if (g_narrays >= (int)(sizeof(g_arrays) / sizeof(g_arrays[0])) || len < 0) {
        return NULL;
    }
    f = &g_arrays[g_narrays];
    memset(f, 0, sizeof(*f));
    f->kind = 2;
    f->len = (int)len;
    if (f->len * 2 > (int)sizeof(f->data)) {
        f->len = (int)(sizeof(f->data) / 2);
    }
    g_narrays++;
    return (jshortArray)(void*)f;
}

static void fake_SetByteArrayRegion(JNIEnv* env, jbyteArray a, jsize start, jsize len,
                                    const jbyte* buf) {
    FakeArray* f;
    (void)env;
    f = find_array((const void*)a);
    if (!f || start < 0 || len < 0 || start + len > f->len) {
        return;
    }
    if (len && buf) {
        memcpy(f->data + start, buf, (size_t)len);
    }
}

static void fake_SetShortArrayRegion(JNIEnv* env, jshortArray a, jsize start, jsize len,
                                     const jshort* buf) {
    FakeArray* f;
    (void)env;
    f = find_array((const void*)a);
    if (!f || start < 0 || len < 0 || start + len > f->len) {
        return;
    }
    if (len && buf) {
        memcpy(f->data + 2 * start, buf, (size_t)len * 2);
    }
}

static jint fake_GetEnv(JavaVM* vm, void** penv, jint version) {
    (void)vm;
    (void)version;
    *penv = (void*)&g_env_obj;
    return JNI_OK;
}

static void init_jni(void) {
    memset(&g_iface, 0, sizeof(g_iface));
    memset(&g_invoke, 0, sizeof(g_invoke));
    memset(&g_env_obj, 0, sizeof(g_env_obj));
    memset(&g_vm_obj, 0, sizeof(g_vm_obj));
    g_iface.FindClass = fake_FindClass;
    g_iface.ExceptionCheck = fake_ExceptionCheck;
    g_iface.ExceptionDescribe = fake_ExceptionDescribe;
    g_iface.ExceptionClear = fake_ExceptionClear;
    g_iface.RegisterNatives = fake_RegisterNatives;
    g_iface.NewByteArray = fake_NewByteArray;
    g_iface.NewShortArray = fake_NewShortArray;
    g_iface.SetByteArrayRegion = fake_SetByteArrayRegion;
    g_iface.SetShortArrayRegion = fake_SetShortArrayRegion;
    g_env_obj.functions = &g_iface;
    g_invoke.GetEnv = fake_GetEnv;
    g_vm_obj.functions = &g_invoke;
}

static void* method(const char* name) {
    int i;
    for (i = 0; i < g_nmethods; i++) {
        if (!strcmp(g_methods[i].name, name)) {
            return g_methods[i].fn;
        }
    }
    return NULL;
}

static JNIEnv* jenv(void) {
    return reinterpret_cast<JNIEnv*>(&g_env_obj);
}

typedef jboolean (*fn_bool_t)(JNIEnv*, jobject);
typedef jboolean (*fn_bool_i_t)(JNIEnv*, jobject, jint);
typedef jboolean (*fn_bool_f_t)(JNIEnv*, jobject, jfloat);
typedef jfloat (*fn_seek_t)(JNIEnv*, jobject, jfloat, jboolean);
typedef jshort (*fn_readrds_t)(JNIEnv*, jobject);
typedef jbyteArray (*fn_getbytes_t)(JNIEnv*, jobject);
typedef jshortArray (*fn_getshorts_t)(JNIEnv*, jobject);
typedef jint (*fn_int_bool_t)(JNIEnv*, jobject, jboolean);
typedef jint (*fn_int_none_t)(JNIEnv*, jobject);
typedef jint (*fn_int_i_t)(JNIEnv*, jobject, jint);

static jboolean call_bool(const char* name) {
    fn_bool_t f = (fn_bool_t)method(name);
    jboolean r = f ? f(jenv(), NULL) : 0;
    printf("call %s -> %u\n", name, (unsigned)r);
    return r;
}

static jboolean call_bool_i(const char* name, jint a) {
    fn_bool_i_t f = (fn_bool_i_t)method(name);
    jboolean r = f ? f(jenv(), NULL, a) : 0;
    printf("call %s(%d) -> %u\n", name, (int)a, (unsigned)r);
    return r;
}

static jboolean call_bool_f(const char* name, jfloat a) {
    fn_bool_f_t f = (fn_bool_f_t)method(name);
    jboolean r = f ? f(jenv(), NULL, a) : 0;
    printf("call %s(%.1f) -> %u\n", name, (double)a, (unsigned)r);
    return r;
}

static jfloat call_seek(jfloat freq, jboolean up) {
    fn_seek_t f = (fn_seek_t)method("seek");
    jfloat r = f ? f(jenv(), NULL, freq, up) : 0.0f;
    printf("call seek(%.2f,%u) -> %.2f\n", (double)freq, (unsigned)up, (double)r);
    return r;
}

static jshort call_readrds(const char* name) {
    fn_readrds_t f = (fn_readrds_t)method(name);
    jshort r = f ? f(jenv(), NULL) : 0;
    printf("call %s -> %d\n", name, (int)r);
    return r;
}

static void call_getbytes(const char* name) {
    fn_getbytes_t f = (fn_getbytes_t)method(name);
    jbyteArray a = f ? f(jenv(), NULL) : NULL;
    char what[64];
    snprintf(what, sizeof(what), "call %s", name);
    print_byte_array(what, a);
}

static void call_getshorts(const char* name) {
    fn_getshorts_t f = (fn_getshorts_t)method(name);
    jshortArray a = f ? f(jenv(), NULL) : NULL;
    char what[64];
    snprintf(what, sizeof(what), "call %s", name);
    print_short_array(what, a);
}

static jint call_int_bool(const char* name, jboolean a) {
    fn_int_bool_t f = (fn_int_bool_t)method(name);
    jint r = f ? f(jenv(), NULL, a) : 0;
    printf("call %s(%u) -> %d\n", name, (unsigned)a, (int)r);
    return r;
}

static jint call_int_none(const char* name) {
    fn_int_none_t f = (fn_int_none_t)method(name);
    jint r = f ? f(jenv(), NULL) : 0;
    printf("call %s -> %d\n", name, (int)r);
    return r;
}

static jint call_int_i(const char* name, jint a) {
    fn_int_i_t f = (fn_int_i_t)method(name);
    jint r = f ? f(jenv(), NULL, a) : 0;
    printf("call %s(%d) -> %d\n", name, (int)a, (int)r);
    return r;
}

/* ------------------------------------------------------------- scenarios */

static void scenario_basic(void) {
    call_bool("openDev");
    call_int_none("isRdsSupport");
    call_bool_f("powerUp", 87.5f);
    call_int_bool("setMute", JNI_TRUE);
    call_int_bool("setMute", JNI_FALSE);
    call_bool_f("tune", 88.0f);
    call_int_none("isRdsSupport");
    call_int_bool("setRds", JNI_TRUE);
    call_readrds("readRds");
    call_getbytes("getPs");
    call_getbytes("getLrText");
    call_int_bool("setRds", JNI_FALSE);
    call_readrds("readRds");
    call_int_i("switchAntenna", 0);
    call_int_i("switchAntenna", 1);
    call_int_i("switchAntenna", 2);
    call_bool("stopScan");
    call_bool_i("powerDown", 0);
    call_bool("closeDev");
}

static void scenario_seek_scan(void) {
    call_bool("openDev");
    call_bool_f("powerUp", 87.5f);
    call_seek(87.5f, JNI_TRUE);
    call_seek(92.0f, JNI_TRUE);
    call_seek(100.0f, JNI_TRUE);
    call_seek(107.0f, JNI_FALSE);
    call_seek(87.5f, JNI_FALSE);
    call_seek(107.0f, JNI_TRUE);
    call_getshorts("autoScan");
    call_bool("stopScan");
    call_int_bool("setRds", JNI_TRUE);
    call_getshorts("autoScan");
    call_bool_i("powerDown", 0);
    call_bool("closeDev");
}

static void scenario_rds_af(void) {
    call_bool("openDev");
    call_bool_f("powerUp", 98.0f);
    call_int_bool("setRds", JNI_TRUE);
    call_readrds("readRds");
    call_getbytes("getPs");
    call_getbytes("getLrText");
    call_readrds("activeAf");
    call_bool_f("powerUp", 88.0f);
    call_readrds("activeAf");
    call_int_bool("setRds", JNI_FALSE);
    call_bool_i("powerDown", 0);
    call_bool("closeDev");
}

static void scenario_rds_af_keep(void) {
    call_bool("openDev");
    call_bool_f("powerUp", 98.0f);
    call_int_bool("setRds", JNI_TRUE);
    call_readrds("readRds");
    call_readrds("activeAf");
    call_int_bool("setRds", JNI_FALSE);
    call_bool_i("powerDown", 0);
    call_bool("closeDev");
}

static void scenario_rds_noaf(void) {
    call_bool("openDev");
    call_bool_f("powerUp", 98.0f);
    call_int_bool("setRds", JNI_TRUE);
    call_readrds("readRds");
    call_getbytes("getPs");
    call_getbytes("getLrText");
    call_readrds("activeAf");
    call_bool_i("powerDown", 0);
    call_bool("closeDev");
}

static void scenario_rds_rt(void) {
    call_bool("openDev");
    call_bool_f("powerUp", 98.0f);
    call_int_bool("setRds", JNI_TRUE);
    call_readrds("readRds");
    call_getbytes("getPs");
    call_getbytes("getLrText");
    call_readrds("activeAf");
    call_bool_i("powerDown", 0);
    call_bool("closeDev");
}

static void scenario_errors(void) {
    call_bool("openDev");
    call_bool_f("tune", 88.0f);
    call_int_bool("setMute", JNI_TRUE);
    call_int_bool("setRds", JNI_TRUE);
    call_readrds("readRds");
    call_int_none("isRdsSupport");
    call_getbytes("getPs");
    call_readrds("activeAf");
    call_int_i("switchAntenna", 1);
    call_bool_f("powerUp", 50.0f);
    call_bool_f("powerUp", 200.0f);
    call_bool_f("powerUp", 87.5f);
    call_bool_i("powerDown", 1);
    call_int_none("isRdsSupport");
    call_bool_i("powerDown", 0);
    call_int_bool("setMute", JNI_FALSE);
    call_bool_f("tune", 88.0f);
    call_bool_i("powerDown", 0);
    call_bool("closeDev");
}

static void scenario_dev_fail(void) {
    call_bool("openDev");
    call_bool("closeDev");
}

/* ------------------------------------------------------------------ direct */

template <typename T>
static T sym(void* h, const char* name) {
    void* p = dlsym(h, name);
    T f;
    memset(&f, 0, sizeof(f));
    memcpy(&f, &p, sizeof(f));
    return f;
}

static uint16_t rd16(const uint8_t* p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}
static uint32_t rd32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void wr16(uint8_t* p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}
static void wr32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void hexout(const char* label, const uint8_t* p, int n) {
    int i;
    printf("%s=", label);
    for (i = 0; i < n; i++) {
        printf("%02x", p[i]);
    }
    printf("\n");
}

static void scenario_direct(void* h) {
    auto open_dev = sym<int (*)(const char*, int*)>(h, "_Z12COM_open_devPKcPi");
    auto close_dev = sym<int (*)(int)>(h, "_Z13COM_close_devi");
    auto pwr_up = sym<int (*)(int, int, int)>(h, "_Z10COM_pwr_upiii");
    auto pwr_down = sym<int (*)(int, int)>(h, "_Z12COM_pwr_downii");
    auto tune = sym<int (*)(int, int, int)>(h, "_Z8COM_tuneiii");
    auto seek = sym<int (*)(int, int*, int, int, int)>(h, "_Z8COM_seekiPiiii");
    auto set_mute = sym<int (*)(int, int)>(h, "_Z12COM_set_muteii");
    auto is_pwrup = sym<int (*)(int, int*)>(h, "_Z15COM_is_fm_pwrupiPi");
    auto is_rdsrx = sym<int (*)(int, int*)>(h, "_Z20COM_is_rdsrx_supportiPi");
    auto rds_onoff = sym<int (*)(int, int)>(h, "_Z19COM_turn_on_off_rdsii");
    auto get_chip = sym<int (*)(int, int*)>(h, "_Z15COM_get_chip_idiPi");
    auto read_rds =
            sym<int (*)(int, void*, uint16_t*)>(h, "_Z17COM_read_rds_dataiP14RDSData_StructPt");
    auto get_pi = sym<int (*)(int, void*, uint16_t*)>(h, "_Z10COM_get_piiP14RDSData_StructPt");
    auto get_ps =
            sym<int (*)(int, void*, uint8_t**, int*)>(h, "_Z10COM_get_psiP14RDSData_StructPPhPi");
    auto get_rt =
            sym<int (*)(int, void*, uint8_t**, int*)>(h, "_Z10COM_get_rtiP14RDSData_StructPPhPi");
    auto soft_mute = sym<int (*)(int, void*)>(h, "_Z18COM_Soft_Mute_TuneiP18fm_softmute_tune_t");
    auto is_dese = sym<int (*)(int, int)>(h, "_Z16COM_is_dese_chanii");
    auto desense_check = sym<int (*)(int, int, int)>(h, "_Z17COM_desense_checkiii");
    auto pre_search = sym<int (*)(int)>(h, "_Z14COM_pre_searchi");
    auto restore_search = sym<int (*)(int)>(h, "_Z18COM_restore_searchi");
    auto ana_switch = sym<int (*)(int, int)>(h, "_Z14COM_ana_switchii");
    auto get_cqi = sym<int (*)(int, int, char*, int)>(h, "_Z11COM_get_cqiiiPci");
    auto change_string = sym<void (*)(uint8_t*, int)>(h, "_Z17COM_change_stringPhi");
    auto strerr = sym<char* (*)()>(h, "_Z10FMR_strerrv");
    auto seterr = sym<void (*)(int)>(h, "_Z10FMR_seterri");
    auto fmr_init = sym<int (*)()>(h, "_Z8FMR_initv");
    auto fmr_get_cfgs = sym<int (*)(int)>(h, "_Z12FMR_get_cfgsi");
    auto get_aflist = sym<jshortArray (*)(JNIEnv*, jobject)>(h, "_Z9getAFListP7_JNIEnvP8_jobject");

    uint8_t rds[688];
    uint8_t synth[688];
    uint8_t cqibuf[64];
    int fd = -1, chipid = -1, pwrup = 0, supt = -1, ret;
    uint16_t status = 0;
    uint16_t pi = 0;
    uint8_t *ps = NULL, *rt = NULL;
    int ps_len = 0, rt_len = 0;
    uint8_t sm[12];
    uint8_t sbytes[8];

    memset(rds, 0, sizeof(rds));
    memset(synth, 0, sizeof(synth));
    memset(cqibuf, 0x55, sizeof(cqibuf));
    memset(sm, 0, sizeof(sm));

    printf("direct init_again=%d\n", fmr_init ? fmr_init() : -999);
    printf("direct get_cfgs=%d\n", fmr_get_cfgs ? fmr_get_cfgs(0) : -999);
    printf("direct strerr=%s\n", strerr ? strerr() : "(null)");
    if (seterr) seterr(-5);
    printf("direct strerr=%s\n", strerr ? strerr() : "(null)");

    if (open_dev) {
        ret = open_dev("/dev/fm", &fd);
        printf("direct open_dev ret=%d fd_nonneg=%d\n", ret, fd >= 0);
    }
    if (get_chip) {
        chipid = -1;
        ret = get_chip(fd, &chipid);
        printf("direct get_chip_id ret=%d id=0x%x\n", ret, (unsigned)chipid);
        ret = get_chip(fd, NULL);
        printf("direct get_chip_id_null ret=%d\n", ret);
    }
    if (is_pwrup) {
        pwrup = 0;
        ret = is_pwrup(fd, &pwrup);
        printf("direct is_fm_pwrup ret=%d value=%d\n", ret, pwrup);
    }
    if (pwr_up) {
        ret = pwr_up(fd, 1, 8750);
        printf("direct pwr_up ret=%d\n", ret);
    }
    if (tune) {
        ret = tune(fd, 9100, 1);
        printf("direct tune ret=%d\n", ret);
    }
    if (is_pwrup) {
        pwrup = 0;
        ret = is_pwrup(fd, &pwrup);
        printf("direct is_fm_pwrup ret=%d value=%d\n", ret, pwrup);
    }
    if (ana_switch) {
        ret = ana_switch(fd, 1);
        printf("direct ana_switch ret=%d\n", ret);
    }
    if (set_mute) {
        ret = set_mute(fd, 1);
        printf("direct set_mute ret=%d\n", ret);
    }
    if (is_rdsrx) {
        supt = -1;
        ret = is_rdsrx(fd, &supt);
        printf("direct is_rdsrx_support ret=%d value=%d\n", ret, supt);
    }
    if (rds_onoff) {
        ret = rds_onoff(fd, 0); /* FMR_RDS_ON */
        printf("direct turn_on_off_rds ret=%d\n", ret);
    }
    if (read_rds) {
        ret = read_rds(fd, rds, &status);
        printf("direct read_rds_data ret=%d status=0x%x\n", ret, (unsigned)status);
    }
    if (get_pi) {
        pi = 0;
        ret = get_pi(fd, rds, &pi);
        printf("direct get_pi ret=%d pi=0x%x\n", ret, (unsigned)pi);
    }
    if (get_ps) {
        ps = NULL;
        ps_len = 0;
        ret = get_ps(fd, rds, &ps, &ps_len);
        printf("direct get_ps ret=%d len=%d off=%d\n", ret, ps_len, ps ? (int)(ps - rds) : -1);
        if (ps && ps_len > 0) hexout("direct ps_bytes", ps, ps_len);
    }
    if (get_rt) {
        rt = NULL;
        rt_len = 0;
        ret = get_rt(fd, rds, &rt, &rt_len);
        printf("direct get_rt ret=%d len=%d off=%d\n", ret, rt_len, rt ? (int)(rt - rds) : -1);
        if (rt && rt_len > 0) hexout("direct rt_bytes", rt, rt_len);
    }
    if (soft_mute) {
        memset(sm, 0, sizeof(sm));
        wr16(sm + 4, 9100);
        ret = soft_mute(fd, sm);
        printf("direct soft_mute ret=%d rssi=%d freq=%u valid=%u\n", ret, (int)rd32(sm),
               (unsigned)rd16(sm + 4), (unsigned)rd32(sm + 8));
        wr16(sm + 4, 9300);
        ret = soft_mute(fd, sm);
        printf("direct soft_mute ret=%d rssi=%d freq=%u valid=%u\n", ret, (int)rd32(sm),
               (unsigned)rd16(sm + 4), (unsigned)rd32(sm + 8));
    }
    if (is_dese) {
        printf("direct is_dese_chan(9600) -> %d\n", is_dese(fd, 9600));
        printf("direct is_dese_chan(9000) -> %d\n", is_dese(fd, 9000));
    }
    if (desense_check) {
        printf("direct desense_check(9600,-300) -> %d\n", desense_check(fd, 9600, -300));
        printf("direct desense_check(9600,-100) -> %d\n", desense_check(fd, 9600, -100));
        printf("direct desense_check(9000,-300) -> %d\n", desense_check(fd, 9000, -300));
    }
    if (pre_search) printf("direct pre_search -> %d\n", pre_search(fd));
    if (restore_search) printf("direct restore_search -> %d\n", restore_search(fd));
    if (seek) {
        int f = 9000;
        errno = 0;
        ret = seek(fd, &f, 1, 1, 4);
        printf("direct com_seek ret=%d errno=%d freq=%d\n", ret, errno, f);
    }
    if (get_cqi) {
        char small[4];
        memset(small, 0, sizeof(small));
        errno = 0;
        ret = get_cqi(fd, 1, small, 4);
        printf("direct get_cqi_small ret=%d errno=%d\n", ret, errno);
        errno = 0;
        ret = get_cqi(fd, 1, (char*)cqibuf, 64);
        printf("direct get_cqi_valid ret=%d errno=%d\n", ret, errno);
    }
    if (change_string) {
        static const uint8_t raw[8] = {0x41, 0x00, 0x1f, 0x20, 0x7e, 0x7f, 0x80, 0xff};
        memcpy(sbytes, raw, sizeof(sbytes));
        change_string(sbytes, sizeof(sbytes));
        hexout("direct change_string", sbytes, sizeof(sbytes));
    }

    /* Direct RDS field selection on a caller-supplied 688-byte struct. */
    if (get_pi && get_ps && get_rt) {
        uint8_t* p;
        memset(synth, 0, sizeof(synth));
        pi = 0;
        ps = NULL;
        ps_len = 0;
        rt = NULL;
        rt_len = 0;
        ret = get_pi(0, synth, &pi);
        printf("synth nopi ret=%d pi=0x%x\n", ret, (unsigned)pi);
        ret = get_ps(0, synth, &ps, &ps_len);
        printf("synth nops ret=%d len=%d ptr=%d\n", ret, ps_len, ps ? 1 : 0);
        ret = get_rt(0, synth, &rt, &rt_len);
        printf("synth nort ret=%d len=%d ptr=%d\n", ret, rt_len, rt ? 1 : 0);

        wr16(synth + offsetof(RDSData_Struct, event_status), 0x08);
        p = synth + offsetof(RDSData_Struct, PS_Data) + offsetof(PS_Info, PS) + 3 * 8;
        p[0] = 'A';
        p[1] = 0x01;
        p[2] = 0x7f;
        p[3] = 0x80;
        p[4] = 'B';
        p[5] = 0x20;
        p[6] = 'C';
        p[7] = 0;
        ret = get_ps(0, synth, &ps, &ps_len);
        printf("synth ps ret=%d len=%d off=%d\n", ret, ps_len, ps ? (int)(ps - synth) : -1);
        if (ps) hexout("synth ps_bytes", ps, ps_len);
        ret = get_pi(0, synth, &pi);
        printf("synth ps_only_pi ret=%d pi=0x%x\n", ret, (unsigned)pi);

        memset(synth, 0, sizeof(synth));
        wr16(synth + offsetof(RDSData_Struct, event_status), 0x02);
        wr16(synth + offsetof(RDSData_Struct, PI), 0xbeef);
        ret = get_pi(0, synth, &pi);
        printf("synth pi ret=%d pi=0x%x\n", ret, (unsigned)pi);

        memset(synth, 0, sizeof(synth));
        wr16(synth + offsetof(RDSData_Struct, event_status), 0x40);
        p = synth + offsetof(RDSData_Struct, RT_Data) + offsetof(RT_Info, TextData) + 3 * 64;
        p[0] = 'A';
        p[1] = 0x02;
        p[2] = 'B';
        p[3] = 0x20;
        p[4] = 'C';
        synth[offsetof(RDSData_Struct, RT_Data) + offsetof(RT_Info, TextLength)] = 5;
        rt = NULL;
        rt_len = 0;
        ret = get_rt(0, synth, &rt, &rt_len);
        printf("synth rt ret=%d len=%d off=%d\n", ret, rt_len, rt ? (int)(rt - synth) : -1);
        if (rt) hexout("synth rt_bytes", rt, rt_len);
    }

    if (get_aflist) {
        jshortArray a = get_aflist(jenv(), NULL);
        print_short_array("direct getAFList", a);
    }

    if (pwr_down) {
        ret = pwr_down(fd, 1);
        printf("direct pwr_down_tx ret=%d\n", ret);
        if (is_pwrup) {
            pwrup = 0;
            ret = is_pwrup(fd, &pwrup);
            printf("direct is_fm_pwrup ret=%d value=%d\n", ret, pwrup);
        }
        ret = pwr_down(fd, 0);
        printf("direct pwr_down_rx ret=%d\n", ret);
    }
    if (is_rdsrx) {
        supt = 7;
        ret = is_rdsrx(-1, &supt);
        printf("direct is_rdsrx_badfd ret=%d value=%d\n", ret, supt);
    }
    if (soft_mute) {
        memset(sm, 0, sizeof(sm));
        wr16(sm + 4, 9100);
        errno = 0;
        ret = soft_mute(fd, sm);
        printf("direct soft_mute_off ret=%d errno=%d rssi=%d valid=%u\n", ret, errno, (int)rd32(sm),
               (unsigned)rd32(sm + 8));
    }
    if (pre_search) {
        errno = 0;
        ret = pre_search(fd);
        printf("direct pre_search_off ret=%d errno=%d\n", ret, errno);
    }
    if (close_dev) {
        ret = close_dev(fd);
        printf("direct close_dev ret=%d\n", ret);
    }
}

int main(int argc, char** argv) {
    void* h;
    const char* libpath;
    const char* scenario;
    jint (*onload)(JavaVM*, void*);
    jint r;

    if (argc < 3) {
        fprintf(stderr, "usage: %s <libfmjni.so> <scenario>\n", argv[0]);
        return 2;
    }
    libpath = argv[1];
    scenario = argv[2];

    init_jni();
    h = dlopen(libpath, RTLD_NOW);
    if (!h) {
        printf("dlopen_failed=%s\n", dlerror());
        return 0;
    }
    onload = (jint(*)(JavaVM*, void*))dlsym(h, "JNI_OnLoad");
    if (!onload) {
        printf("JNI_OnLoad missing: %s\n", dlerror());
        return 0;
    }
    r = onload((JavaVM*)(void*)&g_vm_obj, NULL);
    printf("jni_onload=%d class=%s methods=%d\n", (int)r, g_class_name, g_nmethods);
    {
        int i;
        for (i = 0; i < g_nmethods; i++) {
            printf("method[%d] %s %s fn=%s\n", i, g_methods[i].name, g_methods[i].signature,
                   g_methods[i].fn ? "ok" : "null");
        }
    }

    if (!strcmp(scenario, "cust_missing")) {
        return 0; /* JNI_OnLoad failed; methods exist but g_idx is -1 */
    }
    if (r != JNI_VERSION_1_4) {
        printf("scenario_skipped_onload_failed\n");
        return 0;
    }
    if (!strcmp(scenario, "basic")) {
        scenario_basic();
    } else if (!strcmp(scenario, "seek_scan")) {
        scenario_seek_scan();
    } else if (!strcmp(scenario, "rds_af")) {
        scenario_rds_af();
    } else if (!strcmp(scenario, "rds_af_keep")) {
        scenario_rds_af_keep();
    } else if (!strcmp(scenario, "rds_noaf")) {
        scenario_rds_noaf();
    } else if (!strcmp(scenario, "rds_rt")) {
        scenario_rds_rt();
    } else if (!strcmp(scenario, "errors")) {
        scenario_errors();
    } else if (!strcmp(scenario, "dev_fail")) {
        scenario_dev_fail();
    } else if (!strcmp(scenario, "chip_mismatch")) {
        call_bool("openDev");
    } else if (!strcmp(scenario, "direct")) {
        scenario_direct(h);
    } else {
        printf("unknown scenario %s\n", scenario);
        return 2;
    }
    return 0;
}
