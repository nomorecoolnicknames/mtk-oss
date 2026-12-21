/*
 * rilcompat - differential test for the librilmtk compatibility symbols
 * (ril_librilmtk_compat.c).
 *
 * Usage: rilcompat <libpath> <subtest>
 *
 * <libpath> is dlopen()ed; the subtest resolves one or more of the five
 * librilmtk symbols from it, calls them and prints "COMPAT ..." lines that
 * run.sh diffs between the stock librilmtk.so and the open replacement.
 *
 * Subtests:
 *   qproxy      RIL_queryMyProxyIdByThread() return value
 *   qchan       RIL_queryMyChannelId(token) with a marker word at +0x18
 *   startproxys android::RIL_startRILProxys() returns
 *   proxytimer  startRILProxys, then RIL_requestProxyTimedCallback fires
 *               its callback after the relative timeout, off the caller thread
 *   enqueue     startRILProxys, then android::enqueue runs the
 *               UserCallbackInfo callback off the caller thread
 *
 * Callbacks never print: they record into volatiles and the main thread
 * prints, so output line order is deterministic.
 *
 * Stock standalone risk: the stock library was only ever loaded inside
 * rild with the whole proxy machinery initialised.  startproxys/proxytimer/
 * enqueue may crash or hang on the stock library when run standalone; run.sh
 * treats a stock crash as a documented difference (NOTES.md), not a failure
 * of the replacement.
 */
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

typedef int RILChannelId;

struct time_val {
    long tv_sec;
    long tv_usec;
};

typedef void (*RIL_TimedCallback)(void *param);

/* First two words of the device-tree UserCallbackInfo (ril.cpp:127-133):
 * p_callback, userParam.  Stable across AOSP and MTK layouts. */
struct user_callback_info_min {
    void (*p_callback)(void *userParam);
    void *userParam;
};

static void *g_lib;

static void *sym(const char *name)
{
    void *p = dlsym(g_lib, name);
    if (!p) {
        printf("COMPAT dlsym-fail %s\n", name);
        exit(2);
    }
    return p;
}

/* ---- callback recording (written by the callback thread, read by main) -- */
static volatile int g_fired;
static volatile void *g_cb_param;
static volatile pthread_t g_cb_thread;

static void record_cb(void *param)
{
    g_cb_param = param;
    g_cb_thread = pthread_self();
    g_fired = 1;
}

/* Wait up to ms for g_fired; print the outcome from the main thread. */
static void report(const char *tag, int ms)
{
    struct timespec ts = { 0, 1000000 }; /* 1 ms */
    int waited = 0;

    while (!g_fired && waited < ms) {
        nanosleep(&ts, NULL);
        waited += 1;
    }
    if (!g_fired) {
        printf("COMPAT %s fired=0\n", tag);
        return;
    }
    printf("COMPAT %s fired=1 param=%d offthread=%d\n", tag,
           (int)(size_t)g_cb_param,
           !pthread_equal(g_cb_thread, pthread_self()));
}

int main(int argc, char **argv)
{
    const char *subtest;

    if (argc != 3) {
        fprintf(stderr, "usage: %s <libpath> <subtest>\n", argv[0]);
        return 2;
    }
    subtest = argv[2];
    g_lib = dlopen(argv[1], RTLD_NOW);
    if (!g_lib) {
        printf("COMPAT dlopen-fail %s\n", dlerror());
        return 2;
    }

    if (strcmp(subtest, "qproxy") == 0) {
        int (*fn)(void) = (int (*)(void))sym("RIL_queryMyProxyIdByThread");
        printf("COMPAT qproxy ret=%d\n", fn());
    } else if (strcmp(subtest, "qchan") == 0) {
        RILChannelId (*fn)(void *) =
            (RILChannelId (*)(void *))sym("RIL_queryMyChannelId");
        /* 64-byte fake RequestInfo/token; marker word at +0x18, which is
         * where the stock library reads the channel id from. */
        unsigned char token[64];
        memset(token, 0, sizeof(token));
        *(unsigned int *)(token + 0x18) = 0x11223344u;
        printf("COMPAT qchan ret=0x%x\n", (unsigned int)fn(token));
    } else if (strcmp(subtest, "startproxys") == 0) {
        void (*fn)(void) =
            (void (*)(void))sym("_ZN7android18RIL_startRILProxysEv");
        fn();
        printf("COMPAT startproxys returned\n");
    } else if (strcmp(subtest, "proxytimer") == 0) {
        void (*start)(void) =
            (void (*)(void))sym("_ZN7android18RIL_startRILProxysEv");
        int (*req)(RIL_TimedCallback, void *, const struct time_val *, int) =
            (int (*)(RIL_TimedCallback, void *,
                     const struct time_val *, int))
                sym("RIL_requestProxyTimedCallback");
        struct time_val tv = { 0, 200000 }; /* 200 ms */

        start();
        printf("COMPAT proxytimer req-ret=%d\n",
               req(record_cb, (void *)0x55, &tv, 2));
        report("proxytimer", 3000);
    } else if (strcmp(subtest, "enqueue") == 0) {
        void (*start)(void) =
            (void (*)(void))sym("_ZN7android18RIL_startRILProxysEv");
        int (*enq)(void *, void *, unsigned int,
                   struct user_callback_info_min *, int) =
            (int (*)(void *, void *, unsigned int,
                     struct user_callback_info_min *, int))
                sym("_ZN7android7enqueueEPNS_11RequestInfoEPvjPNS_16UserCallbackInfoE13RIL_SOCKET_ID");
        struct user_callback_info_min *uci = calloc(1, sizeof(*uci));

        uci->p_callback = record_cb;
        uci->userParam = (void *)0x66;
        start();
        /* The return value is not compared: outside rild the stock library
         * returns indeterminate data here (observed: garbage), and the only
         * in-tree caller (device libril userTimerCallback) ignores it. */
        enq(NULL, NULL, 0, uci, 0);
        report("enqueue", 3000);
        /* The proxy side owns the UserCallbackInfo after enqueue
         * ("the proxy frees what it gets"); do not free it here. */
    } else {
        fprintf(stderr, "unknown subtest %s\n", subtest);
        return 2;
    }
    return 0;
}
