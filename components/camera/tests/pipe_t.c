// SPDX-License-Identifier: Apache-2.0
/*
 * Driver for the pipe: runs one named scenario and prints what the pipe reported. The emulated
 * kernel writes its own trace to stderr, so a run produces two comparable streams.
 *
 *   pipe_t preview [program-file]   open, start, two frames, stop, close
 *   pipe_t timeout                  the same, but the emulated kernel never raises the interrupt
 *   pipe_t program <file>           apply a register program and report what it wrote and refused
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pipe.h"
#include "program.h"

#define FRAME_WIDTH 640u
#define FRAME_HEIGHT 480u
#define FRAME_BYTES (FRAME_WIDTH * FRAME_HEIGHT * 2u) /* RAW10 in two bytes per pixel */
#define FRAME_STRIDE (FRAME_WIDTH * 2u)

static const char *g_scenario;
static unsigned char *g_mem[3];
static struct cam_pipe_buffer g_buf[3];

static void report(const char *what, int ret)
{
    printf("%s ret=%d", what, ret);
    if (ret < 0)
        printf(" errno=%s", strerror(errno));
    printf("\n");
}

/* The buffers the pipe writes into. The MVAs are the values the M4U would have handed out; nothing
 * here dereferences them, the kernel only stores them (SPEC.md §8.4). */
static int make_buffers(void)
{
    for (int i = 0; i < 3; i++) {
        g_mem[i] = malloc(FRAME_BYTES);
        if (g_mem[i] == NULL)
            return -1;
        memset(g_mem[i], 0, FRAME_BYTES);
        g_buf[i].vaddr = g_mem[i];
        g_buf[i].mva = 0x20000000u + (uint32_t)i * 0x00100000u;
        g_buf[i].size = FRAME_BYTES;
    }
    return 0;
}

static struct cam_pipe_cfg make_cfg(const char *program)
{
    struct cam_pipe_cfg cfg;

    memset(&cfg, 0, sizeof(cfg));
    cfg.socket = CAMERA_SENSOR_SOCKET_MAIN;
    cfg.drv_index[0] = (CAMERA_SENSOR_SOCKET_MAIN << 16) | EMU_MAIN_INDEX;
    cfg.drv_index[1] = (CAMERA_SENSOR_SOCKET_SUB << 16) | EMU_SUB_INDEX;
    cfg.width = FRAME_WIDTH;
    cfg.height = FRAME_HEIGHT;
    /* The sensor's own window starts 4 pixels into its 648x488 frame; the driver exports only the
     * active size, so the offsets come from the mode table (SPEC.md §7). */
    cfg.grab_x = 4;
    cfg.grab_y = 4;
    cfg.bytes_per_line = FRAME_STRIDE;
    cfg.scenario = CAMERA_SENSOR_SCENARIO_PREVIEW;
    cfg.buffers = g_buf;
    cfg.buffer_count = 3;
    cfg.tuning_path = program;
    return cfg;
}

static int run_preview(const char *program, int frames)
{
    struct cam_pipe_cfg cfg = make_cfg(program);
    struct cam_pipe *pipe;
    struct cam_pipe_frame frame;

    if (make_buffers() != 0)
        return 1;
    pipe = cam_pipe_open(&cfg);
    report("open", pipe == NULL ? -1 : 0);
    if (pipe == NULL)
        return 1;
    report("start", cam_pipe_start(pipe));
    for (int i = 0; i < frames; i++) {
        memset(&frame, 0, sizeof(frame));
        if (cam_pipe_wait_frame(pipe, &frame, 500) != 0) {
            report("frame", -1);
            continue;
        }
        printf("frame %d mva=0x%08x ts=%u.%06u size=%ux%u xsize=%u stride=%u\n", i, frame.mva,
               frame.timestamp_s, frame.timestamp_us, frame.width, frame.height, frame.xsize,
               frame.stride);
    }
    if (g_scenario != NULL && strcmp(g_scenario, "timeout") == 0)
        report("frame-after-timeout", cam_pipe_wait_frame(pipe, &frame, 10));
    report("stop", cam_pipe_stop(pipe));
    cam_pipe_close(pipe);
    printf("closed\n");
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s preview|timeout [program] | program <file>\n", argv[0]);
        return 2;
    }
    g_scenario = argv[1];
    if (strcmp(g_scenario, "program") == 0) {
        /* A program is data, so it is tested on its own: what it counts, what it refuses, and
         * what it leaves in a register window it is given. */
        struct cam_reg_program *prog;
        unsigned char window[0x10000];

        if (argc < 3) {
            fprintf(stderr, "usage: %s program <file>\n", argv[0]);
            return 2;
        }
        prog = cam_reg_load(argv[2]);
        report("load", prog == NULL ? -1 : 0);
        if (prog == NULL)
            return 1;
        printf("entries=%d\n", cam_reg_count(prog));
        memset(window, 0, sizeof(window));
        report("apply", cam_reg_apply(prog, window, sizeof(window)));
        printf("refused=%d\n", cam_reg_refused(prog));
        printf("reg 0x4004=0x%08x reg 0x4028=0x%08x reg 0x7300=0x%08x reg 0x4414=0x%08x\n",
               *(uint32_t *)(window + 0x4004), *(uint32_t *)(window + 0x4028),
               *(uint32_t *)(window + 0x7300), *(uint32_t *)(window + 0x4414));
        cam_reg_free(prog);
        return 0;
    }
    return run_preview(argc > 2 ? argv[2] : NULL, 2);
}
