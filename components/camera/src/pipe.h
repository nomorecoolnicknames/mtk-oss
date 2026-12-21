// SPDX-License-Identifier: Apache-2.0
/*
 * The pass-1 preview pipe: sensor mode, TG, the ISP's buffer ring and the frame-complete interrupt,
 * for one sensor at a time. SPEC.md §6-§8 describes the sequence and says which parts of it are
 * the kernel's job and which are the caller's.
 *
 * The pipe does not allocate memory and does not program the ISP's tuning registers: the caller
 * hands in DMA buffers it owns (ION + M4U, components/graphics and components/media), and the
 * per-mode register program comes from a capture of the phone's own stack (§8, §9). Everything else -
 * the order of the ioctls, the TG window, the ring, the interrupt wait - is here.
 */
#ifndef MTKOSS_CAMERA_PIPE_H_
#define MTKOSS_CAMERA_PIPE_H_

#include <stdint.h>

#include "sensor.h"

#ifdef __cplusplus
extern "C" {
#endif

/* One DMA destination for pass-1 output. vaddr is the caller's mapping (logged and passed to the
 * kernel, which never dereferences it) and mva is the M4U address the ISP writes to. */
struct cam_pipe_buffer {
    void *vaddr;
    uint32_t mva;
    uint32_t size;
};

/* A frame the pipe reports as finished. The image fields come from the kernel's dequeue answer
 * (ISP_RT_BUF_INFO_STRUCT, SPEC.md §8.4), so they describe what the hardware wrote, not what was
 * requested. */
struct cam_pipe_frame {
    void *vaddr;
    uint32_t mva;
    uint32_t timestamp_s;
    uint32_t timestamp_us;
    uint32_t width;  /* image.w: the TG's width */
    uint32_t height; /* image.h */
    uint32_t xsize;  /* bytes per line as the DMA saw it */
    uint32_t stride;
};

struct cam_pipe_cfg {
    unsigned int socket;        /* CAMERA_SENSOR_SOCKET_MAIN or _MAIN2 */
    /* {socket << 16 | index} per slot, as cam_sensor_set_driver wants. */
    uint32_t drv_index[2];
    uint32_t width;             /* sensor output size of the mode, e.g. 640x480 */
    uint32_t height;
    uint32_t grab_x;            /* where that window starts in the sensor's frame */
    uint32_t grab_y;
    uint32_t bytes_per_line;    /* stride of the mode's frame, for the DMA descriptor */
    int scenario;               /* CAMERA_SENSOR_SCENARIO_* to load before starting */
    const struct cam_pipe_buffer *buffers;
    int buffer_count;           /* 2..CAMERA_ISP_RING_DEPTH */
    const char *tuning_path;    /* optional register program, SPEC.md §8; NULL for none */
};

/* The kernel's ring holds 16 buffers (ISP_RT_BUF_SIZE, inc/camera_isp_D1.h:482) and the dequeue
 * queue one (P1_DEQUE_CNT, :480). */
#define CAMERA_ISP_RING_DEPTH 16

struct cam_pipe;

/* Powers the sensor, reads its mode, opens the ISP and prepares the ring. Does not start a frame.
 * Returns NULL and sets errno on failure. */
struct cam_pipe *cam_pipe_open(const struct cam_pipe_cfg *cfg);

/* Programs the TG, activates the IMGO port, enqueues every buffer and enables the viewfinder. After
 * this the sensor streams and cam_pipe_wait_frame returns frames. */
int cam_pipe_start(struct cam_pipe *p);

/* The sensor descriptor the pipe opened; see pipe.c for why a caller must use this one and not
 * open the node again. Returns -1 for a NULL pipe. */
int cam_pipe_sensor_fd(const struct cam_pipe *p);

/* Waits for one pass-1-done interrupt, dequeues the buffer it finished, re-enqueues it and fills
 * *frame. timeout_ms bounds the wait (0 means the kernel's own immediate timeout). Returns 0 with a
 * frame, -1 with errno EAGAIN if no frame arrived in time, or -1 with another errno. */
int cam_pipe_wait_frame(struct cam_pipe *p, struct cam_pipe_frame *frame, int timeout_ms);

/* Disables the viewfinder, deactivates the port and resets the pass-1 block, in that order: the
 * reset must not race a frame the hardware is still writing. */
int cam_pipe_stop(struct cam_pipe *p);

/* Stops if needed, powers the sensor off and drops the ISP reference. */
void cam_pipe_close(struct cam_pipe *p);

#ifdef __cplusplus
}
#endif

#endif /* MTKOSS_CAMERA_PIPE_H_ */
