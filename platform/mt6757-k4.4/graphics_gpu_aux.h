// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_GPU_AUX_H
#define MTK_GRAPHICS_GPU_AUX_H

/*
 * Export set of the platform's stock libgpu_aux.so, found by ELF symbol.
 * The probe and the replacement follow it so both sides of the
 * differential test offer the same entry points.
 *
 * Pro 7s stock libgpu_aux.so vs the CT07 one: no GpuAuxSetBufferCropSize,
 * but GpuAuxIsUIPQFormat (a thunk at .text:0x23e0 to GuiExtAuxIsUIPQFormat
 * at .text:0x2602: 1 when the buffer format at +0x2c is one of 1..4, 0 for
 * NULL and everything else).
 */

#define MTK_GPU_AUX_HAS_SET_BUFFER_CROP_SIZE 0

#define MTK_GPU_AUX_HAS_IS_UIPQ_FORMAT 1

#endif /* MTK_GRAPHICS_GPU_AUX_H */
