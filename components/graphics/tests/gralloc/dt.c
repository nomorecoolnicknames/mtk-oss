// SPDX-License-Identifier: Apache-2.0
/*
 * Differential driver: loads one gralloc module and one libgralloc_extra,
 * drives allocations and attributes, and prints every compareable answer and
 * handle word. Run once with the stock modules and once with the replacements.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <hardware/gralloc.h>
#include <hardware/hardware.h>
#include <link.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

typedef int (*emu_owns_word_t)(unsigned int);
static emu_owns_word_t g_owns;

#define MAXOBJ 256
static struct { uintptr_t lo, hi; } g_obj[MAXOBJ];
static int g_nobj;

static int phdr_cb(struct dl_phdr_info* info, size_t size, void* data);

static void scan_objects(void) {
    g_nobj = 0;
    dl_iterate_phdr(phdr_cb, 0);
}

static int phdr_cb(struct dl_phdr_info* info, size_t size, void* data) {
    (void)size;
    (void)data;
    uintptr_t base = (uintptr_t)info->dlpi_addr;
    for (int i = 0; i < info->dlpi_phnum && g_nobj < MAXOBJ; i++) {
        if (info->dlpi_phdr[i].p_type != PT_LOAD) continue;
        g_obj[g_nobj].lo = base + info->dlpi_phdr[i].p_vaddr;
        g_obj[g_nobj].hi = g_obj[g_nobj].lo + info->dlpi_phdr[i].p_memsz;
        g_nobj++;
    }
    return 0;
}

/* Prints pointers and mapped addresses as stable tokens; offset 96 is PID. */
static void tag_word(unsigned int w, long off, char* out, size_t n) {
    if (w == 0) {
        snprintf(out, n, "0");
        return;
    }
    if (off == 96 && (unsigned)w == (unsigned)getpid()) {
        snprintf(out, n, "PID");
        return;
    }
    for (int i = 0; i < g_nobj; i++)
        if (w >= g_obj[i].lo && w < g_obj[i].hi) {
            snprintf(out, n, "PTR");
            return;
        }
    if (g_owns && w && g_owns(w)) {
        snprintf(out, n, "MAP");
        return;
    }
    snprintf(out, n, "%08x", w);
}

static void dump_words(const char* tag, const void* p, int nwords) {
    const unsigned int* w = p;
    printf("  %s", tag);
    for (int i = 0; i < nwords; i++) {
        char b[16];
        tag_word(w[i], 4L * i, b, sizeof(b));
        printf(" %s", b);
    }
    printf("\n");
}

/* ---- the matrix -------------------------------------------------------- */
static const int kWidths[] = {1,  2,  3,  4,  5,  7,  8,   9,   15,  16,  17,
                              31, 32, 33, 63, 64, 65, 120, 240, 241, 480, 720};
static const int kHeights[] = {1, 2, 3, 7, 8, 15, 16, 17, 32, 33, 239, 320, 480};
#define NW (int)(sizeof(kWidths) / sizeof(kWidths[0]))
#define NH (int)(sizeof(kHeights) / sizeof(kHeights[0]))

/* AOSP formats plus the MTK ones in graphics_abi.h. */
#define F_RGBA8888 1
#define F_RGBX8888 2
#define F_RGB565 4
#define F_BGRA8888 5
#define F_YV12 0x32315659
#define F_YUV420_888 0x23
#define F_NV21 0x11
#define F_YUYV 0x10c
#define F_NV12 0x110
#define F_NV12_BLK 0x7f000001
#define F_YUV_PRIVATE 0x32315679
/* IMPLEMENTATION_DEFINED (34), YCbCr_422_I (20) and MTK I420_DI (0x10d). */
#define F_IMPL_DEFINED 0x22
#define F_422_I 0x14
#define F_I420_DI 0x10d

static const int kFormats[] = {F_RGBA8888,    F_RGBX8888,     F_RGB565, F_BGRA8888, F_YV12,
                               F_YUV420_888,  F_NV21,         F_YUYV,   F_NV12,     F_NV12_BLK,
                               F_YUV_PRIVATE, F_IMPL_DEFINED, F_422_I,  F_I420_DI,
                               /* the other MTK formats the stock libraries name */
                               0x32315669,    0x32315689,     0x10f,    0x7f000002, 0x7f000003,
                               0x7f000004,    0x7f000005,     0x7f000006, 0x7f000007};

