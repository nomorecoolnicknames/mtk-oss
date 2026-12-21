// SPDX-License-Identifier: Apache-2.0
/*
 * Open replacement for the closed lib/libmtk_drvb.so (MediaTek "DRVB"
 * driver-binding check library, MT6735/MT6737 32-bit firmware).
 *
 * The stock blob is a obfuscated challenge/response check.  Every user in
 * the system tree imports exactly two functions, sec_drv_base_check and
 * sec_drv_info_update; the remaining exports exist here so that linking
 * and dlsym keep resolving, implemented as faithfully as they were
 * decoded (evidence and stock addresses in SPEC.md).
 *
 * Verified model of sec_drv_base_check(a0, frame, a2, a3)
 * (a2/a3 are unused; all of it confirmed dynamically against the stock
 * blob under run32 and against its disassembly):
 *
 *   cmd = u32le(frame+20)
 *   if (cmd & 0x54230043) != 0:                      "plain" path
 *       frame[0..19] = SHA1(frame[0..19]); frame+20 untouched; return 0.
 *       No file, property or log activity of any kind.
 *   else:                                            "special" path
 *       a0&3 == 1  -> the stock blob spins forever (0x1638 self-branch)
 *       a0&3 == 0  -> status = mtk_drvb_basechk()   (devinfo check)
 *       a0&3 == 2/3-> status = 0                     (check skipped)
 *       if status == 0 and (a0>>2) != 0:
 *           status = platform_init();               (devinfo entries 3, 47)
 *           if status == 0: status = platform_advchk(a0>>2);
 *                                                 (reads one property)
 *       if status != 0: log WARN "sec_drv_base_check: DRVB PROCESS
 *                                      STATUS = 0x%x"
 *       if (a0>>2) != 0 and status == 0x1010: status = 0   (after the log)
 *       respond_prepare(status, frame):
 *           status == 0: each u32le word w of frame[0..19] becomes
 *                          w = 0x14864106 + w * 0x31d5 (mod 2^32),
 *                        and frame+20 = 0xffcb98aa & ~cmd
 *           status != 0: u32le(frame+16) += 1
 *       respond(frame): frame[0..19] = SHA1(frame[0..19]); return 0.
 *
 * The caller (framework statically linked into ccci_mdinit & co.) builds
 * the frame as [header][cmd][transform(header)][cmd][SHA1(transform(
 * header))][cmd][fields] and compares frame[0..19] with frame[48..67]
 * after the call; the status word must additionally satisfy
 * (word & 0x00346755) == 0.  That comparison is the whole enforcement.
 *
 * sec_drv_info_update(a0, a1, a2, frame) runs the same respond chain on
 * its fourth argument; when a0 == 0 it first stores the u32 at a1 into
 * the exported external_hw_code word, which mtk_drvb_basechk later
 * compares against the freshly read devinfo hardware code.
 *
 * Divergences from the stock blob, all documented in SPEC.md/NOTES.md:
 *  - get_dev_info_data zero-initialises its read buffer; the stock blob
 *    reads into uninitialised stack, so short devinfo reads yield stack
 *    garbage there and zeros here.
 *  - NULL frame/out pointers are guarded (the stock blob faults).
 *  - cal_P is a stub (not fully decoded, no known caller).
 */

#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>

#include <cutils/properties.h>
#include <log/log.h>

#define DRVB_TAG      "[DRVB]"
#define DRVB_EXT_TAG  "[DRVB][EXT][UTIL]"

#define DEVINFO_NODE  "/sys/bus/platform/drivers/dev_info/dev_info"
#define DRVB_PROP     "ro.mtk_hardware_enhance_ver"
#define DRVB_PROP_DFLT "0"

/* mtk_drvb_prepare (stock 0x14dc): a command word is "special" when
 * (cmd & DRVB_CMD_MASK) == 0. */
#define DRVB_CMD_MASK   0x54230043u

/* mtk_drvb_respond_prepare (stock 0x14f8) word transform and status
 * word base (literal pools at 0x1538 and 0x153c). */
#define DRVB_TRANSFORM_C 0x14864106u
#define DRVB_TRANSFORM_M 0x31d5u
#define DRVB_WORD_BASE   0xffcb98aau

