// SPDX-License-Identifier: Apache-2.0
/*
 * Multi-call sequencing test for libmtk_drvb.so (components/drvb tests).
 *
 * Unlike probe.c (one call per process) this runs several exported
 * functions in one process so that state the library keeps between
 * calls (the get_hw_code cache, the platform_init "DRVB_OK" marker, the
 * external_hw_code word written by sec_drv_info_update) is exercised.
 * Output is line based and meant to be diffed between the stock blob
 * and the open replacement.
 *
 * Usage: seq <libpath> <sequence> [param]
 *   1 <hwhex>   sec_drv_info_update(0, &hw, 0, frameA), then
 *               sec_drv_base_check(0x3ffffffc, frameB, 0, 0).
 *               With hw equal to devinfo entry 20 the stored-code
 *               comparison passes; with a different hw it must log
 *               "Check code result : [FF]" and fail the base check.
 *   2 [slhex]   platform_init(), then platform_advchk(sl)
 *               (sl defaults to 0x0fffffff).
 *   3           sec_drv_base_check(0x3ffffffc, frame, 0, 0) twice with
 *               the same frame content (second call must not re-read
 *               devinfo thanks to the hw cache and the init marker,
 *               but must re-read the property).
 *   4           get_hw_code(&a), get_hw_code(&b),
 *               get_dev_info_data(20, &c): the first call reads the
 *               node, the second is served from the cache.
 *   5           SHA-1 through the hash_starts/hash_update/hash_finish
 *               chain and through the one-shot sha1(), both on "abc";
 *               the two digests must agree with each other and with
 *               FIPS 180-1.
 */
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint32_t (*fn4_t)(uint32_t, uint32_t, uint32_t, uint32_t);
typedef uint32_t (*fn2_t)(uint32_t, uint32_t);
typedef uint32_t (*fn0_t)(void);

static void dump(const char* tag, const unsigned char* b, size_t n) {
    size_t i;
    printf("SEQ %s=", tag);
    for (i = 0; i < n; i++) printf("%02x", b[i]);
    printf("\n");
}

/* fixed synthetic frame: header pattern + special command word */
static void make_frame(unsigned char* f, size_t n) {
    uint32_t magic = 0x0094192c;
    size_t i;
    memset(f, 0, n);
    for (i = 0; i < 20; i++) f[i] = (unsigned char)(i * 7 + 1);
    memcpy(f + 20, &magic, 4);
}

int main(int argc, char** argv) {
    void* h;
    int seq;

    if (argc < 3) {
        fprintf(stderr, "usage: seq <libpath> <sequence> [param]\n");
        return 2;
    }
    h = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        printf("SEQ dlopen failed: %s\n", dlerror());
        return 2;
    }
    seq = atoi(argv[2]);

    if (seq == 1) {
        fn4_t info_update = (fn4_t)dlsym(h, "sec_drv_info_update");
        fn4_t base_check = (fn4_t)dlsym(h, "sec_drv_base_check");
        uint32_t hw = (uint32_t)strtoul(argc > 3 ? argv[3] : "0", NULL, 16);
        unsigned char frameA[64], frameB[260];
        uint32_t r1, r2;

        make_frame(frameA, sizeof(frameA));
        make_frame(frameB, sizeof(frameB));
        r1 = info_update(0, (uint32_t)(uintptr_t)&hw, 0,
                         (uint32_t)(uintptr_t)frameA);
        printf("SEQ info_update ret=0x%08x\n", r1);
        dump("frameA", frameA, 24);
        r2 = base_check(0x3ffffffc, (uint32_t)(uintptr_t)frameB, 0, 0);
        printf("SEQ base_check ret=0x%08x\n", r2);
        dump("frameB", frameB, 24);
    } else if (seq == 2) {
        fn0_t pinit = (fn0_t)dlsym(h, "platform_init");
        fn4_t advchk = (fn4_t)dlsym(h, "platform_advchk");
        uint32_t sl = (uint32_t)strtoul(argc > 3 ? argv[3] : "0xfffffff", NULL, 16);
        uint32_t r1 = pinit();
        uint32_t r2;
        printf("SEQ platform_init ret=0x%08x\n", r1);
        r2 = advchk(sl, 0, 0, 0);
        printf("SEQ platform_advchk(0x%08x) ret=0x%08x\n", sl, r2);
    } else if (seq == 3) {
        fn4_t base_check = (fn4_t)dlsym(h, "sec_drv_base_check");
        unsigned char frame[260], save[260];
        uint32_t r1, r2;

        make_frame(frame, sizeof(frame));
        memcpy(save, frame, sizeof(save));
        r1 = base_check(0x3ffffffc, (uint32_t)(uintptr_t)frame, 0, 0);
        printf("SEQ base_check#1 ret=0x%08x\n", r1);
        dump("frame1", frame, 24);
        memcpy(frame, save, sizeof(frame));
        r2 = base_check(0x3ffffffc, (uint32_t)(uintptr_t)frame, 0, 0);
        printf("SEQ base_check#2 ret=0x%08x\n", r2);
        dump("frame2", frame, 24);
    } else if (seq == 4) {
        fn2_t get_hw_code = (fn2_t)dlsym(h, "get_hw_code");
        fn2_t get_dev_info_data = (fn2_t)dlsym(h, "get_dev_info_data");
        uint32_t a = 0, b = 0, c = 0;
        uint32_t r1 = get_hw_code((uint32_t)(uintptr_t)&a, 0);
        uint32_t r2 = get_hw_code((uint32_t)(uintptr_t)&b, 0);
        uint32_t r3 = get_dev_info_data(20, (uint32_t)(uintptr_t)&c);
        printf("SEQ get_hw_code#1 ret=0x%08x out=0x%08x\n", r1, a);
        printf("SEQ get_hw_code#2 ret=0x%08x out=0x%08x\n", r2, b);
        printf("SEQ get_dev_info_data(20) ret=0x%08x out=0x%08x\n", r3, c);
    } else if (seq == 5) {
        void (*hash_starts)(void*) = (void (*)(void*))dlsym(h, "hash_starts");
        void (*hash_update)(void*, const void*, uint32_t) =
            (void (*)(void*, const void*, uint32_t))dlsym(h, "hash_update");
        void (*hash_finish)(void*, unsigned char*) =
            (void (*)(void*, unsigned char*))dlsym(h, "hash_finish");
        void (*sha1_once)(const void*, uint32_t, unsigned char*) =
            (void (*)(const void*, uint32_t, unsigned char*))dlsym(h, "sha1");
        unsigned char ctx[128], out1[20], out2[20];
        const char* msg = "abc";

        memset(ctx, 0, sizeof(ctx));
        memset(out1, 0, sizeof(out1));
        memset(out2, 0, sizeof(out2));
        hash_starts(ctx);
        hash_update(ctx, msg, 3);
        hash_finish(ctx, out1);
        sha1_once(msg, 3, out2);
        dump("hash_chain", out1, 20);
        dump("sha1_oneshot", out2, 20);
    } else {
        fprintf(stderr, "seq: unknown sequence %d\n", seq);
        return 2;
    }
    return 0;
}
