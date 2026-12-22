// SPDX-License-Identifier: Apache-2.0
/*
 * Calls every libged and libgpu_aux symbol the renderers import with the
 * argument shapes from their call sites and prints one answer per line.
 * Each case runs in a child so a fault is reported as CRASH.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/* MTK_GED_QUERY_INFO_MAX: the bound the stock libged enforces on
 * query_info's info argument (platform graphics_ged.h). */
#include "graphics_ged.h"

/* MTK_GPU_AUX_HAS_*: which libgpu_aux exports exist on this platform
 * (platform graphics_gpu_aux.h). */
#include "graphics_gpu_aux.h"

/* Buffer shape read by GpuAuxIsSupportFormat. */
struct ged_fake {
    /* ANativeWindowBuffer-shaped; GuiExtAuxIsSupportFormat (libgpu_aux
     * 0x270d) reads the format at +0x2c, so that is the only field we set. */
    int32_t pad[11];
    int32_t format; /* +0x2c */
};

static void* h_lib;
static void* G_ged; /* ged_create() */
static void* G_log; /* ged_log_connect("t5gedtag") */
static void* G_swd; /* ged_swd_create(0x20, 0) */
static void* G_aux; /* GpuAuxCreateContext(0x32315659, 3) */
static struct ged_fake g_buf;
static int g_fence_fd = -1;

static void* (*f_ged_create)(void);
static int (*f_ged_destroy)(void*);
static int (*f_ged_query_info)(void*, int, int, unsigned*);
static void* (*f_ged_log_connect)(const char*);
static int (*f_ged_log_disconnect)(void*);
static int (*f_ged_log_print)(void*, const char*, ...);
static int (*f_ged_log_tpt_print)(void*, const char*, ...);
static int (*f_ged_log_reset)(void*);
static void* (*f_ged_swd_create)(int, const char*);
static int (*f_ged_swd_push_fence)(void*, int, int);
static int (*f_ged_swd_destroy)(void*);
static int (*f_ged_dvfs_probe)(void*, int);
static int (*f_ged_dvfs_set_vsync_offset)(int);

static int (*f_aux_is_support)(void*);
static void* (*f_aux_create)(unsigned, unsigned);
static int (*f_aux_destroy)(void*);
static int (*f_aux_prepare)(void*, void*, int, int);
#if MTK_GPU_AUX_HAS_SET_BUFFER_CROP_SIZE
static int (*f_aux_crop)(void*, int, int);
#endif
#if MTK_GPU_AUX_HAS_IS_UIPQ_FORMAT
static int (*f_aux_is_uipq)(void*);
#endif
static int (*f_aux_convert)(void*);
static int (*f_aux_idx)(void*);
static void* (*f_aux_auxbuf)(void*);
static void* (*f_aux_srcbuf)(void*);

static void* Sym(const char* n) {
    void* p = dlsym(h_lib, n);
    if (!p) {
        fprintf(stderr, "probe: missing symbol %s: %s\n", n, dlerror());
        exit(2);
    }
    return p;
}

/* ---- one case per line ---------------------------------------------- */
static unsigned g_uout;
static uint64_t g_u64;

static long c_ged_create(void) {
    return f_ged_create() != NULL;
}
static long c_ged_destroy(void) {
    return f_ged_destroy(G_ged);
}
static long c_ged_destroy_null(void) {
    return f_ged_destroy(NULL);
}

static long q(int info, int size, int null_handle, int null_out) {
    unsigned v = 0x5a5a5a5a;

    g_u64 = 0;
    if (size == 8)
        g_u64 = f_ged_query_info(null_handle ? NULL : G_ged, (int)info, 8, (unsigned*)&g_u64);
    else
        g_u64 = f_ged_query_info(null_handle ? NULL : G_ged, (int)info, size, null_out ? NULL : &v);
    return (long)g_u64;
}
static long c_q0(void) {
    return q(0, 4, 0, 0);
}
static long c_q5(void) {
    return q(5, 4, 0, 0);
}
static long c_qc(void) {
    return q(0xc, 4, 0, 0);
}
static long c_q11(void) {
    return q(0x11, 4, 0, 0);
}
static long c_q12(void) {
    return q(0x12, 4, 0, 0);
}
#if MTK_GED_QUERY_INFO_MAX >= 0x12
/* First info value beyond the stock's accepted maximum: pins the bound.
 * Compiled only on platforms whose enum reaches past 0x12, so the MT6735
 * case list is unchanged. */
