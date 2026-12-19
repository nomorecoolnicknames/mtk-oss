// SPDX-License-Identifier: Apache-2.0
/*
 * Sample-rate conversion between the client's rate and the rate a kernel link
 * runs at.  The stock HAL uses libblisrc for the same job; this one is a plain
 * linear interpolator, described in SPEC.md section 4.3.
 */
#ifndef MTKOSS_AUDIO_RESAMPLE_H
#define MTKOSS_AUDIO_RESAMPLE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct resample {
    uint32_t step;   /* input frames per output frame, 16.16 fixed point */
    uint32_t phase;  /* position between prev[] and the next input frame */
    int16_t prev[2]; /* last input frame, kept across calls */
    bool primed;
};

void resample_init(struct resample* r, unsigned in_rate, unsigned out_rate);

/* Frames resample_run() can produce for in_frames input frames. */
size_t resample_capacity(const struct resample* r, size_t in_frames);

/*
 * Convert in_frames stereo input frames to as many output frames as fit in
 * out_cap.  The state carries over, so successive calls sound continuous.
 */
size_t resample_run(struct resample* r, const int16_t* in, size_t in_frames, int16_t* out,
                    size_t out_cap);

#endif
