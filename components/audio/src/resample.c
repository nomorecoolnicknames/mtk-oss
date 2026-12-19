// SPDX-License-Identifier: Apache-2.0
/*
 * Linear-interpolating sample-rate converter, stereo int16 in and out.
 *
 * The stock HAL converts between its fixed 48 kHz links and the client's rate
 * with libblisrc (a polyphase resampler with its own group delay); this is the
 * readable equivalent: for every input frame interval it emits the output
 * frames that fall inside it, interpolating linearly between the last input
 * frame and the current one.  It is not bit-identical to the stock converter
 * and does not try to be - see SPEC.md section 4.3.
 */
#include "resample.h"

void resample_init(struct resample* r, unsigned in_rate, unsigned out_rate) {
    r->step = (uint32_t)(((uint64_t)in_rate << 16) / (out_rate ? out_rate : 1));
    r->phase = 0;
    r->prev[0] = r->prev[1] = 0;
    r->primed = false;
}

size_t resample_capacity(const struct resample* r, size_t in_frames) {
    /* One output frame per `step` input frames, plus the one the phase can
     * still carry over from the previous call. */
    if (!r->step) return in_frames + 2;
    return (size_t)(((uint64_t)in_frames << 16) / r->step) + 2;
}

size_t resample_run(struct resample* r, const int16_t* in, size_t in_frames, int16_t* out,
                    size_t out_cap) {
    size_t i, n = 0;

    if (!in_frames) return 0;
    if (!r->primed) {
        r->prev[0] = in[0];
        r->prev[1] = in[1];
        r->primed = true;
        i = 1;
    } else {
        i = 0;
    }
    for (; i < in_frames; i++) {
        while (r->phase < 65536 && n < out_cap) {
            int32_t frac = (int32_t)r->phase;
            for (unsigned c = 0; c < 2; c++) {
                int32_t p = r->prev[c];
                int32_t v = in[2 * i + c];
                out[2 * n + c] = (int16_t)(p + (((v - p) * frac) >> 16));
            }
            n++;
            r->phase += r->step;
        }
        /* The caller sizes the buffer with resample_capacity(), so the loop
         * above never stops with this input frame unconsumed. */
        if (r->phase < 65536) break;
        r->prev[0] = in[2 * i];
        r->prev[1] = in[2 * i + 1];
        r->phase -= 65536;
    }
    return n;
}