static long c_qabove(void) {
    return q(MTK_GED_QUERY_INFO_MAX + 1, 4, 0, 0);
}
#endif
static long c_qnullhandle(void) {
    return q(5, 4, 1, 0);
}
static long c_qnullout(void) {
    return q(5, 4, 0, 1);
}
static long c_qout0(void) {
    g_uout = 0x5a5a5a5a;
    f_ged_query_info(G_ged, 5, 4, &g_uout);
    return g_uout;
}
static long c_qout7(void) {
    g_uout = 0x5a5a5a5a;
    f_ged_query_info(G_ged, 0, 4, &g_uout);
    return g_uout;
}
static long c_q8(void) {
    g_u64 = 0;
    f_ged_query_info(G_ged, 0xc, 8, (unsigned*)&g_u64);
    return (long)(g_u64 & 0xffffffff);
}

static long c_log_connect(void) {
    return f_ged_log_connect("t5gedtag") != NULL;
}
static long c_log_print(void) {
    return f_ged_log_print(G_log, "t5 log %d", 7);
}
static long c_log_tpt(void) {
    return f_ged_log_tpt_print(G_log, "t5 tpt %d", 8);
}
static long c_log_print_null(void) {
    return f_ged_log_print(NULL, "t5 null");
}
static long c_log_reset(void) {
    return f_ged_log_reset(G_log);
}
static long c_log_disconnect(void) {
    return f_ged_log_disconnect(G_log);
}

static long c_swd_create(void) {
    return f_ged_swd_create(0x20, NULL) != NULL;
}
static long c_swd_push0(void) {
    return f_ged_swd_push_fence(G_swd, 0, g_fence_fd);
}
static long c_swd_push1(void) {
    return f_ged_swd_push_fence(G_swd, 1, g_fence_fd);
}
static long c_swd_push2(void) {
    return f_ged_swd_push_fence(G_swd, 2, g_fence_fd);
}
static long c_swd_push3(void) {
    return f_ged_swd_push_fence(G_swd, 3, g_fence_fd);
}
static long c_swd_push_negsfd(void) {
    return f_ged_swd_push_fence(G_swd, 0, -1);
}
static long c_swd_push_null(void) {
    return f_ged_swd_push_fence(NULL, 0, g_fence_fd);
}
/* A live swd_destroy is not compared: the stock joins a worker that hangs
 * under qemu, and its return is free()'s leftover. */
static long c_swd_destroy(void) {
    return f_ged_swd_destroy(G_swd);
}
static long c_swd_destroy_null(void) {
    return f_ged_swd_destroy(NULL);
}

static long c_dvfs_probe(void) {
    return f_ged_dvfs_probe(G_ged, (int)getpid());
}
static long c_dvfs_probe_null(void) {
    return f_ged_dvfs_probe(NULL, (int)getpid());
}
static long c_dvfs_offset(void) {
    return f_ged_dvfs_set_vsync_offset(-8000000);
}

/* ---- libgpu_aux ------------------------------------------------------ */
static long c_aux_support(int32_t fmt, int null_arg) {
    g_buf.format = fmt;
    return f_aux_is_support(null_arg ? NULL : &g_buf);
}
static long c_aux_sf_yv12(void) {
    return c_aux_support(0x32315659, 0);
}
static long c_aux_sf_0x14(void) {
    return c_aux_support(0x14, 0);
}
static long c_aux_sf_0x23(void) {
    return c_aux_support(0x23, 0);
}
static long c_aux_sf_0x5(void) {
    return c_aux_support(5, 0);
}
static long c_aux_sf_0x22(void) {
    return c_aux_support(0x22, 0);
}
static long c_aux_sf_0x100(void) {
    return c_aux_support(0x100, 0);
}
static long c_aux_sf_0x10f(void) {
    return c_aux_support(0x10f, 0);
}
static long c_aux_sf_null(void) {
    return c_aux_support(0x32315659, 1);
}