/* Status codes (stock movw immediates). */
#define DRVB_OK            0x0000u
#define DRVB_ERR_BAD_HW    0x1000u  /* check_platform reject / stored mismatch */
#define DRVB_ERR_NO_NODE   0x1004u  /* devinfo open failed */
#define DRVB_ERR_READ      0x1005u  /* devinfo read() returned < 0 */
#define DRVB_ERR_INIT_READ 0x100fu  /* platform_init entry read failed */
#define DRVB_ERR_MASK      0x1008u  /* platform_init mask remainder */
#define DRVB_ERR_RANGE     0x1011u  /* devinfo index >= record count */
#define DRVB_ERR_NOCB      0x2006u  /* too many advchk callbacks */
#define DRVB_ERR_EXTCHK    0x2007u  /* platform_extchk type mismatch */
#define DRVB_ERR_TABLET    0x200bu  /* tablet_sw_chk reject */
#define DRVB_ERR_DISP      0x2002u  /* disp_only_chk reject */

#define DEVINFO_HW_INDEX   20u
#define DEVINFO_INIT_IDX3   3u
#define DEVINFO_INIT_IDX47 47u
#define DEVINFO_READ_BYTES (4 + 64 * 4)   /* stock reads with 260 */

/* ------------------------------------------------------------------ */
/* Exported objects (same names and sizes as the stock .bss)           */
/* ------------------------------------------------------------------ */

uint32_t external_hw_code;      /* stored expected hw code (info_update) */
uint32_t ext_hw_code_mut;       /* stock uses this word as its mutex */
uint8_t  sha1sum[20];
uint32_t drvb_ok[2];            /* platform_init marker: "DRVB_OK" */
uint32_t advchk_mask;
uint32_t ddr_type;
uint32_t num_advchk_callback;
uint32_t platform_type;

struct drvb_callback {
    uint32_t mask;
    uint32_t (*fn)(uint32_t);
};
struct drvb_callback advchk_array[16];   /* 128 bytes, as stock */

/* Internal state (stock keeps these as local .bss words). */
static uint32_t s_hw_cache;                 /* get_hw_code cache */
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;

static const char kInitMarker[8] = { 'D', 'R', 'V', 'B', '_', 'O', 'K', '\0' };

/* Defined below; used by platform_init / platform_advchk. */
uint32_t disp_only_chk(uint32_t arg);
uint32_t tablet_sw_chk(void);

/* ------------------------------------------------------------------ */
/* SHA-1 (FIPS 180-1), context layout mirroring the stock hash_starts   */
/* (stock 0x1b54): total lo, total hi, H0..H4, 64-byte block.          */
/* ------------------------------------------------------------------ */

struct sha1_ctx {
    uint32_t total[2];
    uint32_t h[5];
    unsigned char block[64];
};

static uint32_t rol32(uint32_t v, int n) {
    return (v << n) | (v >> (32 - n));
}

static uint32_t ror32(uint32_t v, int n) {
    n &= 31;
    return n ? (v >> n) | (v << (32 - n)) : v;
}

static void sha1_compress(struct sha1_ctx* c, const unsigned char* block) {
    uint32_t w[80];
    uint32_t a, b, cc, dd, ee, f, t;
    int i;

    for (i = 0; i < 16; i++) {
        w[i] = ((uint32_t)block[i * 4] << 24) |
               ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) |
               ((uint32_t)block[i * 4 + 3]);
    }
    for (i = 16; i < 80; i++)
        w[i] = rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);

    a = c->h[0]; b = c->h[1]; cc = c->h[2]; dd = c->h[3]; ee = c->h[4];
    for (i = 0; i < 80; i++) {
        if (i < 20)      { f = (b & cc) | (~b & dd);           t = 0x5a827999; }
        else if (i < 40) { f = b ^ cc ^ dd;                    t = 0x6ed9eba1; }
        else if (i < 60) { f = (b & cc) | (b & dd) | (cc & dd); t = 0x8f1bbcdc; }
        else             { f = b ^ cc ^ dd;                    t = 0xca62c1d6; }
        t += rol32(a, 5) + f + ee + w[i];
        ee = dd; dd = cc; cc = rol32(b, 30); b = a; a = t;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += dd; c->h[4] += ee;
}

static void sha1_init(struct sha1_ctx* c) {
    memset(c, 0, sizeof(*c));
    c->h[0] = 0x67452301;
    c->h[1] = 0xefcdab89;
    c->h[2] = 0x98badcfe;
    c->h[3] = 0x10325476;
    c->h[4] = 0xc3d2e1f0;
}

