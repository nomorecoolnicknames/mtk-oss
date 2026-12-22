// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_ION_EXPORTS_H
#define MTK_GRAPHICS_ION_EXPORTS_H

/*
 * Export set of the platform's stock libion_mtk.so beyond the common core,
 * found by ELF symbol (readelf --dyn-syms), not by offset. The replacement,
 * the client header and the API probe follow it so both sides of the
 * differential test offer the same entry points.
 *
 * Pro 7s stock libion_mtk.so exports three symbols the CT07 one does not:
 *   ion_alloc_camera            .text:0xc24: tail-calls ion_alloc with
 *                                 heap mask 1<<12 (ION_HEAP_CAMERA_MASK,
 *                                 mtk_ion.h:22,30)
 *   ion_cache_sync_flush_range  .text:0xdb1: the SAME address as
 *                                 ion_cache_sync_flush_all — an alias that
 *                                 sends ION_DMA_CACHE_FLUSH_ALL (6)
 *   ion_cache_sync_flush_range_va .text:0xdfc: sys_cmd ION_SYS_DMA_OP,
 *                                 va and size from the arguments, dma_type
 *                                 ION_DMA_FLUSH_BY_RANGE_USE_VA (5)
 */

#define MTK_ION_HAS_ALLOC_CAMERA 1

#define MTK_ION_HAS_FLUSH_RANGE 1

#endif /* MTK_GRAPHICS_ION_EXPORTS_H */
