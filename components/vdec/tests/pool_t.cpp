// SPDX-License-Identifier: Apache-2.0
/*
 * Differential driver for the component's picture memory (MtkossIonPool).
 *
 *   pool_t pool   the pool the component allocates its pictures from
 *   pool_t mem    eVideoMemAlloc, the entry point the stock component and the
 *                 stock driver use for the same buffers
 *
 * Both modes allocate the same two pictures and give them back, and print the
 * same fields, so tests/run.sh can compare stdout and the emulated ION log: the
 * component asks ION for exactly the buffer the stock component asked it for
 * (`mem` in run.sh proves eVideoMemAlloc itself against the stock library).
 */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "vcodec_abi.h"

#include "MtkossIonPool.h"

namespace {

struct Picture {
    size_t size;
};

/* One 1080p picture and one 640x480 one: the sizes the component asks for. */
const Picture kPictures[] = {
    { 1920 * 1088 * 3 / 2 },
    { 640 * 480 * 3 / 2 },
};

void report(const char *what, uint32_t pa, size_t size, int ok) {
    printf("%s pa=0x%08" PRIx32 " size=%zu ok=%d\n", what, pa, size, ok);
}

int run_pool() {
    MtkossIonPool pool;
    MtkossBuffer buffers[2];

    for (size_t i = 0; i < sizeof(kPictures) / sizeof(kPictures[0]); i++) {
        memset(&buffers[i], 0, sizeof(buffers[i]));
        if (!pool.alloc(kPictures[i].size, &buffers[i])) {
            report("picture", 0, kPictures[i].size, 0);
            return 1;
        }
        report("picture", buffers[i].pa, buffers[i].size, buffers[i].va != nullptr);
    }
    for (size_t i = 0; i < sizeof(kPictures) / sizeof(kPictures[0]); i++) {
        pool.free(buffers[i]);
        report("release", 0, kPictures[i].size, 1);
    }
    return 0;
}

int run_mem() {
    VAL_MEMORY_T records[2];

    for (size_t i = 0; i < sizeof(kPictures) / sizeof(kPictures[0]); i++) {
        memset(&records[i], 0, sizeof(records[i]));
        records[i].eMemType = VAL_MEM_TYPE_FOR_HW_CACHEABLE;
        records[i].u4MemSize = (VAL_ULONG_T)kPictures[i].size;
        records[i].eAlignment = VAL_MEM_ALIGN_64;
        records[i].eMemCodec = VAL_MEM_CODEC_FOR_VDEC;
        if (eVideoMemAlloc(&records[i], sizeof(records[i])) != VAL_RESULT_NO_ERROR) {
            report("picture", 0, kPictures[i].size, 0);
            return 1;
        }
        report("picture", (uint32_t)(uintptr_t)records[i].pvAlignMemPa, kPictures[i].size,
               records[i].pvAlignMemVa != nullptr);
    }
    for (size_t i = 0; i < sizeof(kPictures) / sizeof(kPictures[0]); i++) {
        if (eVideoMemFree(&records[i], sizeof(records[i])) != VAL_RESULT_NO_ERROR) {
            report("release", 0, kPictures[i].size, 0);
            return 1;
        }
        report("release", 0, kPictures[i].size, 1);
    }
    return 0;
}

}  // namespace

int main(int argc, char **argv) {
    const char *mode = argc > 1 ? argv[1] : "";

    if (!strcmp(mode, "pool"))
        return run_pool();
    if (!strcmp(mode, "mem"))
        return run_mem();
    fprintf(stderr, "usage: pool_t pool|mem\n");
    return 2;
}