static long c_aux_create(void) {
    return f_aux_create(0x32315659u, 3u) != NULL;
}
static long c_aux_idx(void) {
    return f_aux_idx(G_aux);
}
static long c_aux_auxbuf(void) {
    return f_aux_auxbuf(G_aux) != NULL;
}
static long c_aux_srcbuf(void) {
    return f_aux_srcbuf(G_aux) != NULL;
}
static long c_aux_prepare_null(void) {
    return f_aux_prepare(G_aux, NULL, 240, 320);
}
static long c_aux_prepare(void) {
    return f_aux_prepare(G_aux, &g_buf, 240, 320);
}
#if MTK_GPU_AUX_HAS_SET_BUFFER_CROP_SIZE
static long c_aux_crop(void) {
    return f_aux_crop(G_aux, 240, 320);
}
#endif

#if MTK_GPU_AUX_HAS_IS_UIPQ_FORMAT
/* GpuAuxIsUIPQFormat reads the format at buffer+0x2c: 1..4 is UIPQ. */
static long c_aux_uipq(int32_t fmt, int null_arg) {
    g_buf.format = fmt;
    return f_aux_is_uipq(null_arg ? NULL : &g_buf);
}
static long c_aux_uipq_1(void) {
    return c_aux_uipq(1, 0);
}
static long c_aux_uipq_5(void) {
    return c_aux_uipq(5, 0);
}
static long c_aux_uipq_null(void) {
    return c_aux_uipq(1, 1);
}
#endif
static long c_aux_convert(void) {
    return f_aux_convert(G_aux);
}
static long c_aux_destroy(void) {
    return f_aux_destroy(G_aux);
}

struct case_t {
    const char* key;
    long (*fn)(void);
};

static const struct case_t g_ged_cases[] = {
        {"ged.create.nonnull", c_ged_create},
        {"ged.query_info.5.ret", c_q5},
        {"ged.query_info.0.ret", c_q0},
        {"ged.query_info.0xc.ret", c_qc},
        {"ged.query_info.0x11.ret", c_q11},
        {"ged.query_info.0x12.ret", c_q12},
#if MTK_GED_QUERY_INFO_MAX >= 0x12
        {"ged.query_info.above_max.ret", c_qabove},
#endif
        {"ged.query_info.nullhandle.ret", c_qnullhandle},
        {"ged.query_info.nullout.ret", c_qnullout},
        {"ged.query_info.0.out", c_qout0},
        {"ged.query_info.5.out", c_qout7},
        {"ged.query_info.0xc.size8.out", c_q8},
        {"ged.log_connect.nonnull", c_log_connect},
        {"ged.log_print.ret", c_log_print},
        {"ged.log_tpt_print.ret", c_log_tpt},
        {"ged.log_print.null.ret", c_log_print_null},
        {"ged.log_reset.ret", c_log_reset},
        {"ged.log_disconnect.ret", c_log_disconnect},
        {"ged.swd_create.nonnull", c_swd_create},
        {"ged.swd_push_fence.mode0.ret", c_swd_push0},
        {"ged.swd_push_fence.mode1.ret", c_swd_push1},
        {"ged.swd_push_fence.mode2.ret", c_swd_push2},
        {"ged.swd_push_fence.mode3.ret", c_swd_push3},
        {"ged.swd_push_fence.negfd.ret", c_swd_push_negsfd},
        {"ged.swd_push_fence.null.ret", c_swd_push_null},
        {"ged.swd_destroy.null.ret", c_swd_destroy_null},
        {"ged.dvfs_probe.ret", c_dvfs_probe},
        {"ged.dvfs_probe.null.ret", c_dvfs_probe_null},
        {"ged.dvfs_set_vsync_offset.ret", c_dvfs_offset},
        {"ged.destroy.ret", c_ged_destroy},
};