static void sha1_feed(struct sha1_ctx* c, const void* data, size_t len) {
    const unsigned char* p = data;

    while (len > 0) {
        size_t pos = c->total[0] & 63;
        size_t n = 64 - pos;
        if (n > len) n = len;
        memcpy(c->block + pos, p, n);
        c->total[0] += (uint32_t)n;
        if (c->total[0] < (uint32_t)n) c->total[1]++;
        p += n;
        len -= n;
        if ((c->total[0] & 63) == 0)
            sha1_compress(c, c->block);
    }
}

static void sha1_done(struct sha1_ctx* c, unsigned char out[20]) {
    uint64_t bits = (((uint64_t)c->total[1] << 32) | c->total[0]) * 8;
    unsigned char pad[72];
    size_t pos = c->total[0] & 63;
    size_t padlen = (pos < 56) ? (56 - pos) : (120 - pos);
    int i;

    pad[0] = 0x80;
    memset(pad + 1, 0, padlen - 1);
    for (i = 0; i < 8; i++)
        pad[padlen + i] = (unsigned char)(bits >> (56 - 8 * i));
    sha1_feed(c, pad, padlen + 8);
    for (i = 0; i < 5; i++) {
        out[i * 4]     = (unsigned char)(c->h[i] >> 24);
        out[i * 4 + 1] = (unsigned char)(c->h[i] >> 16);
        out[i * 4 + 2] = (unsigned char)(c->h[i] >> 8);
        out[i * 4 + 3] = (unsigned char)(c->h[i]);
    }
}

static void sha1_once(const void* data, size_t len, unsigned char out[20]) {
    struct sha1_ctx c;
    sha1_init(&c);
    sha1_feed(&c, data, len);
    sha1_done(&c, out);
}

