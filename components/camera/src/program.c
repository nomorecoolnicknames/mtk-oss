// SPDX-License-Identifier: Apache-2.0
/*
 * Loading and applying a pass-1 register program; see program.h for what a program is and why it is
 * not in this repository.
 */
#define _GNU_SOURCE
#include "program.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "camera_isp.h"

struct cam_reg_write {
    uint32_t offset;
    uint32_t value;
    uint32_t delay_us; /* pause after the write */
};

struct cam_reg_program {
    struct cam_reg_write *writes;
    int count;
    int capacity;
    int refused;
};

/* Registers the driver programs itself, so a program must not. The base addresses are written at
 * enqueue and at every start of frame (camera_isp_D1.c:4195-4214, 9330-9351), the frame counters at
 * the same place (:4238-4244, 9353-9366), the reset register by ISP_Reset (:3275-3293) and the
 * viewfinder enable by this component. */
static const uint32_t kernel_owned[] = {
    CAMERA_ISP_REG_CAM_SW_CTL,     /* software reset, ISP_Reset */
    CAMERA_ISP_REG_IMGO_FBC,       /* frame counter, kernel pulses RCNT_INC */
    CAMERA_ISP_REG_RRZO_FBC,
    CAMERA_ISP_REG_IMGO_BASE,      /* DMA base, from the ring */
    CAMERA_ISP_REG_RRZO_BASE,
    0x74d4u,                       /* IMGO_D base, ISP_REG_ADDR_IMGO_D_BASE_ADDR */
    0x74f4u,                       /* RRZO_D base */
    0x901cu,                       /* CAMSV_IMGO_FBC */
    0x981cu,                       /* CAMSV2_IMGO_FBC */
    CAMERA_ISP_REG_IMGO_SV_BASE,   /* 0x9208, CAMSV DMA base */
    0x9228u,                       /* IMGO_SV_D base */
    CAMERA_ISP_REG_TG_VF_CON,      /* viewfinder enable: cam_pipe_start/stop */
    CAMERA_ISP_REG_TG2_VF_CON,
    CAMERA_ISP_REG_CAMSV_TG_VF_CON,
    0x9c14u,                       /* CAMSV2_TG_VF_CON */
};

int cam_reg_kernel_owned(uint32_t offset)
{
    for (size_t i = 0; i < sizeof(kernel_owned) / sizeof(kernel_owned[0]); i++)
        if (kernel_owned[i] == offset)
            return 1;
    return 0;
}

static int parse_line(const char *line, struct cam_reg_write *out)
{
    unsigned long offset, value;

    if (strncmp(line, "delay", 5) == 0) {
        unsigned long us;

        if (sscanf(line + 5, "%lu", &us) != 1)
            return -1;
        out->offset = 0;
        out->value = 0;
        out->delay_us = (uint32_t)us;
        return 1;
    }
    if (sscanf(line, "%lx %lx", &offset, &value) != 2)
        return -1;
    out->offset = (uint32_t)offset;
    out->value = (uint32_t)value;
    out->delay_us = 0;
    return 0;
}

struct cam_reg_program *cam_reg_load(const char *path)
{
    FILE *f;
    char line[256];
    struct cam_reg_program *prog;

    if (path == NULL) {
        errno = EINVAL;
        return NULL;
    }
    f = fopen(path, "r");
    if (f == NULL)
        return NULL;
    prog = calloc(1, sizeof(*prog));
    if (prog == NULL) {
        fclose(f);
        errno = ENOMEM;
        return NULL;
    }
    while (fgets(line, sizeof(line), f) != NULL) {
        char *hash = strchr(line, '#');
        char *text = line;
        struct cam_reg_write w;
        int kind;

        if (hash != NULL)
            *hash = '\0';
        /* A program is edited and concatenated by hand, and it can arrive through an editor that
         * writes CRLF, so leading blanks and a trailing CR are not an error. */
        while (*text == ' ' || *text == '\t')
            text++;
        if (*text == '\n' || *text == '\r' || *text == '\0')
            continue;
        kind = parse_line(text, &w);
        if (kind < 0) {
            fclose(f);
            cam_reg_free(prog);
            errno = EINVAL;
            return NULL;
        }
        if (prog->count == prog->capacity) {
            int cap = prog->capacity ? prog->capacity * 2 : 64;
            struct cam_reg_write *grown = realloc(prog->writes, (size_t)cap * sizeof(*grown));

            if (grown == NULL) {
                fclose(f);
                cam_reg_free(prog);
                errno = ENOMEM;
                return NULL;
            }
            prog->writes = grown;
            prog->capacity = cap;
        }
        prog->writes[prog->count++] = w;
    }
    fclose(f);
    return prog;
}

void cam_reg_free(struct cam_reg_program *prog)
{
    if (prog == NULL)
        return;
    free(prog->writes);
    free(prog);
}

int cam_reg_count(const struct cam_reg_program *prog)
{
    return prog ? prog->count : 0;
}

int cam_reg_refused(const struct cam_reg_program *prog)
{
    return prog ? prog->refused : 0;
}

int cam_reg_apply(struct cam_reg_program *prog, volatile uint8_t *regs, uint32_t window_size)
{
    if (prog == NULL || regs == NULL) {
        errno = EINVAL;
        return -1;
    }
    for (int i = 0; i < prog->count; i++) {
        const struct cam_reg_write *w = &prog->writes[i];

        if (w->offset == 0 && w->delay_us != 0) {
            usleep(w->delay_us);
            continue;
        }
        if (w->offset + 4 > window_size || w->offset < 0x4000u || cam_reg_kernel_owned(w->offset)) {
            prog->refused++;
            continue;
        }
        *(volatile uint32_t *)(regs + w->offset) = w->value;
        if (w->delay_us != 0)
            usleep(w->delay_us);
    }
    return 0;
}
