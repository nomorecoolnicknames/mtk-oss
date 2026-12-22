// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_GPU_AUX_H
#define MTK_GRAPHICS_GPU_AUX_H

/*
 * Export set of the platform's stock libgpu_aux.so, found by ELF symbol.
 * The probe and the replacement follow it so both sides of the
 * differential test offer the same entry points.
 */

/* CT07 stock libgpu_aux.so exports GpuAuxSetBufferCropSize. */
#define MTK_GPU_AUX_HAS_SET_BUFFER_CROP_SIZE 1

/* No CT07 stock export named GpuAuxIsUIPQFormat. */
#define MTK_GPU_AUX_HAS_IS_UIPQ_FORMAT 0

#endif /* MTK_GRAPHICS_GPU_AUX_H */
