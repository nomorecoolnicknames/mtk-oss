// Full CVSD encode through the stock libcvsd_mtk.so, to confirm the codec
// ABI by execution (SPEC.md section 3.8).  Not a differential test: there
// is no open replacement to compare against, the component's verdict for
// these libraries is deletion.  Build and run through tests/smoke/run.sh,
// which preloads drvb_stub.so (the encoder calls drvb_f0 on every Process).
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>

typedef void (*init_fn)(void *state);
typedef int (*process_fn)(void *state, short *in, int *in_samples,
                          unsigned char *out, int *out_bytes);

int main(void) {
    void *h = dlopen("libcvsd_mtk.so", RTLD_NOW);
    if (!h) { printf("dlopen failed: %s\n", dlerror()); return 1; }
    init_fn init = (init_fn)dlsym(h, "CVSD_ENC_Init");
    process_fn proc = (process_fn)dlsym(h, "CVSD_ENC_Process");
    if (!init || !proc) { printf("dlsym failed\n"); return 1; }

    unsigned char state[12];
    memset(state, 0, sizeof(state));
    init(state);
    printf("state after init:");
    for (int i = 0; i < 12; i++) printf(" %02x", state[i]);
    printf("\n");

    short pcm[160];
    for (int i = 0; i < 160; i++) pcm[i] = (short)((i * 997) % 30000 - 15000);
    unsigned char out[64];
    int in_samples = 160, out_bytes = (int)sizeof(out);
    memset(out, 0, sizeof(out));
    int r = proc(state, pcm, &in_samples, out, &out_bytes);
    printf("process ret=%d in_remaining=%d out_bytes=%d\n", r, in_samples, out_bytes);
    printf("encoded:");
    for (int i = 0; i < out_bytes && i < 20; i++) printf(" %02x", out[i]);
    printf("\n");
    return 0;
}
