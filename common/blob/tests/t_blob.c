// Host test: symbol lookup and reads against a stock library given on the command line.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mtkoss_blob.h"

int main(int argc, char** argv) {
    long off, size;
    char why[256], hex[65];
    uint8_t md[32], *b;
    if (argc < 3) return 2;
    if (mtkoss_blob_symbol(argv[1], argv[2], &off, &size)) {
        printf("no symbol\n");
        return 1;
    }
    b = mtkoss_blob_read(argv[1], off, size, argc > 3 ? argv[3] : "", why, sizeof(why));
    if (!b) {
        printf("read failed: %s\n", why);
        return 1;
    }
    mtkoss_sha256(b, (size_t)size, md);
    mtkoss_sha256_hex(md, hex);
    printf("offset 0x%lx size %ld sha256 %s\n", off, size, hex);
    mtkoss_blob_file_sha256(argv[1], hex);
    printf("file %s\n", hex);
    free(b);
    return 0;
}
