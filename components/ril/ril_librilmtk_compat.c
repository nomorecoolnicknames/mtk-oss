// SPDX-License-Identifier: Apache-2.0
/*
 * Compat entry points that let the device tree's libril link and run
 * without the closed librilmtk.so (SPEC.md section 13).
 *
 * The AOSP-based MTK libril port the device tree builds (ril/libril)
 * references five symbols that the stock image resolves from
 * librilmtk.so.  This file provides them from the open vendor RIL,
 * which the device libril already links, so dropping librilmtk from
 * the device tree's ril/libril/Android.mk ril_shared_libs leaves every
 * reference resolved.  Each function documents its callers, its stock
 * behaviour (blob address) and the contract it keeps here.
 *
 * None of these is called by the open vendor RIL directly: mtk_ril.c
 * uses the RIL_EnvSocket callbacks it is handed (SPEC.md section 13).
 * The open RIL reaches two of them indirectly, through the device
 * libril wrappers that rild puts in the env (RIL_myChannelId,
 * RIL_myProxyTimedCallback); both wrappers are described below.
 */

#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "ril_types.h"

/*
 * RIL_queryMyChannelId - stock librilmtk 0x15858 (4 bytes:
 * "ldr r0, [r0, #0x18]; bx lr").  Returns the word at offset 0x18 of
 * the token, which is the channel id in the STOCK libril's RequestInfo
 * layout.
 *
 * Callers in the device tree: RIL_myChannelId (ril/libril/ril.cpp:465)
 * calls it and then ignores the result - it returns RequestInfo.cid
 * itself, because offset 0x18 of the device libril's own RequestInfo
 * (ril_internal.h:76-89) is wasAckSent, not the channel.  RilSapSocket
 * also stores the pointer in uimRilEnv, but that env is only handed to
 * a vendor RIL through RIL_register_socket, which rild reaches only
 * via RIL_SAP_Init - deliberately not exported by the open RIL.
 *
 * The faithful read is kept (rather than a constant) so the function
 * behaves identically to the stock blob for any caller that does use
 * the result with stock-layout tokens; the differential test
 * (tests/rilcompat.c) checks exactly that.  The token must be a valid
 * RequestInfo of at least 0x1c bytes, as with the stock blob.
 */
RILChannelId RIL_queryMyChannelId(RIL_Token t) {
    if (t == NULL)
        return (RILChannelId)-1;
    return *(RILChannelId*)((char*)t + 0x18);
}

/*
 * RIL_queryMyProxyIdByThread - stock librilmtk 0x1585c: pthread_equal
 * over the proxy thread table, -1 when the calling thread is not one
 * of the proxy threads.  No proxy threads exist in the open stack
 * (RIL_startRILProxys below is a no-op), so every thread gets -1,
 * exactly what the stock blob returns in a process where its proxy
 * threads were never started.  The device libril's RIL_myProxyIdByThread
 * (ril.cpp:482) maps the out-of-range result to the channel of the
 * request being dispatched (its mtkGetDispatchChannel fix-up).
 */
int RIL_queryMyProxyIdByThread(void) {
    return -1;
}

/* ---- deferred-callback helper -------------------------------------- */

struct deferred {
    RIL_TimedCallback cb;
    void* param;         /* argument the callback receives */
    void* free_after;    /* freed once the callback has run, NULL for none */
    struct timeval delay;
};

static void* deferred_run(void* arg) {
    struct deferred* d = arg;
    struct timespec ts;

    ts.tv_sec = d->delay.tv_sec;
    ts.tv_nsec = d->delay.tv_usec * 1000;
    while (nanosleep(&ts, &ts) < 0)
        ;
    d->cb(d->param);
    free(d->free_after);
    free(d);
    return NULL;
}

static int deferred_start(RIL_TimedCallback cb, void* param, void* free_after,
                          const struct timeval* delay) {
    struct deferred* d = calloc(1, sizeof(*d));
    pthread_t tid;
    pthread_attr_t attr;

    if (d == NULL)
        return -1;
    d->cb = cb;
    d->param = param;
    d->free_after = free_after;
    if (delay)
        d->delay = *delay;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&tid, &attr, deferred_run, d) != 0) {
        pthread_attr_destroy(&attr);
        free(d);
        return -1;
    }
    pthread_attr_destroy(&attr);
    return 0;
}

