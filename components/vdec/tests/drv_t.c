// SPDX-License-Identifier: Apache-2.0
/*
 * Differential driver for the H.264 decode path: it feeds one Annex B stream
 * through the eVDecDrv* interface, one access unit per call, the way the OMX
 * component does.
 *
 * The same program runs twice, against the stock libvcodecdrv.so and against
 * the open driver, and tests/run.sh compares what each printed, what the
 * driver did to the emulated registers at every picture, and the contents of
 * every ION buffer the hardware would have read.
 *
 *   drv_t [--order] <stream.h264>
 *
 * With --order the stream ends with the NULL ring buffer that flushes the
 * driver instead of a repeated access unit, and the program collects what
 * GetParam(DISP_FRAME_BUFFER) and GetParam(FREE_FRAME_BUFFER) return after
 * every call: the display order and the buffer returns are printed at the end,
 * so drivers that differ only in how long they hold a picture still compare.
 */
#include "vdec_drv.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The NAL units and the pictures of the stream, grown as needed: real streams
 * here have up to twenty thousand NAL units. */
struct nal {
    size_t off;
    size_t len;
    int type;
    int first_mb;
};

struct frame {
    uint8_t *data;
    size_t len;
};

static int unescape_first_mb(const uint8_t *src, size_t len)
{
    uint8_t buf[64];
    size_t n = 0, i;
    int zeros = 0, pos = 0;
    int z = 0;
    uint32_t rest = 0;
    for (i = 0; i < len && n < sizeof(buf); i++) {
        uint8_t c = src[i];
        if (zeros >= 2 && c == 3) {
            zeros = 0;
            continue;
        }
        buf[n++] = c;
        zeros = (c == 0) ? zeros + 1 : 0;
    }
    for (i = 0; i < n * 8; i++) {
        int bit = (buf[i >> 3] >> (7 - (i & 7))) & 1;
        if (bit) {
            pos = (int)i + 1;
            break;
        }
        z++;
    }
    if (i >= n * 8)
        return 0;
    for (i = 0; i < (size_t)z && pos < (int)n * 8; i++, pos++) {
        int bit = (buf[pos >> 3] >> (7 - (pos & 7))) & 1;
        rest = (rest << 1) | (uint32_t)bit;
    }
    return (int)(((1u << z) - 1) + rest);
}

static int find_start(const uint8_t *d, size_t n, size_t from, size_t *off, size_t *sclen)
{
    size_t i;
    for (i = from; i + 3 <= n; i++) {
        if (d[i] == 0 && d[i + 1] == 0) {
            if (d[i + 2] == 1) {
                *off = i;
                *sclen = 3;
                return 1;
            }
            if (i + 4 <= n && d[i + 2] == 0 && d[i + 3] == 1) {
                *off = i;
                *sclen = 4;
                return 1;
            }
        }
    }
    return 0;
}

static void *alloc_buf(size_t align, size_t size, const void *src, size_t srclen)
{
    void *p = NULL;
    if (posix_memalign(&p, align, size ? size : align)) {
        fprintf(stderr, "alloc_buf failed size=%zu\n", size);
        exit(1);
    }
    memset(p, 0, size ? size : align);
    if (src && srclen)
        memcpy(p, src, srclen);
    return p;
}

static void set_ring(VDEC_DRV_RINGBUF_T *r, void *va, uint32_t pa, uint32_t size)
{
    memset(r, 0, sizeof(*r));
    r->rBase.u4VA = (uint32_t)(uintptr_t)va;
    r->rBase.u4PA = pa;
    r->rBase.u4Size = size;
    r->u4Read = (uint32_t)(uintptr_t)va;
    r->u4Write = (uint32_t)(uintptr_t)va + size;
}

static void print_seq(const VDEC_DRV_SEQINFO_T *s)
{
    printf("seq=%ux%u pic=%ux%u ar=%dx%d th=%d bd=%d/%d scan=%d",
           s->u4Width, s->u4Height, s->u4PicWidth, s->u4PicHeight,
           s->i4AspectRatioWidth, s->i4AspectRatioHeight, s->bIsThumbnail,
           s->u4BitDepthLuma, s->u4BitDepthChroma, s->bIsHorizontalScaninLSB);
}

/* What GetParam handed back, by frame buffer index. */
static int *g_disp_order, g_ndisp, *g_shown, *g_freed, g_nfbs, g_bad;

static void poll_queues(VAL_HANDLE_T h, VDEC_DRV_FRAMEBUF_T *fbs)
{
    VDEC_DRV_FRAMEBUF_T *p;
    int k;

    for (k = 0; k < 64; k++) {
        p = NULL;
        if (eVDecDrvGetParam(h, VDEC_DRV_GET_TYPE_DISP_FRAME_BUFFER, NULL, &p) != 0 || !p)
            break;
        if (p < fbs || p >= fbs + g_nfbs || g_shown[p - fbs] || g_freed[p - fbs]) {
            g_bad++;
            continue;
        }
        g_shown[p - fbs] = 1;
        g_disp_order[g_ndisp++] = (int)(p - fbs);
    }
    for (k = 0; k < 64; k++) {
        p = NULL;
        if (eVDecDrvGetParam(h, VDEC_DRV_GET_TYPE_FREE_FRAME_BUFFER, NULL, &p) != 0 || !p)
            break;
        if (p < fbs || p >= fbs + g_nfbs || g_freed[p - fbs]) {
            g_bad++;
            continue;
        }
        g_freed[p - fbs] = 1;
    }
}