static const struct case_t g_aux_cases[] = {
        {"gpuaux.is_support_format.yv12", c_aux_sf_yv12},
        {"gpuaux.is_support_format.0x14", c_aux_sf_0x14},
        {"gpuaux.is_support_format.0x23", c_aux_sf_0x23},
        {"gpuaux.is_support_format.0x5", c_aux_sf_0x5},
        {"gpuaux.is_support_format.0x22", c_aux_sf_0x22},
        {"gpuaux.is_support_format.0x100", c_aux_sf_0x100},
        {"gpuaux.is_support_format.0x10f", c_aux_sf_0x10f},
        {"gpuaux.is_support_format.null", c_aux_sf_null},
        {"gpuaux.create.nonnull", c_aux_create},
        {"gpuaux.get_current_idx.ret", c_aux_idx},
        {"gpuaux.get_current_aux_buffer.nonnull", c_aux_auxbuf},
        {"gpuaux.get_current_source_buffer.nonnull", c_aux_srcbuf},
        /* Both NULL: the stock returns 0 without touching the buffer. */
        {"gpuaux.prepare_buffer.null.ret", c_aux_prepare_null},
        {"gpuaux.prepare_buffer.ret", c_aux_prepare},
#if MTK_GPU_AUX_HAS_SET_BUFFER_CROP_SIZE
        {"gpuaux.set_buffer_crop_size.ret", c_aux_crop},
#endif
#if MTK_GPU_AUX_HAS_IS_UIPQ_FORMAT
        {"gpuaux.is_uipq_format.1.ret", c_aux_uipq_1},
        {"gpuaux.is_uipq_format.5.ret", c_aux_uipq_5},
        {"gpuaux.is_uipq_format.null.ret", c_aux_uipq_null},
#endif
        {"gpuaux.do_conversion_if_need.ret", c_aux_convert},
        {"gpuaux.destory_context.ret", c_aux_destroy},
};

static void (*f_mark)(const char*);

static void Mark(const char* what) {
    if (f_mark) f_mark(what);
}

static void run_case(const struct case_t* c) {
    int pfd[2];
    pid_t pid;
    long v = 0;
    int st;

    if (pipe(pfd) != 0) {
        printf("%s=PROBE_ERROR\n", c->key);
        return;
    }
    Mark(c->key);
    fflush(NULL);
    pid = fork();
    if (pid == 0) {
        long r;
        close(pfd[0]);
        r = c->fn();
        if (write(pfd[1], &r, sizeof(r)) != sizeof(r)) _exit(3);
        _exit(0);
    }
    close(pfd[1]);
    if (read(pfd[0], &v, sizeof(v)) == sizeof(v) && waitpid(pid, &st, 0) == pid && WIFEXITED(st) &&
        WEXITSTATUS(st) == 0) {
        printf("%s=%ld\n", c->key, v);
    } else {
        waitpid(pid, &st, 0);
        if (WIFSIGNALED(st))
            printf("%s=CRASH(sig %d)\n", c->key, WTERMSIG(st));
        else
            printf("%s=CRASH(status %d)\n", c->key, WIFEXITED(st) ? WEXITSTATUS(st) : -1);
    }
    close(pfd[0]);
}

