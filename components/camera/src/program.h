// SPDX-License-Identifier: Apache-2.0
/*
 * The register program: the ISP module registers that make pass-1 produce a picture. They are not
 * part of this component, because their contents are the phone's own tuning data (SPEC.md §8, captured with §9). A
 * program is a text file of offset/value pairs, produced from a capture of the stock stack, and the
 * pipe applies it to the mapped register window.
 *
 * The kernel owns a handful of registers - the DMA base addresses, the frame counters, the software
 * reset and the viewfinder enable - and programs them itself. A program that writes them would be
 * fighting the driver, so they are refused and counted instead.
 */
#ifndef MTKOSS_CAMERA_PROGRAM_H_
#define MTKOSS_CAMERA_PROGRAM_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct cam_reg_program;

/* Reads a program. Lines are "offset value delay" in hexadecimal, "delay <microseconds>" on its
 * own, or a comment after '#'; leading blanks and CRLF are tolerated because a program is edited
 * and concatenated by hand. A missing or unreadable file is an error, not an empty program. */
struct cam_reg_program *cam_reg_load(const char *path);
void cam_reg_free(struct cam_reg_program *prog);

/* Number of register writes in the program, and of those the kernel owns. */
int cam_reg_count(const struct cam_reg_program *prog);
int cam_reg_refused(const struct cam_reg_program *prog);

/* Applies the program to a mapped register window of window_size bytes. Writes past the window, or
 * to a register the kernel owns, are counted as refused and skipped. Returns 0, or -1 with errno
 * EINVAL for a window that cannot hold the program. */
int cam_reg_apply(struct cam_reg_program *prog, volatile uint8_t *regs, uint32_t window_size);

/* True for the registers the driver programs itself: the four pass-1 DMA base addresses, the CAMSV
 * ones, their frame counters, the software-reset register and the viewfinder enables. */
int cam_reg_kernel_owned(uint32_t offset);

#ifdef __cplusplus
}
#endif

#endif /* MTKOSS_CAMERA_PROGRAM_H_ */