static uint32_t le32(const void* p) {
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

static void stle32(void* p, uint32_t v) {
    memcpy(p, &v, 4);
}

/* ------------------------------------------------------------------ */
/* devinfo record (kernel side: drivers/misc/mediatek/devinfo/         */
/* devinfosys.c devinfo_show(): u32 count + count u32 entries)         */
/* ------------------------------------------------------------------ */

/*
 * get_dev_info_data(index, out) - stock 0x1714.
 * Returns 0 and stores entry[index] to out, or a status code.
 * The stock blob reads into an uninitialised stack buffer; this
 * implementation zero-initialises it, so entries beyond a short read
 * come back as 0 instead of stack garbage (documented divergence).
 */
uint32_t get_dev_info_data(uint32_t index, void* out) {
    unsigned char buf[DEVINFO_READ_BYTES];
    ssize_t n;
    int fd;
    uint32_t count;

    memset(buf, 0, sizeof(buf));
    fd = open(DEVINFO_NODE, O_RDONLY);
    if (fd < 0)
        return DRVB_ERR_NO_NODE;
    n = read(fd, buf, sizeof(buf));
    close(fd);
    if (n < 0)
        return DRVB_ERR_READ;
    count = le32(buf);
    if (index >= count)
        return DRVB_ERR_RANGE;
    if (out)
        stle32(out, le32(buf + 4 + index * 4));
    return DRVB_OK;
}

/*
 * get_hw_code(out) - stock 0x176c.  Caches the hardware code (devinfo
 * entry 20) in a static word; repeat calls do not touch the node.
 */
uint32_t get_hw_code(void* out) {
    uint32_t r;

    if (!out)
        return DRVB_ERR_NO_NODE;   /* stock faults here; guarded */
    if (s_hw_cache) {
        stle32(out, s_hw_cache);
        return DRVB_OK;
    }
    r = get_dev_info_data(DEVINFO_HW_INDEX, out);
    if (r)
        return r;
    s_hw_cache = le32(out);
    return DRVB_OK;
}

/*
 * check_platform(hw) - stock 0x1cd4.  Nibble-reverses the low 16 bits
 * of hw and accepts 0x1230, or 0x5330/0x7330 after clearing bit 0x2000;
 * equivalently hw&0xffff in {0x0321, 0x0335, 0x0337}.  Bits 16+ of hw
 * are ignored by the stock code.
 */
uint32_t check_platform(uint32_t hw) {
    uint32_t v = hw & 0xffffu;
    uint32_t t = ((v << 12) & 0xffffu) | ((v >> 12) & 0xfu) |
                 ((v & 0xf00u) >> 4) | ((v & 0xf0u) << 4);

    if (t == 0x1230u)
        return DRVB_OK;
    if ((t & ~0x2000u) == 0x5330u)
        return DRVB_OK;
    return DRVB_ERR_BAD_HW;
}

/*
 * mtk_drvb_basechk() - stock 0x157c.  Reads the hardware code, compares
 * it against the stored external_hw_code (written by
 * sec_drv_info_update when a0 == 0), then runs check_platform.
 */
uint32_t mtk_drvb_basechk(void) {
    uint32_t hw = 0;
    uint32_t r;

    r = get_hw_code(&hw);
    if (r)
        return r;
    pthread_mutex_lock(&s_lock);
    if (external_hw_code && external_hw_code != hw) {
        __android_log_print(ANDROID_LOG_ERROR, DRVB_TAG,
                            "mtk_drvb_basechk: Check code result : [FF]\n");
        pthread_mutex_unlock(&s_lock);
        return DRVB_ERR_BAD_HW;
    }
    pthread_mutex_unlock(&s_lock);
    r = check_platform(hw);
    if (r) {
        __android_log_print(ANDROID_LOG_ERROR, DRVB_TAG,
                            "mtk_drvb_basechk: Check code result : [F]\n");
        return r;
    }
    return DRVB_OK;
}

/*
 * platform_init() - stock 0x11e0.  One-time initialisation guarded by
 * the "DRVB_OK" marker in drvb_ok: resets the callback table, reads
 * devinfo entries 3 and 47, derives platform_type from entry 3 bit
 * 0x400000, and registers the disp_only_chk callback (mask 4) when the
 * type is 2.  Entry read failures map to 0x100f.
 */
uint32_t platform_init(void) {
    uint32_t e3 = 0, e47 = 0, r, rem;
    uint32_t i;

    if (memcmp(drvb_ok, kInitMarker, sizeof(kInitMarker)) == 0)
        return DRVB_OK;
    num_advchk_callback = 0;
    advchk_mask = 0;
    platform_type = 1;
    memset(advchk_array, 0, sizeof(advchk_array));

    r = get_dev_info_data(DEVINFO_INIT_IDX3, &e3);
    if (r)
        return DRVB_ERR_INIT_READ;
    if (e3 & 0x400000u)
        platform_type = 2;
    r = get_dev_info_data(DEVINFO_INIT_IDX47, &e47);
    if (r)
        return DRVB_ERR_INIT_READ;
    if (platform_type == 2 && ((e47 >> 28) & 7u) == 1u)
        advchk_mask |= 4u;
    if (platform_type == 2) {
        if (num_advchk_callback > 15)
            return DRVB_ERR_NOCB;
        advchk_array[num_advchk_callback].mask = 4u;
        advchk_array[num_advchk_callback].fn = disp_only_chk;
        num_advchk_callback++;
    }
    rem = advchk_mask;
    for (i = 0; i < num_advchk_callback && i < 16; i++)
        rem &= ~advchk_array[i].mask;
    if (rem)
        return DRVB_ERR_MASK;
    memcpy(drvb_ok, kInitMarker, sizeof(kInitMarker));
    return DRVB_OK;
}

/*
 * platform_extchk(x) - stock 0x1314.  Passes only when platform_type
 * equals 2 if x has bit 0x20000000 set, 1 otherwise.
 */
uint32_t platform_extchk(uint32_t x) {
    uint32_t want = (x & 0x20000000u) ? 2u : 1u;

    return (platform_type == want) ? DRVB_OK : DRVB_ERR_EXTCHK;
}

/* stock 0x11dc: platform_ddrchk, drvb_ext_input and drvb_mf1 are aliases
 * of one four-byte stub that returns 0. */
uint32_t platform_ddrchk(void) {
    return DRVB_OK;
}

uint32_t drvb_ext_input(uint32_t a0, uint32_t a1, uint32_t a2) {
    (void)a0; (void)a1; (void)a2;
    return DRVB_OK;
}

uint32_t drvb_mf1(void) {
    return DRVB_OK;
}

/*
 * platform_advchk(sl) - stock 0x1100.  Always reads the enhancement
 * property first, then runs extchk, the (stub) ddrchk, the tablet check
 * when the property parses to 2 and the type is 2, and finally the
 * registered callback table.
 */
uint32_t platform_advchk(uint32_t sl) {
    char prop[PROPERTY_VALUE_MAX];
    uint32_t r, sel, i;

    property_get(DRVB_PROP, prop, DRVB_PROP_DFLT);
    r = platform_extchk(sl & 0x20000000u);
    if (r)
        return r;
    r = platform_ddrchk();
    if (r)
        return r;
    if (atoi(prop) == 2 && platform_type == 2) {
        r = tablet_sw_chk();
        if (r)
            return r;
    }
    sel = (advchk_mask & ~0xe0000000u) & sl;
    for (i = 0; i < num_advchk_callback && i < 16; i++) {
        if (sel & advchk_array[i].mask) {
            r = advchk_array[i].fn(sl & advchk_mask);
            if (r)
                return r;
        }
    }
    return DRVB_OK;
}

/*
 * tablet_sw_chk() - stock 0x1438.  Reads devinfo entry 47; the top byte
 * with bit 1 cleared must be 0x94 or 0xa4, otherwise it logs and
 * returns 0x200b.  Entry read failure maps to 0x100f.
 */
uint32_t tablet_sw_chk(void) {
    uint32_t e47 = 0;
    uint32_t r, top;

    r = get_dev_info_data(DEVINFO_INIT_IDX47, &e47);
    if (r)
        return DRVB_ERR_INIT_READ;
    top = (e47 >> 24) & 0xffu;
    if ((top & ~2u) == 0x94u || (top & ~2u) == 0xa4u)
        return DRVB_OK;
    __android_log_print(ANDROID_LOG_ERROR, DRVB_EXT_TAG,
        "tablet_sw_chk: DRVB CHECK PROCESS DONE ! STATUS (0x200b)\n");
    return DRVB_ERR_TABLET;
}

/*
 * disp_only_chk() - stock 0x1338, fully decoded.  Reads up to 4095
 * bytes from /sys/disp/dbg4 into a 4096-byte buffer pre-seeded with
 * buf[0] = '0' (0x30), then compares the u32le values at buffer offsets
 * 0 and 8: the check passes iff (v0 <= 600 && v8 <= 1024) or
 * (600 < v0 <= 1024 && v8 <= 600).  Open failure or read() == -1 logs
 * "DRVB CHECK PROCESS DONE ! STATUS (0x2002)" and returns 0x2002; a
 * failed value check logs the "DRVB CHECK0 ..." variant and returns
 * 0x2000.  Registered by platform_init as the mask-4 advchk callback
 * when platform_type == 2.
 */
uint32_t disp_only_chk(uint32_t arg) {
    unsigned char buf[4096];
    uint32_t v0, v8;
    ssize_t n;
    int fd;

    (void)arg;
    memset(buf, 0, sizeof(buf));
    buf[0] = 0x30;
    fd = open("/sys/disp/dbg4", O_RDONLY);
    if (fd < 0) {
        __android_log_print(ANDROID_LOG_ERROR, DRVB_EXT_TAG,
            "disp_only_chk: DRVB CHECK PROCESS DONE ! STATUS (0x2002)\n");
        return DRVB_ERR_DISP;
    }
    n = read(fd, buf, 4095);
    if (n < 0) {
        __android_log_print(ANDROID_LOG_ERROR, DRVB_EXT_TAG,
            "disp_only_chk: DRVB CHECK PROCESS DONE ! STATUS (0x2002)\n");
        close(fd);
        return DRVB_ERR_DISP;
    }
    v0 = le32(buf);
    v8 = le32(buf + 8);
    if (!((v0 <= 600u && v8 <= 1024u) ||
          (v0 > 600u && v0 <= 1024u && v8 <= 600u))) {
        __android_log_print(ANDROID_LOG_ERROR, DRVB_EXT_TAG,
            "disp_only_chk: DRVB CHECK0 PROCESS DONE ! STATUS (0x2000)\n");
        close(fd);
        return 0x2000u;
    }
    close(fd);
    return DRVB_OK;
}

/* stock 0x148c: a single b.w to an obfuscated ARM trampoline at 0x3474
 * that lands on the PLT stub for drvb_mf1 (GOT slot 0x5f98) - an exact
 * alias of the return-0 stub, verified dynamically (returns 0, no I/O). */
uint32_t camera_disp_chk(void) {
    return DRVB_OK;
}

/* stock 0x1490 / 0x14b4: log a WARN line (format ends with \n) and
 * return 0. */
uint32_t sample_sp(void) {
    __android_log_print(ANDROID_LOG_WARN, DRVB_EXT_TAG,
                        "sample_sp: sample_sp TEST...\n");
    return DRVB_OK;
}

uint32_t sample_tb(void) {
    __android_log_print(ANDROID_LOG_WARN, DRVB_EXT_TAG,
                        "sample_tb: sample_tb TEST...\n");
    return DRVB_OK;
}

/* stock 0x14d8: no-op. */
uint32_t dump_babyp(void) {
    return DRVB_OK;
}

/* ------------------------------------------------------------------ */
/* The respond chain (stock 0x14dc / 0x14f8 / 0x1540)                  */
/* ------------------------------------------------------------------ */

/*
 * mtk_drvb_prepare(frame) - stock 0x14dc.  Returns 0 when the command
 * word at frame+20 is "special" ((cmd & 0x54230043) == 0), ~0 else.
 */
uint32_t mtk_drvb_prepare(void* frame) {
    uint32_t cmd;

    if (!frame)
        return 0xffffffffu;   /* stock faults here; guarded */
    cmd = le32((unsigned char*)frame + 20);
    return (cmd & DRVB_CMD_MASK) ? 0xffffffffu : 0u;
}

/*
 * mtk_drvb_respond_prepare(status, frame) - stock 0x14f8.
 * status == 0: transform the five header words in place and write the
 * status word 0xffcb98aa & ~cmd at frame+20.
 * status != 0: increment the u32 at frame+16 (the fail marker the
 * caller's digest comparison then rejects).
 */
uint32_t mtk_drvb_respond_prepare(uint32_t status, void* frame) {
    unsigned char* f = frame;
    uint32_t w[5];
    uint32_t cmd;
    int i;

    if (!f)
        return DRVB_OK;   /* stock faults here; guarded */
    if (status == DRVB_OK) {
        memcpy(w, f, 20);
        for (i = 0; i < 5; i++)
            w[i] = DRVB_TRANSFORM_C + w[i] * DRVB_TRANSFORM_M;
        memcpy(f, w, 20);
        cmd = le32(f + 20);
        stle32(f + 20, DRVB_WORD_BASE & ~cmd);
    } else {
        stle32(f + 16, le32(f + 16) + 1u);
    }
    return DRVB_OK;
}

/*
 * mtk_drvb_respond(frame) - stock 0x1540.  Snapshots frame[0..23],
 * SHA-1s the 20 header bytes, appends the live frame+20 word, and
 * copies the 24 bytes back over frame[0..23].
 */
uint32_t mtk_drvb_respond(void* frame) {
    unsigned char stack[48];
    unsigned char* f = frame;
    uint32_t word;

    if (!f)
        return DRVB_OK;   /* stock faults here; guarded */
    memcpy(stack, f, 24);
    sha1_once(stack, 20, stack + 24);
    word = le32(f + 20);
    stle32(stack + 44, word);
    memcpy(f, stack + 24, 24);
    return DRVB_OK;
}

/* ------------------------------------------------------------------ */
/* Exported entry points                                               */
/* ------------------------------------------------------------------ */

/*
 * sec_drv_base_check(a0, frame, a2, a3) - stock 0x1610.
 * a2 and a3 are unused by the stock code (verified by varying them).
 * See the file header for the verified model.
 */
uint32_t sec_drv_base_check(uint32_t a0, void* frame, uint32_t a2, void* a3) {
    unsigned char* f = frame;
    uint32_t status = DRVB_OK;

    (void)a2; (void)a3;
    if (!f)
        return DRVB_OK;   /* stock faults here; guarded */
    if (mtk_drvb_prepare(f) != 0)
        return mtk_drvb_respond(f);

    switch (a0 & 3u) {
    case 0:
        status = mtk_drvb_basechk();
        break;
    case 1:
        /* Stock spins forever at 0x1638 (self-branch); mirror that. */
        for (;;)
            __asm__ volatile ("" ::: "memory");
        break;
    default:
        status = DRVB_OK;
        break;
    }
    if (status == DRVB_OK && (a0 >> 2) != 0) {
        status = platform_init();
        if (status == DRVB_OK)
            status = platform_advchk(a0 >> 2);
    }
    if (status != DRVB_OK) {
        __android_log_print(ANDROID_LOG_WARN, DRVB_TAG,
            "sec_drv_base_check: DRVB PROCESS STATUS = 0x%x", status);
        if ((a0 >> 2) != 0 && status == 0x1010u)
            status = DRVB_OK;
    }
    mtk_drvb_respond_prepare(status, f);
    return mtk_drvb_respond(f);
}

/*
 * sec_drv_info_update(a0, a1, a2, frame) - stock 0x1694.
 * Runs the respond chain on frame (its fourth argument).  When a0 == 0
 * it first stores the u32 at a1 into external_hw_code, which
 * mtk_drvb_basechk compares against the devinfo hardware code on later
 * base checks.  No file, property or log activity of its own.
 */
uint32_t sec_drv_info_update(uint32_t a0, void* a1, uint32_t a2, void* frame) {
    unsigned char* f = frame;

    (void)a2;
    if (!f)
        return DRVB_OK;   /* stock faults here; guarded */
    if (mtk_drvb_prepare(f) != 0)
        return mtk_drvb_respond(f);
    if (a0 == 0) {
        pthread_mutex_lock(&s_lock);
        if (a1)
            external_hw_code = le32(a1);
        pthread_mutex_unlock(&s_lock);
    }
    /* a0 != 0: stock calls drvb_ext_input(), which returns 0. */
    mtk_drvb_respond_prepare(DRVB_OK, f);
    return mtk_drvb_respond(f);
}

/* ------------------------------------------------------------------ */
/* SHA-1 helper exports (stock 0x1b54 / 0x1b88 / 0x1bf8 / 0x1c84)      */
/* ------------------------------------------------------------------ */

void hash_starts(void* ctx) {
    sha1_init((struct sha1_ctx*)ctx);
}

void hash_update(void* ctx, const void* data, uint32_t len) {
    sha1_feed((struct sha1_ctx*)ctx, data, len);
}

void hash_finish(void* ctx, unsigned char out[20]) {
    sha1_done((struct sha1_ctx*)ctx, out);
}

/* One-shot SHA-1; signature verified dynamically against the stock
 * blob: sha1(data, len, out) writes the standard digest to out.  The
 * stock blob's return value is its own stack canary (its epilogue
 * reloads r0 from the canary slot), i.e. nondeterministic per process;
 * this implementation returns nothing meaningful either. */
void sha1(const void* data, uint32_t len, unsigned char out[20]) {
    sha1_once(data, len, out);
}

/* ------------------------------------------------------------------ */
/* Small helper exports (stock 0x1794 - 0x1830)                        */
/* ------------------------------------------------------------------ */

/* get_ul(buf, off) - stock 0x1794: big-endian u32 load. */
uint32_t get_ul(const unsigned char* buf, uint32_t off) {
    return ((uint32_t)buf[off] << 24) | ((uint32_t)buf[off + 1] << 16) |
           ((uint32_t)buf[off + 2] << 8) | (uint32_t)buf[off + 3];
}

/* set_ul(v, buf, off) - stock 0x17ac: big-endian u32 store; the stock
 * code leaves r0 = v, so the function returns v. */
uint32_t set_ul(uint32_t v, unsigned char* buf, uint32_t off) {
    buf[off]     = (unsigned char)(v >> 24);
    buf[off + 1] = (unsigned char)(v >> 16);
    buf[off + 2] = (unsigned char)(v >> 8);
    buf[off + 3] = (unsigned char)(v);
    return v;
}

/* cal_S(v, n) - stock 0x17be: rotate left by n. */
uint32_t cal_S(uint32_t v, uint32_t n) {
    n &= 31u;
    return n ? (v << n) | (v >> (32 - n)) : v;
}

/* cal_A2(v) - stock 0x17c6: rotate right by 2. */
uint32_t cal_A2(uint32_t v) {
    return ror32(v, 2);
}

/*
 * cal_P - stock 0x17cc.  Not fully decoded (obfuscated arithmetic on up
 * to six arguments; for all-zero arguments the stock blob returns
 * 0x0ae2cc1a).  No known caller; stubbed here (SPEC.md).
 */
uint32_t cal_P(void) {
    return DRVB_OK;
}