int main(int argc, char** argv) {
    const char *which, *path;
    size_t i;

    if (argc < 3) {
        fprintf(stderr, "usage: probe ged|gpuaux <library-path>\n");
        return 2;
    }
    setvbuf(stdout, NULL, _IONBF, 0); /* progress is visible if a case hangs */
    which = argv[1];
    path = argv[2];

    /* Give both sides liblog loaded, as in a graphics process. */
    (void)dlopen("liblog.so", RTLD_NOW | RTLD_GLOBAL);

    f_mark = (void (*)(const char*))dlsym(RTLD_DEFAULT, "t5_mark");

    h_lib = dlopen(path, RTLD_NOW);
    if (!h_lib) {
        printf("dlopen=0 (%s)\n", dlerror());
        return 1;
    }
    printf("dlopen=1\n");

    if (strcmp(which, "ged") == 0) {
        f_ged_create = (void* (*)(void))Sym("ged_create");
        f_ged_destroy = (int (*)(void*))Sym("ged_destroy");
        f_ged_query_info = (int (*)(void*, int, int, unsigned*))Sym("ged_query_info");
        f_ged_log_connect = (void* (*)(const char*))Sym("ged_log_connect");
        f_ged_log_disconnect = (int (*)(void*))Sym("ged_log_disconnect");
        f_ged_log_print = (int (*)(void*, const char*, ...))Sym("ged_log_print");
        f_ged_log_tpt_print = (int (*)(void*, const char*, ...))Sym("ged_log_tpt_print");
        f_ged_log_reset = (int (*)(void*))Sym("ged_log_reset");
        f_ged_swd_create = (void* (*)(int, const char*))Sym("ged_swd_create");
        f_ged_swd_push_fence = (int (*)(void*, int, int))Sym("ged_swd_push_fence");
        f_ged_swd_destroy = (int (*)(void*))Sym("ged_swd_destroy");
        f_ged_dvfs_probe = (int (*)(void*, int))Sym("ged_dvfs_probe");
        f_ged_dvfs_set_vsync_offset = (int (*)(int))Sym("ged_dvfs_set_vsync_offset");

        Mark("setup.ged_create");
        G_ged = f_ged_create();
        Mark("setup.ged_log_connect");
        G_log = f_ged_log_connect("t5gedtag");
        Mark("setup.ged_swd_create");
        G_swd = f_ged_swd_create(0x20, NULL);
        Mark("setup.end");
        printf("setup.ged_handle_nonnull=%d\n", G_ged != NULL);
        printf("setup.log_handle_nonnull=%d\n", G_log != NULL);
        printf("setup.swd_handle_nonnull=%d\n", G_swd != NULL);
        /* A real non-negative fd for the fence arguments. */
        g_fence_fd = open("/dev/null", O_RDWR);
        printf("setup.fence_fd_nonneg=%d\n", g_fence_fd >= 0);
        if (g_fence_fd < 0) g_fence_fd = 0;

        for (i = 0; i < sizeof(g_ged_cases) / sizeof(g_ged_cases[0]); i++)
            run_case(&g_ged_cases[i]);
    } else if (strcmp(which, "gpuaux") == 0) {
        f_aux_is_support = (int (*)(void*))Sym("GpuAuxIsSupportFormat");
        f_aux_create = (void* (*)(unsigned, unsigned))Sym("GpuAuxCreateContext");
        f_aux_destroy = (int (*)(void*))Sym("GpuAuxDestoryContext");
        f_aux_prepare = (int (*)(void*, void*, int, int))Sym("GpuAuxPrepareBuffer");
#if MTK_GPU_AUX_HAS_SET_BUFFER_CROP_SIZE
        f_aux_crop = (int (*)(void*, int, int))Sym("GpuAuxSetBufferCropSize");
#endif
#if MTK_GPU_AUX_HAS_IS_UIPQ_FORMAT
        f_aux_is_uipq = (int (*)(void*))Sym("GpuAuxIsUIPQFormat");
#endif
        f_aux_convert = (int (*)(void*))Sym("GpuAuxDoConversionIfNeed");
        f_aux_idx = (int (*)(void*))Sym("GpuAuxGetCurrentIdx");
        f_aux_auxbuf = (void* (*)(void*))Sym("GpuAuxGetCurrentAuxBuffer");
        f_aux_srcbuf = (void* (*)(void*))Sym("GpuAuxGetCurrentSourceBuffer");

        memset(&g_buf, 0, sizeof(g_buf));
        g_buf.format = 0x32315659;
        Mark("setup.gpuaux_create");
        G_aux = f_aux_create(0x32315659u, 3u);
        Mark("setup.end");
        printf("setup.aux_ctx_nonnull=%d\n", G_aux != NULL);

        for (i = 0; i < sizeof(g_aux_cases) / sizeof(g_aux_cases[0]); i++)
            run_case(&g_aux_cases[i]);
    } else {
        fprintf(stderr, "probe: unknown group %s\n", which);
        return 2;
    }
    fflush(NULL);
    return 0;
}