#define U0 0
#define U_SW (GRALLOC_USAGE_SW_READ_OFTEN | GRALLOC_USAGE_SW_WRITE_OFTEN)
#define U_TEX GRALLOC_USAGE_HW_TEXTURE
#define U_REN GRALLOC_USAGE_HW_RENDER
#define U_FB GRALLOC_USAGE_HW_FB
#define U_CMP GRALLOC_USAGE_HW_COMPOSER
#define U_PROT GRALLOC_USAGE_PROTECTED
#define U_VID GRALLOC_USAGE_HW_VIDEO_ENCODER
#define U_CAM GRALLOC_USAGE_HW_CAMERA_WRITE
#define U_SEC 0x01000000 /* GRALLOC_USAGE_SECURE, MTK */

/* Usage bits used by the selection; see graphics_abi.h. */
#define U_VIDEO 0x00010000
#define U_CAMW 0x00020000
#define U_CAMR 0x00040000
#define U_60100 0x00060100
#define U_60800 0x00060800
#define U_60000 0x00060000
#define U_PRIV0 0x10000000
#define U_PRIV1 0x20000000
#define U_CAMORIENT 0x02000000 /* GRALLOC_USAGE_CAMERA_ORIENTATION */
#define U_PRIV3 0x80000000
static const unsigned kUsages[] = {U0,          U_SW,
                                   U_TEX,       U_REN,
                                   U_FB,        U_CMP,
                                   U_PROT,      U_VID,
                                   U_CAM,       U_SEC,
                                   U_VIDEO,     U_CAMW,
                                   U_CAMR,      U_60100,
                                   U_60800,     U_PRIV0,
                                   U_PRIV1,     (unsigned)U_PRIV3,
                                   U_CAMORIENT, U_CAMORIENT | U_TEX};

static const int kExtraAttrs[] = {1,  2,  3,  4,  5,   10,  11,  12,  13,  14, 15,
                                  16, 17, 18, 19, 100, 101, 102, 103, 104, 105};

static alloc_device_t* g_ad;
static int (*g_extra_query)(void*, buffer_handle_t, int, void*);
static int (*g_extra_perform)(void*, buffer_handle_t, int, void*);

static void probe_extra(void* dev, buffer_handle_t h) {
    if (!dev || !h || !g_extra_query) return;
    for (unsigned i = 0; i < sizeof(kExtraAttrs) / sizeof(kExtraAttrs[0]); i++) {
        unsigned char out[96];
        memset(out, 0xee, sizeof(out));
        int r = g_extra_query(dev, h, kExtraAttrs[i], out);
        char b[16];
        /* Struct answers for 100/102 are printed whole (16 words). */
        int nw = (kExtraAttrs[i] == 100 || kExtraAttrs[i] == 102) ? 16 : 8;
        printf("  Q attr=%d ret=%d", kExtraAttrs[i], r);
        for (int k = 0; k < nw; k++) {
            unsigned w;
            memcpy(&w, out + 4 * k, 4);
            tag_word(w, -1, b, sizeof(b));
            printf(" %s", b);
        }
        printf("\n");
    }
}

static void probe_perform_104_handles(void* dev);
static void probe_sf_info_roundtrip(void* dev, buffer_handle_t h);

/* Calls extra perform() with every attribute, a NULL handle and fake handles. */
static void probe_extra_perform(void* dev, buffer_handle_t h) {
    static const int attrs[] = {100, 101, 103, 104, 105, 102, 200};
    unsigned char in[96];

    if (!dev || !g_extra_perform) return;
    memset(in, 0x5a, sizeof(in));
    for (unsigned i = 0; i < sizeof(attrs) / sizeof(attrs[0]); i++) {
        int r = g_extra_perform(dev, h, attrs[i], in);
        printf("  P attr=%d ret=%d\n", attrs[i], r);
    }
    printf("  P null-handle ret=%d\n", g_extra_perform(dev, 0, 100, in));
    /* NULL input is not probed; the stock would dereference it. */
    probe_perform_104_handles(dev);
    /* sf_info exchange is compared when EMU_GRALLOC answers hw_get_module. */
    if (getenv("EMU_GRALLOC") && *getenv("EMU_GRALLOC")) probe_sf_info_roundtrip(dev, h);
}

