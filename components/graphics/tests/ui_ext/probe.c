// SPDX-License-Identifier: Apache-2.0
/*
 * Calls getBitsPerPixel(int) of one libui_ext and prints one answer per format.
 * The method takes a this pointer that the stock implementation does not use.
 */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>

typedef int (*bpp_fn)(void*, int);

int main(int argc, char** argv) {
    static const int formats[] = {
            1,          2,          3,          4,          5,     0x11,       0x14,
            0x22,       0x23,       0x10c,      0x10d,      0x1ff, 0x32315659, 0x32315669,
            0x32315679, 0x7f000001, 0x7f000002, 0x7f000004, 0x100, 0,          -1};

    if (argc < 2) {
        fprintf(stderr, "usage: %s <libui_ext.so>\n", argv[0]);
        return 2;
    }
    void* h = dlopen(argv[1], RTLD_NOW);
    if (!h) {
        printf("dlopen=0 (%s)\n", dlerror());
        return 1;
    }
    bpp_fn fn = (bpp_fn)dlsym(h, "_ZN7android17GraphicBufferUtil15getBitsPerPixelEi");
    printf("dlopen=1 bpp=%s\n", fn ? "set" : "null");
    if (!fn) return 1;
    for (unsigned i = 0; i < sizeof(formats) / sizeof(formats[0]); i++)
        printf("bpp 0x%x=%d\n", formats[i], fn(NULL, formats[i]));
    return 0;
}