static void print_fb(const VDEC_DRV_FRAMEBUF_T *f)
{
    printf(" fbpa=%08lx bw=%u bh=%u dw=%u dh=%u pitch=%u ts=%u ar=%u/%u fbt=%u ps=%u st=%u ufo=%u",
           (unsigned long)f->rBaseAddr.u4PA, f->u4BufWidth, f->u4BufHeight, f->u4DispWidth,
           f->u4DispHeight, f->u4DispPitch, f->u4Timestamp, f->u4AspectRatioW,
           f->u4AspectRatioH, f->u4FrameBufferType, f->u4PictureStructure,
           f->u4FrameBufferStatus, f->u4IsUFOEncoded);
}

int main(int argc, char **argv)
{
    FILE *f;
    long dlen;
    uint8_t *data;
    struct nal *nals = NULL;
    int nn = 0, cap = 0;
    int i;
    size_t pos = 0, sc_off, sc_len;
    size_t csd_len = 0;
    struct frame *frames = NULL;
    int nframes = 0, fcap = 0;
    int cur = -1;
    VAL_HANDLE_T h = 0;
    int r;
    VDEC_DRV_RINGBUF_T ring;
    VDEC_DRV_SEQINFO_T seq;
    VDEC_DRV_FRAMEBUF_T *fbs;
    void **fbmem;
    int nfbs;
    void *csdbuf;
    uint32_t *seqbuf;
    int order = argc > 2 && strcmp(argv[1], "--order") == 0;

    if (argc < 2) {
        fprintf(stderr, "usage: %s [--order] stream\n", argv[0]);
        return 1;
    }
    f = fopen(argv[argc - 1], "rb");
    if (!f) {
        perror(argv[argc - 1]);
        return 1;
    }
    fseek(f, 0, SEEK_END);
    dlen = ftell(f);
    fseek(f, 0, SEEK_SET);
    data = malloc((size_t)dlen);
    if (fread(data, 1, (size_t)dlen, f) != (size_t)dlen)
        return 1;
    fclose(f);

    while (find_start(data, (size_t)dlen, pos, &sc_off, &sc_len)) {
        size_t ns = sc_off + sc_len;
        size_t next_off, next_len, ne;
        int ref_idc, nt;
        if (ns >= (size_t)dlen)
            break;
        if (find_start(data, (size_t)dlen, ns, &next_off, &next_len))
            ne = next_off;
        else
            ne = (size_t)dlen;
        ref_idc = (data[ns] >> 5) & 3;
        nt = data[ns] & 0x1f;
        (void)ref_idc;
        if (nn == cap) {
            cap = cap ? cap * 2 : 1024;
            nals = realloc(nals, (size_t)cap * sizeof(*nals));
            if (!nals)
                return 1;
        }
        nals[nn].off = sc_off;
        nals[nn].len = ne - sc_off;
        nals[nn].type = nt;
        nals[nn].first_mb = -1;
        if (nt == 1 || nt == 5) {
            uint8_t *rb = malloc(ne - ns);
            size_t rn = 0, k;
            int zeros = 0;
            if (!rb)
                return 1;
            for (k = ns + 1; k < ne; k++) {
                if (zeros >= 2 && data[k] == 3) {
                    zeros = 0;
                    continue;
                }
                rb[rn++] = data[k];
                zeros = (data[k] == 0) ? zeros + 1 : 0;
            }
            nals[nn].first_mb = unescape_first_mb(rb, rn);
            free(rb);
        }
        nn++;
        pos = ne;
        if (ne <= sc_off)
            break;
    }
    for (i = 0; i < nn; i++) {
        if (nals[i].type == 7 || nals[i].type == 8)
            csd_len = nals[i].off + nals[i].len;
        else if (nals[i].type == 1 || nals[i].type == 5)
            break;
    }
    for (i = 0; i < nn; i++) {
        struct frame *fr;
        uint8_t *grown;

        if (nals[i].type != 1 && nals[i].type != 5)
            continue;
        if (nals[i].first_mb == 0 || cur < 0) {
            if (nframes == fcap) {
                fcap = fcap ? fcap * 2 : 256;
                frames = realloc(frames, (size_t)fcap * sizeof(*frames));
                if (!frames)
                    return 1;
            }
            cur = nframes++;
            frames[cur].data = malloc(nals[i].len);
            if (!frames[cur].data)
                return 1;
            memcpy(frames[cur].data, data + nals[i].off, nals[i].len);
            frames[cur].len = nals[i].len;
        } else {
            fr = &frames[cur];
            grown = realloc(fr->data, fr->len + nals[i].len);
            if (!grown)
                return 1;
            fr->data = grown;
            memcpy(fr->data + fr->len, data + nals[i].off, nals[i].len);
            fr->len += nals[i].len;
        }
    }

    r = eVDecDrvCreate(&h, VDEC_DRV_VIDEO_FORMAT_H264);
    printf("Create=%d\n", r);
    csdbuf = alloc_buf(64, csd_len + 256, data, csd_len);
    seqbuf = alloc_buf(64, 4096, NULL, 0);
    set_ring(&ring, csdbuf, 0x1a000000u, (uint32_t)csd_len);
    memset(&seq, 0, sizeof(seq));
    r = eVDecDrvInit(h, &ring, &seq);
    printf("Init=%d ", r);
    print_seq(&seq);
    printf("\n");

    nfbs = nframes + 6;
    fbs = calloc((size_t)nfbs, sizeof(*fbs));
    fbmem = calloc((size_t)nfbs, sizeof(void *));
    g_nfbs = nfbs;
    g_disp_order = calloc((size_t)nfbs, sizeof(int));
    g_shown = calloc((size_t)nfbs, sizeof(int));
    g_freed = calloc((size_t)nfbs, sizeof(int));
    memset(&fbs[0], 0, sizeof(fbs[0]));
    fbmem[0] = alloc_buf(512, 0x200000, NULL, 0);
    fbs[0].rBaseAddr.u4VA = (uint32_t)(uintptr_t)fbmem[0];
    fbs[0].rBaseAddr.u4PA = 0x1b000000u;
    fbs[0].rBaseAddr.u4Size = 0x200000u;
    fbs[0].u4BufWidth = seq.u4Width;
    fbs[0].u4BufHeight = seq.u4Height;

    set_ring(&ring, csdbuf, 0x1a000000u, (uint32_t)csd_len);
    r = eVDecDrvDecode(h, &ring, &fbs[0]);
    printf("DecodeCSD=%d", r);
    print_fb(&fbs[0]);
    printf("\n");
    fflush(stdout);
    if (order)
        poll_queues(h, fbs);

    for (i = 0; i < nframes + (order ? 0 : 1); i++) {
        int fi = (i < nframes) ? i : nframes - 1;
        int fi2 = i + 1;
        void *inbuf = alloc_buf(64, frames[fi].len + 256, frames[fi].data, frames[fi].len);
        set_ring(&ring, inbuf, 0x1a100000u + (uint32_t)i * 0x100000u,
                 (uint32_t)frames[fi].len);
        fbmem[fi2] = fbmem[0];
        memset(&fbs[fi2], 0, sizeof(fbs[fi2]));
        fbs[fi2].rBaseAddr.u4VA = (uint32_t)(uintptr_t)fbmem[fi2];
        fbs[fi2].rBaseAddr.u4PA = 0x1b100000u + (uint32_t)i * 0x100000u;
        fbs[fi2].rBaseAddr.u4Size = 0x200000u;
        fbs[fi2].u4BufWidth = seq.u4Width;
        fbs[fi2].u4BufHeight = seq.u4Height;
        r = eVDecDrvDecode(h, &ring, &fbs[fi2]);
        printf("Decode[%d]=%d", i, r);
        print_fb(&fbs[fi2]);
        printf("\n");
        fflush(stdout);
        if (order)
            poll_queues(h, fbs);
    }
    if (order) {
        int fe = nframes + 1, k;
        memset(&fbs[fe], 0, sizeof(fbs[fe]));
        fbs[fe].rBaseAddr.u4VA = (uint32_t)(uintptr_t)fbmem[0];
        fbs[fe].rBaseAddr.u4PA = 0x1b100000u + (uint32_t)nframes * 0x100000u;
        fbs[fe].rBaseAddr.u4Size = 0x200000u;
        fbs[fe].u4BufWidth = seq.u4Width;
        fbs[fe].u4BufHeight = seq.u4Height;
        r = eVDecDrvDecode(h, NULL, &fbs[fe]);
        printf("Flush=%d\n", r);
        poll_queues(h, fbs);
        printf("display:");
        for (k = 0; k < g_ndisp; k++)
            printf(" %d", g_disp_order[k]);
        printf("\nnot shown:");
        for (k = 0; k <= fe; k++)
            if (!g_shown[k])
                printf(" %d", k);
        printf("\nnot returned:");
        for (k = 0; k <= fe; k++)
            if (!g_freed[k])
                printf(" %d", k);
        printf("\nbad returns: %d\n", g_bad);
        fflush(stdout);
    }
    r = eVDecDrvDeInit(h);
    printf("DeInit=%d\n", r);
    r = eVDecDrvRelease(h);
    printf("Release=%d\n", r);
    fflush(stdout);
    return 0;
}