/* Round trip query(100), perform(100), query(100), query(102), perform(102). */
static void probe_sf_info_roundtrip(void* dev, buffer_handle_t h) {
    unsigned sf[16];
    unsigned back[16];
    int sh = -1;
    int r;

    if (!dev || !h || !g_extra_query || !g_extra_perform) return;
    memset(sf, 0, sizeof(sf));
    r = g_extra_query(dev, h, 100, sf);
    printf("  S q100 ret=%d word0=%08x\n", r, sf[0]);
    /* Words read by query(102) and orientation. */
    sf[3] = 0x11223344; /* src_crop.w */
    sf[9] = 7;          /* status */
    sf[12] = 0x55aa;    /* secure_handle_hwc */
    sf[14] = 0x2008;    /* status2 */
    r = g_extra_perform(dev, h, 100, sf);
    printf("  S p100 ret=%d\n", r);
    memset(back, 0xee, sizeof(back));
    r = g_extra_query(dev, h, 100, back);
    printf("  S q100-again ret=%d %08x %08x %08x %08x %08x %08x %08x %08x %08x\n", r, back[0],
           back[1], back[2], back[3], back[9], back[12], back[13], back[14], back[15]);
    r = g_extra_query(dev, h, 102, &sh);
    printf("  S q102 ret=%d secure=0x%x\n", r, sh);
    /*
     * perform(102) on a buffer that now carries a secure handle in word 12:
     * alloc_secure_buffer_hwc answers -6 before it asks the TEE for anything
     * (0x5608-0x5636). Without the word it reaches the TEE call and answers -7.
     */
    r = g_extra_perform(dev, h, 102, sf);
    printf("  S p102 ret=%d\n", r);
}

/* perform(104) on a non-ION handle (answers 1) and an unknown ION handle. */
static void probe_perform_104_handles(void* dev) {
    unsigned fake[38];
    unsigned in[16];

    if (!dev || !g_extra_perform) return;
    memset(in, 0, sizeof(in));
    memset(fake, 0, sizeof(fake));
    fake[3] = (unsigned)-1; /* fd = -1 */
    printf("  P 104 non-ion ret=%d\n", g_extra_perform(dev, (buffer_handle_t)fake, 104, in));
    fake[3] = 5;          /* fd = 5 */
    fake[11] = 4;         /* heap_flags = 4, the multimedia heap */
    fake[4] = 0xdead0001; /* ion_handle ION does not know */
    printf("  P 104 unknown-handle ret=%d\n", g_extra_perform(dev, (buffer_handle_t)fake, 104, in));
}

static void one_alloc(int w, int h, int fmt, unsigned usage, void* extra_dev) {
    buffer_handle_t bh = 0;
    int stride = -1;
    int r = g_ad->alloc(g_ad, w, h, fmt, usage, &bh, &stride);
    printf("A w=%d h=%d fmt=0x%x usage=0x%x -> ret=%d stride=%d h=%s\n", w, h, fmt, usage, r,
           stride, bh ? "set" : "null");
    if (r || !bh) return;
    /* The private handle is 152 bytes. */
    dump_words("H", bh, 38);
    probe_extra(extra_dev, bh);
    probe_extra_perform(extra_dev, bh);
    int fr = g_ad->free(g_ad, bh);
    printf("  free ret=%d\n", fr);
}

