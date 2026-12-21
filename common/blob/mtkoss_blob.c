// SPDX-License-Identifier: Apache-2.0
#include "mtkoss_blob.h"

#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// ---- SHA-256 (FIPS 180-4) ----

static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4,
    0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe,
    0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f,
    0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7,
    0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc,
    0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
    0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116,
    0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7,
    0xc67178f2};

struct sha {
    uint32_t h[8];
    uint8_t buf[64];
    size_t n;
    uint64_t total;
};

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sha_block(struct sha* s, const uint8_t* p) {
    uint32_t w[64], a, b, c, d, e, f, g, h;
    int i;
    for (i = 0; i < 16; i++)
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 |
               (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3];
    e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (i = 0; i < 64; i++) {
        uint32_t t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d;
    s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

static void sha_init(struct sha* s) {
    static const uint32_t h0[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                   0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(s->h, h0, sizeof(h0));
    s->n = 0;
    s->total = 0;
}

static void sha_update(struct sha* s, const uint8_t* p, size_t len) {
    s->total += len;
    while (len) {
        size_t take = 64 - s->n < len ? 64 - s->n : len;
        memcpy(s->buf + s->n, p, take);
        s->n += take;
        p += take;
        len -= take;
        if (s->n == 64) {
            sha_block(s, s->buf);
            s->n = 0;
        }
    }
}

static void sha_final(struct sha* s, uint8_t out[32]) {
    uint64_t bits = s->total * 8;
    uint8_t pad = 0x80, zero = 0, len[8];
    int i;
    sha_update(s, &pad, 1);
    while (s->n != 56) sha_update(s, &zero, 1);
    for (i = 0; i < 8; i++) len[i] = (uint8_t)(bits >> (56 - 8 * i));
    sha_update(s, len, 8);
    for (i = 0; i < 8; i++) {
        out[4 * i] = (uint8_t)(s->h[i] >> 24);
        out[4 * i + 1] = (uint8_t)(s->h[i] >> 16);
        out[4 * i + 2] = (uint8_t)(s->h[i] >> 8);
        out[4 * i + 3] = (uint8_t)s->h[i];
    }
}

void mtkoss_sha256(const uint8_t* data, size_t len, uint8_t out[32]) {
    struct sha s;
    sha_init(&s);
    sha_update(&s, data, len);
    sha_final(&s, out);
}

void mtkoss_sha256_hex(const uint8_t md[32], char hex[65]) {
    static const char d[] = "0123456789abcdef";
    int i;
    for (i = 0; i < 32; i++) {
        hex[2 * i] = d[md[i] >> 4];
        hex[2 * i + 1] = d[md[i] & 15];
    }
    hex[64] = 0;
}

int mtkoss_blob_file_sha256(const char* path, char hex[65]) {
    uint8_t buf[8192], md[32];
    struct sha s;
    ssize_t n;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    sha_init(&s);
    while ((n = read(fd, buf, sizeof(buf))) > 0) sha_update(&s, buf, (size_t)n);
    close(fd);
    if (n < 0) return -1;
    sha_final(&s, md);
    mtkoss_sha256_hex(md, hex);
    return 0;
}

// ---- ELF32 symbol lookup ----

static int pread_all(int fd, void* buf, size_t len, off_t off) {
    ssize_t n = pread(fd, buf, len, off);
    return n == (ssize_t)len ? 0 : -1;
}

int mtkoss_blob_symbol(const char* path, const char* name, long* offset, long* size) {
    Elf32_Ehdr eh;
    Elf32_Shdr* sh = NULL;
    Elf32_Phdr* ph = NULL;
    char* strtab = NULL;
    Elf32_Sym* syms = NULL;
    int fd, rc = -1;
    unsigned i, j, nsym;

    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    if (pread_all(fd, &eh, sizeof(eh), 0) || memcmp(eh.e_ident, ELFMAG, SELFMAG) ||
        eh.e_ident[EI_CLASS] != ELFCLASS32 || eh.e_shentsize != sizeof(Elf32_Shdr) ||
        eh.e_phentsize != sizeof(Elf32_Phdr))
        goto out;
    sh = calloc(eh.e_shnum, sizeof(*sh));
    ph = calloc(eh.e_phnum, sizeof(*ph));
    if (!sh || !ph || pread_all(fd, sh, eh.e_shnum * sizeof(*sh), eh.e_shoff) ||
        pread_all(fd, ph, eh.e_phnum * sizeof(*ph), eh.e_phoff))
        goto out;
    for (i = 0; i < eh.e_shnum && rc; i++) {
        Elf32_Shdr* str;
        if (sh[i].sh_type != SHT_DYNSYM || sh[i].sh_link >= eh.e_shnum) continue;
        str = &sh[sh[i].sh_link];
        nsym = sh[i].sh_size / sizeof(Elf32_Sym);
        free(strtab);
        free(syms);
        strtab = malloc(str->sh_size + 1);
        syms = malloc(sh[i].sh_size);
        if (!strtab || !syms || pread_all(fd, strtab, str->sh_size, str->sh_offset) ||
            pread_all(fd, syms, sh[i].sh_size, sh[i].sh_offset))
            goto out;
        strtab[str->sh_size] = 0;
        for (j = 0; j < nsym; j++) {
            Elf32_Sym* s = &syms[j];
            if (s->st_name >= str->sh_size || s->st_shndx == SHN_UNDEF ||
                strcmp(strtab + s->st_name, name))
                continue;
            for (unsigned k = 0; k < eh.e_phnum; k++) {
                Elf32_Phdr* p = &ph[k];
                if (p->p_type != PT_LOAD || s->st_value < p->p_vaddr ||
                    s->st_value + s->st_size > p->p_vaddr + p->p_filesz)
                    continue;
                *offset = (long)(p->p_offset + (s->st_value - p->p_vaddr));
                *size = (long)s->st_size;
                rc = 0;
                break;
            }
            break;
        }
    }
out:
    free(sh);
    free(ph);
    free(strtab);
    free(syms);
    close(fd);
    return rc;
}

uint8_t* mtkoss_blob_read(const char* path, long offset, long size, const char* sha256,
                          char* why, size_t whylen) {
    uint8_t* buf;
    int fd;

    if (offset < 0 || size <= 0) {
        snprintf(why, whylen, "%s: no location", path);
        return NULL;
    }
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        snprintf(why, whylen, "%s: %s", path, strerror(errno));
        return NULL;
    }
    buf = malloc((size_t)size);
    if (!buf || pread_all(fd, buf, (size_t)size, (off_t)offset)) {
        snprintf(why, whylen, "%s: short read of %ld bytes at 0x%lx", path, size, offset);
        free(buf);
        close(fd);
        return NULL;
    }
    close(fd);
    if (sha256 && sha256[0]) {
        uint8_t md[32];
        char hex[65];
        mtkoss_sha256(buf, (size_t)size, md);
        mtkoss_sha256_hex(md, hex);
        if (strcasecmp(hex, sha256)) {
            snprintf(why, whylen, "%s: bytes at 0x%lx hash to %.16s..., expected %.16s...", path,
                     offset, hex, sha256);
            free(buf);
            return NULL;
        }
    }
    return buf;
}

const char* mtkoss_blob_first(const char* paths, char* buf, size_t buflen) {
    const char* p = paths;
    while (p && *p) {
        size_t n;
        struct stat st;
        while (*p == ' ' || *p == '\t') p++;
        n = strcspn(p, " \t");
        if (n && n < buflen) {
            memcpy(buf, p, n);
            buf[n] = 0;
            if (stat(buf, &st) == 0) return buf;
        }
        p += n;
    }
    return NULL;
}
