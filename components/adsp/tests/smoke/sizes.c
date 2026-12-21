// Measure the state-buffer sizes the stock SCO codec libraries ask for.
// Execution ground for SPEC.md section 3.8; not a differential test.
// Build and run through tests/smoke/run.sh.
#include <dlfcn.h>
#include <stdio.h>

static void size(const char *lib, const char *sym) {
    void *h = dlopen(lib, RTLD_NOW);
    if (!h) { printf("%s: dlopen failed: %s\n", lib, dlerror()); return; }
    int (*fn)(void) = (int (*)(void))dlsym(h, sym);
    if (!fn) { printf("%s: %s missing\n", lib, sym); return; }
    printf("%s %s() = %d\n", lib, sym, fn());
}

int main(void) {
    size("libcvsd_mtk.so", "CVSD_ENC_GetBufferSize");
    size("libcvsd_mtk.so", "CVSD_DEC_GetBufferSize");
    size("libmsbc_mtk.so", "MSBC_ENC_GetBufferSize");
    size("libmsbc_mtk.so", "MSBC_DEC_GetBufferSize");
    return 0;
}