int main(int argc, char** argv) {
    setvbuf(stdout, 0, _IONBF, 0);
    const char* gr_path = argc > 1 ? argv[1] : "-";
    const char* ge_path = argc > 2 ? argv[2] : "-";

    g_owns = (emu_owns_word_t)dlsym(RTLD_DEFAULT, "emu_owns_word");
    scan_objects();

    if (!strcmp(gr_path, "-")) {
        printf("no gralloc module given\n");
        return 0;
    }
    void* h = dlopen(gr_path, RTLD_NOW);
    scan_objects();
    if (!h) {
        printf("gralloc dlopen FAILED %s\n", dlerror());
        return 1;
    }
    hw_module_t* m = dlsym(h, "HAL_MODULE_INFO_SYM");
    printf("module symbol HAL_MODULE_INFO_SYM=%s\n", m ? "yes" : "no");
    hw_module_t* m2 = dlsym(h, "HMI");
    printf("module symbol HMI=%s\n", m2 ? "yes" : "no");
    if (!m) m = m2;
    if (!m) return 1;

    printf("module tag=0x%x api=%u hal_api=%u id=%s name=%s author=%s\n", m->tag,
           m->module_api_version, m->hal_api_version, m->id, m->name, m->author);

    void* extra_dev = 0;
    const char* names[] = {"gpu0", "fb0", "extra", "gralloc", ""};
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        hw_device_t* d = 0;
        int r = m->methods->open(m, names[i], &d);
        printf("open(\"%s\") ret=%d dev=%s\n", names[i], r, d ? "set" : "null");
        if (r || !d) continue;
        dump_words("dev", d, 28);
        if (!strcmp(names[i], "extra")) {
            extra_dev = d;
            /* libgralloc_extra.so reads the device methods at these two
             * offsets; see ge.dis in SPEC-gralloc_extra.md */
            memcpy(&g_extra_query, (char*)d + 88, 4);
            memcpy(&g_extra_perform, (char*)d + 92, 4);
            printf("extra query=%s perform=%s\n", g_extra_query ? "set" : "null",
                   g_extra_perform ? "set" : "null");
        }
        if (!strcmp(names[i], "fb0")) {
            unsigned* w = (unsigned*)d;
            printf("fb0 flags=%u w=%u h=%u stride=%u format=0x%x numFb=%u\n", w[7], w[8], w[9],
                   w[10], w[11], w[17]);
        }
    }

    hw_device_t* dev0 = 0;
    int r = m->methods->open(m, "gpu0", &dev0);
    if (r || !dev0) {
        printf("cannot open gpu0\n");
        return 0;
    }
    g_ad = (alloc_device_t*)dev0;

    /* DT_SEL=round4 selects the rewrite formats, private usage bits and
     * camera-orientation layout. */
    if (getenv("DT_SEL") && !strcmp(getenv("DT_SEL"), "round4")) {
        static const int r4w[] = {2, 16, 240, 241, 480};
        static const int r4h[] = {2, 16, 320, 321};
        static const unsigned r4u[] = {U0,      U_TEX,   U_SW,    U_VIDEO,    U_CAMW,
                                       U_CAMR,  U_60100, U_60800, U_60000,    U_PROT,
                                       U_PRIV0, U_PRIV1, U_PRIV3, U_CAMORIENT};
        static const int r4f[] = {F_IMPL_DEFINED, F_YUV420_888, F_422_I,
                                  F_I420_DI,      F_RGBA8888,   F_YUYV};
        unsigned f, u, i, j;

        for (f = 0; f < sizeof(r4f) / sizeof(r4f[0]); f++)
            for (u = 0; u < sizeof(r4u) / sizeof(r4u[0]); u++)
                one_alloc(240, 320, r4f[f], r4u[u], extra_dev);
        for (f = 0; f < sizeof(r4f) / sizeof(r4f[0]); f++)
            for (i = 0; i < sizeof(r4w) / sizeof(r4w[0]); i++)
                for (j = 0; j < sizeof(r4h) / sizeof(r4h[0]); j++)
                    one_alloc(r4w[i], r4h[j], r4f[f], U_CAMORIENT, extra_dev);
        for (i = 0; i < sizeof(r4w) / sizeof(r4w[0]); i++)
            for (j = 0; j < sizeof(r4h) / sizeof(r4h[0]); j++) {
                one_alloc(r4w[i], r4h[j], F_YUYV, U_TEX, extra_dev);
                one_alloc(r4w[i], r4h[j], F_IMPL_DEFINED, U_PRIV0, extra_dev);
            }
        printf("done\n");
        return 0;
    }

    /* A: every width x height for every known format (the alignment and size
     * rules are per format, so the sweep has to cover all of them). */
    for (unsigned f = 0; f < sizeof(kFormats) / sizeof(kFormats[0]); f++)
        for (int i = 0; i < NW; i++)
            for (int j = 0; j < NH; j++)
                one_alloc(kWidths[i], kHeights[j], kFormats[f], U_TEX, extra_dev);

    /* B: every format at the panel size, every usage */
    for (unsigned i = 0; i < sizeof(kFormats) / sizeof(kFormats[0]); i++)
        for (unsigned u = 0; u < sizeof(kUsages) / sizeof(kUsages[0]); u++)
            one_alloc(240, 320, kFormats[i], kUsages[u], extra_dev);

    /* C: the framebuffer heap path (usage HW_FB) on a few sizes */
    {
        static const int fw[] = {240, 241, 256, 320, 480};
        static const int fh[] = {320, 240, 321, 480};
        static const int ff[] = {F_RGBA8888, F_RGB565, F_NV12};
        for (unsigned f = 0; f < 3; f++)
            for (unsigned i = 0; i < sizeof(fw) / sizeof(fw[0]); i++)
                for (unsigned j = 0; j < sizeof(fh) / sizeof(fh[0]); j++)
                    one_alloc(fw[i], fh[j], ff[f], U_FB, extra_dev);
    }

    /* C: every usage at the panel size, two formats */
    for (unsigned i = 0; i < sizeof(kUsages) / sizeof(kUsages[0]); i++) {
        one_alloc(240, 320, F_RGBA8888, kUsages[i], extra_dev);
        one_alloc(240, 320, F_NV12, kUsages[i], extra_dev);
    }

    /* Repeatability: the same request twice. */
    for (int rep = 0; rep < 2; rep++) one_alloc(480, 480, F_YV12, U_TEX, extra_dev);

    /* E: one live buffer: lock/unlock, extra perform, then free */
    {
        buffer_handle_t bh = 0;
        int stride = 0;
        if (g_ad->alloc(g_ad, 240, 320, F_RGBA8888, U_SW, &bh, &stride) == 0 && bh) {
            printf("live alloc stride=%d\n", stride);
            dump_words("H", bh, 38);
            probe_extra(extra_dev, bh);
            if (g_extra_perform) {
                unsigned sf[16];
                memset(sf, 0, sizeof(sf));
                for (int a = 100; a <= 104; a++) {
                    int pr = g_extra_perform(extra_dev, bh, a, sf);
                    char b[16];
                    printf("  P attr=%d ret=%d", a, pr);
                    for (int k = 0; k < 16; k++) {
                        tag_word(sf[k], -1, b, sizeof(b));
                        printf(" %s", b);
                    }
                    printf("\n");
                }
            }
            gralloc_module_t* gm = (gralloc_module_t*)g_ad->common.module;
            void* vaddr = 0;
            int lr = gm->lock(gm, bh, U_SW, 0, 0, 240, 320, &vaddr);
            printf("lock ret=%d vaddr=%s\n", lr, vaddr ? "set" : "null");
            int ur = gm->unlock(gm, bh);
            printf("unlock ret=%d\n", ur);
            printf("free ret=%d\n", g_ad->free(g_ad, bh));
        }
    }

    /* F: libgralloc_extra C entry points on a live buffer */
    if (strcmp(ge_path, "-")) {
        void* gh = dlopen(ge_path, RTLD_NOW);
        scan_objects();
        if (!gh) {
            printf("gralloc_extra dlopen FAILED %s\n", dlerror());
        } else {
            int (*ge_query)(buffer_handle_t, int, void*) = dlsym(gh, "gralloc_extra_query");
            int (*ge_perform)(buffer_handle_t, int, void*) = dlsym(gh, "gralloc_extra_perform");
            int (*ge_sf_init)(buffer_handle_t, void*) = dlsym(gh, "gralloc_extra_sf_init");
            int (*ge_getBufInfo)(buffer_handle_t, void*) = dlsym(gh, "gralloc_extra_getBufInfo");
            int (*ge_getIonFd)(buffer_handle_t, int*, int*) = dlsym(gh, "gralloc_extra_getIonFd");
            int (*ge_setBufParameter)(buffer_handle_t, int, int) =
                    dlsym(gh, "gralloc_extra_setBufParameter");
            int (*ge_setBufInfo)(buffer_handle_t, const char*) =
                    dlsym(gh, "gralloc_extra_setBufInfo");
            int (*ge_getMVA)(buffer_handle_t, int32_t*) = dlsym(gh, "gralloc_extra_getMVA");
            buffer_handle_t bh = 0;
            int stride = 0;
            if (g_ad->alloc(g_ad, 240, 320, F_RGBA8888, U_SW, &bh, &stride) == 0 && bh) {
                char b[16];
                for (unsigned i = 0; i < sizeof(kExtraAttrs) / sizeof(kExtraAttrs[0]); i++) {
                    unsigned char out[96];
                    memset(out, 0xee, sizeof(out));
                    int qr = ge_query ? ge_query(bh, kExtraAttrs[i], out) : -999;
                    printf("  GQ attr=%d ret=%d", kExtraAttrs[i], qr);
                    for (int k = 0; k < 8; k++) {
                        unsigned w;
                        memcpy(&w, out + 4 * k, 4);
                        tag_word(w, -1, b, sizeof(b));
                        printf(" %s", b);
                    }
                    printf("\n");
                }
                unsigned char sf[64];
                memset(sf, 0xee, sizeof(sf));
                int sr = ge_sf_init ? ge_sf_init(bh, sf) : -999;
                printf("  sf_init ret=%d", sr);
                for (int k = 0; k < 16; k++) {
                    tag_word(((unsigned*)sf)[k], -1, b, sizeof(b));
                    printf(" %s", b);
                }
                printf("\n");
                unsigned char bi[64];
                memset(bi, 0xee, sizeof(bi));
                int br = ge_getBufInfo ? ge_getBufInfo(bh, bi) : -999;
                printf("  getBufInfo ret=%d", br);
                for (int k = 0; k < 8; k++) {
                    tag_word(((unsigned*)bi)[k], -1, b, sizeof(b));
                    printf(" %s", b);
                }
                printf("\n");
                int idx = -1, num = -1;
                int ir = ge_getIonFd ? ge_getIonFd(bh, &idx, &num) : -999;
                printf("  getIonFd ret=%d idx=%d num=%d\n", ir, idx, num);
                int pr = ge_setBufParameter ? ge_setBufParameter(bh, 0x1ff, 0x2a) : -999;
                printf("  setBufParameter ret=%d\n", pr);
                int sir = ge_setBufInfo ? ge_setBufInfo(bh, "graphics") : -999;
                printf("  setBufInfo ret=%d\n", sir);
                int32_t mva = -1;
                int mr = ge_getMVA ? ge_getMVA(bh, &mva) : -999;
                printf("  getMVA ret=%d mva=0x%x\n", mr, mva);
                printf("  free ret=%d\n", g_ad->free(g_ad, bh));
            }
        }
    }
    /* Degenerate sizes run in a child because the stock aborts on error. */
    for (int c = 0; c < 3; c++) {
        pid_t pid = fork();
        if (pid == 0) {
            int w = c == 0 ? 0 : (c == 1 ? 240 : 1);
            int h = c == 0 ? 0 : (c == 1 ? 0 : 1);
            buffer_handle_t bh = 0;
            int stride = 0;
            int ar = g_ad->alloc(g_ad, w, h, F_RGBA8888, U_TEX, &bh, &stride);
            printf("A0 w=%d h=%d -> ret=%d stride=%d h=%s\n", w, h, ar, stride,
                   bh ? "set" : "null");
            if (!ar && bh) dump_words("H", bh, 38);
            _exit(0);
        }
        int st = 0;
        waitpid(pid, &st, 0);
        printf("degenerate case %d child status=0x%x\n", c, st);
    }
    printf("done\n");
    return 0;
}