/*
 * RIL_requestProxyTimedCallback - stock librilmtk 0x157c1: queue the
 * callback on proxy thread proxyId, which runs it after relativeTime.
 *
 * Callers in the device tree: RIL_myProxyTimedCallback
 * (ril/libril/ril.cpp:445), which rild puts in the RIL_EnvSocket it
 * hands to the vendor RIL (vendor/mediatek/ril/rild/rild.c:103-110).
 * The open RIL never calls that env field, so no open-stack caller
 * reaches this function; the contract kept here is the observable one:
 * the callback runs exactly once, after relativeTime, on a thread that
 * is not the caller's, with param unchanged.  Stock runs it on a
 * persistent per-proxy thread; with no proxy threads in the open stack
 * a fresh detached thread per callback preserves the contract (stock
 * itself drops the callback when its proxy threads were never
 * started - see tests/rilcompat.c).  proxyId is accepted and ignored:
 * per-channel FIFO serialization is the device libril's own job (its
 * RIL_requestProxyTimedCallbackMtk with the mtkproxy workers).
 */
void RIL_requestProxyTimedCallback(RIL_TimedCallback callback, void* param,
                                   const struct timeval* relativeTime,
                                   int proxyId) {
    (void)proxyId;
    if (callback == NULL)
        return;
    deferred_start(callback, param, NULL, relativeTime);
}

/*
 * android::RIL_startRILProxys - stock librilmtk 0x156f1 (exported as
 * _ZN7android18RIL_startRILProxysEv): create the twelve proxy threads.
 *
 * Callers in the device tree: RIL_startEventLoop (ril/libril/ril.cpp:1099),
 * which rild calls after every registration.  In the open stack the
 * proxy threads would idle forever: the device libril dispatches
 * requests itself (my_enqueue calls the vendor onRequest directly on
 * the caller's thread, ril.cpp:997-1085) and runs timers on its own
 * event loop and mtkproxy workers, and android::enqueue below does not
 * need them either.  A no-op therefore preserves every observable
 * behaviour; the symbol exists so the device libril links without
 * librilmtk.so.
 */
void oss_compat_start_proxys(void)
    __asm__("_ZN7android18RIL_startRILProxysEv");
void oss_compat_start_proxys(void) {
    /* no proxy threads in the open stack */
}

/*
 * android::enqueue - stock librilmtk 0x158f9 (exported as
 * _ZN7android7enqueueEPNS_11RequestInfoEPvjPNS_16UserCallbackInfoE13RIL_SOCKET_ID):
 * queue a UserCallbackInfo on a proxy thread, which runs
 * pUCI->p_callback(pUCI->userParam) and frees pUCI.
 *
 * Callers in the device tree: userTimerCallback (ril/libril/ril.cpp:753,
 * the enqueue call at :782) for timers whose cid is >= RIL_URC (== 0), passing pRI = NULL,
 * buffer = NULL, buflen = 0 and a heap copy of the UserCallbackInfo
 * with the comment "The proxy frees what it gets".  In the open stack
 * no such timer exists - every internalRequestTimedCallback caller
 * passes cid = -1 except RIL_requestProxyTimedCallbackMtk, which has
 * no callers - so this is link-complete insurance rather than a live
 * path.  The contract kept: the callback runs once, off the caller's
 * thread, with userParam, and the UserCallbackInfo is freed afterwards.
 * The first two words of UserCallbackInfo are p_callback and userParam
 * in both the AOSP and the MTK libril layouts (device ril.cpp:127-133);
 * pRI, buffer, buflen and socket_id are accepted and ignored, as the
 * only caller passes NULL/NULL/0.
 */
void oss_compat_enqueue(void* pRI, void* buffer, size_t buflen, void* pUCI,
                        int socket_id)
    __asm__("_ZN7android7enqueueEPNS_11RequestInfoEPvjPNS_16UserCallbackInfoE13RIL_SOCKET_ID");
void oss_compat_enqueue(void* pRI, void* buffer, size_t buflen, void* pUCI,
                        int socket_id) {
    RIL_TimedCallback cb;
    void* param;

    (void)pRI; (void)buffer; (void)buflen; (void)socket_id;
    if (pUCI == NULL)
        return;
    memcpy(&cb, pUCI, sizeof(cb));
    memcpy(&param, (char*)pUCI + sizeof(cb), sizeof(param));
    if (cb == NULL) {
        free(pUCI);
        return;
    }
    /* ownership of pUCI moves to the deferred run, which frees it
     * after the callback has run */
    deferred_start(cb, param, pUCI, NULL);
}
