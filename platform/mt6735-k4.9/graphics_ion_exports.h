// SPDX-License-Identifier: Apache-2.0
#ifndef MTK_GRAPHICS_ION_EXPORTS_H
#define MTK_GRAPHICS_ION_EXPORTS_H

/*
 * Export set of the platform's stock libion_mtk.so beyond the common core,
 * found by ELF symbol (readelf --dyn-syms), not by offset. The replacement,
 * the client header and the API probe follow it so both sides of the
 * differential test offer the same entry points.
 *
 * The CT07 and M5c stock libion_mtk.so export neither ion_alloc_camera nor
 * ion_cache_sync_flush_range(_va); its cache sync entry point is
 * ion_cache_sync_flush_all only.
 */

#define MTK_ION_HAS_ALLOC_CAMERA 0

#define MTK_ION_HAS_FLUSH_RANGE 0

#endif /* MTK_GRAPHICS_ION_EXPORTS_H */
