# graphics component specification

This component replaces the closed 32-bit graphics buffer and helper libraries
of MediaTek MT6735/MT6737 phones running a 3.18 kernel and Android 11 userspace.
All evidence below comes from running the stock modules under qemu against the
phone's system tree, from their disassembly, and from the kernel source tree of
the reference phone. Kernel ABI values and platform defaults live in
`platform/mt6735-k3.18/graphics*.h`; per-phone run-time values are read from
`graphics.conf` with `mtkoss_config_load("graphics")` and every key is
documented in `CONFIG.md`.  The reference phone's file is
`devices/ctyon-ct07/graphics/graphics.conf`.

Modules:

| module | replaces | stock file |
|---|---|---|
| gralloc | `gralloc.<platform>.so` | `/system/lib/hw/gralloc.<platform>.so` |
| ion_mtk | `libion_mtk.so` and the `libion.so` client ABI | `/system/lib/libion_mtk.so`, `/system/lib/libion.so` |
| gralloc_extra | `libgralloc_extra.so` | `/system/lib/libgralloc_extra.so` |
| memtrack | `memtrack.<platform>.so` | `/system/lib/hw/memtrack.<platform>.so` |
| ui_ext | `libui_ext.so` (debug stub) | `/system/lib/libui_ext.so` |
| ged | `libged.so` (bridge client, no DVFS policy) | `/system/lib/libged.so` |
| gpu_aux | `libgpu_aux.so` (stub, no aux conversion) | `/system/lib/libgpu_aux.so` |

`libgui_ext.so` and `bin/guiext-server` are not replaced: `libgui_ext` is a
binder GUI-extension service client with two per-frame consumers and the
extension cannot be used on a single 240x320 display; `bin/guiext-server` is a
binder service that no init script or other binary references.

## 1. Exported interface and module loading

### 1.1 gralloc module

`HMI` (`HAL_MODULE_INFO_SYM`) is a `gralloc_module_t` plus private fields. The
stock module is 452 bytes; its method table has:

| offset | field | stock method |
|---|---|---|
| 128 | `registerBuffer` | present |
| 132 | `unregisterBuffer` | present |
| 136 | `lock` | present |
| 140 | `unlock` | present |
| 144 | `perform` | NULL |
| 148 | `lock_ycbcr` | present |
| 152/156/160 | `lockAsync`, `unlockAsync`, `lockAsync_ycbcr` | NULL |
| 164/168 | `getTransportSize`, `validateBufferSize` | outside the stock struct |

`module_api_version` is 1, `hal_api_version` 0, id `gralloc`, name
`Graphics Memory Allocator Module`, author `ARM Ltd.`

`methods->open(module, id, dev)` accepts only `"gpu0"` (alloc device) and
`"extra"` (extra device). Every other id, including `"fb0"`, `"gralloc"` and
`""`, returns `-EINVAL`. The replacement keeps the same module instance for all
open calls and one ION client per process (module offset 200 in the stock
module).

### 1.2 memtrack module

`HMI` is 136 bytes: `hw_module_t` followed by `init` and `getMemory`;
`methods->open` is NULL, so `android.hardware.memtrack@1.0-impl` treats the
module itself as the `memtrack_module_t`. The replacement exports the same
twelve symbols as the stock module (`HMI`, `mtk_memtrack_init`,
`mtk_memtrack_get_memory`, `graphic_memtrack_init`,
`graphic_memtrack_get_memory`, `gl_memtrack_init`, `gl_memtrack_get_memory`,
`travel_dir`, `dir_path`, `file_num`, `filename`, `record_templates`).

### 1.3 ION and helper libraries

`libion_mtk.so` exports twelve functions: `ion_alloc_mm`,
`ion_alloc_syscontig`, `ion_mmap`, `ion_munmap`, `ion_share_close`,
`ion_custom_ioctl`, `mt_ion_open`, `ion_cache_sync_flush_all`,
`ion_dma_map_area`, `ion_dma_unmap_area`, `ion_dma_map_area_va`,
`ion_dma_unmap_area_va`. The replacement also exports the plain `libion.so`
client (`ion_open`, `ion_close`, `ion_is_legacy`, `ion_alloc`, `ion_free`,
`ion_share`, `ion_map`, `ion_import`, `ion_sync_fd`), which Android 11 no
longer ships.

The mt6757 (Pro 7s) stock `libion_mtk.so` exports three more, declared in
`platform/mt6757-k4.4/graphics_ion_exports.h` (found by ELF symbol) and
implemented by the replacement behind the same macros: `ion_alloc_camera`
(tail-calls `ion_alloc` with heap mask `1 << 12`, the camera heap id,
stock .text:0xc24), `ion_cache_sync_flush_range` (the same code address as
`ion_cache_sync_flush_all`, stock .text:0xdb1 — an alias that sends
`ION_DMA_CACHE_FLUSH_ALL`) and `ion_cache_sync_flush_range_va` (sends
`ION_SYS_DMA_OP` with the argument va and size and dma_type
`ION_DMA_FLUSH_BY_RANGE_USE_VA`, stock .text:0xdfc). The CT07 stock has
none of the three, so they compile out there.

`libgralloc_extra.so` exports the C API (`gralloc_extra_query`,
`gralloc_extra_perform`, `gralloc_extra_getIonFd`, `gralloc_extra_getBufInfo`,
`gralloc_extra_getSecureBuffer`, `gralloc_extra_setBufParameter`,
`gralloc_extra_getMVA`, `gralloc_extra_setBufInfo`, `gralloc_extra_sf_init`,
`gralloc_extra_sf_set_status`, `gralloc_extra_sf_set_status2`) and the mangled
`android::GraphicBufferExtra` constructor/destructor/methods and
`android::Singleton<GraphicBufferExtra>` symbols.

## 2. Private gralloc handle and allocator state

### 2.1 Handle layout (152 bytes, 32-bit words)

| offset | name | meaning |
|---|---|---|
| 0 | version | 12 (`sizeof(native_handle_t)`) |
| 4 | numFds | 1 |
| 8 | numInts | 34 |
| 12 | fd | dma-buf descriptor from `ION_IOC_SHARE` |
| 16 | ion_handle | `ion_user_handle_t` from `ION_IOC_ALLOC` / import |
| 20 | magic | `0x03141592` |
| 24 | format | requested/rewritten format |
| 28 | reserved | 0 |
| 32 | format_copy | same as format |
| 36 | reserved | 0 |
| 40 | byte_stride | bytes per line |
| 44 | heap_flags | 0x04 multimedia, 0x24 framebuffer, plus bit mask |
| 48 | usage | requested usage |
| 52 | size | ION allocation length |
| 56 | width | requested width |
| 60 | height | requested height |
| 64 | width_align | equals width |
| 68 | height_align | equals height |
| 72 | stride | pixels per line, also `*stride` out argument |
| 76 | reserved | 0 |
| 80 | base | CPU mapping, 0 for PROTECTED |
| 84 | reserved | 0 |
| 88 | map_flags | `0x40000000` when mapped, 0 when not |
| 92 | lock_usage | `usage & 0xf0` of last lock/lock_ycbcr |
| 96 | pid | owning process pid, rewritten by registerBuffer |
| 100 | flag_100 | 1, or 2/3/4 from `usage & 0x30000000` |
| 104 | reserved | framebuffer fd word, 0 here |
| 108 | reserved | 0 |
| 112 | offset | added to mmap result, always 0 here |
| 116 | reserved | 0 |
| 120 | vstride | vertical stride |
| 124 | size_2 | computed geometry size (differs from 52 for NULL_BUFFER) |
| 128 | secure_handle | secure buffer handle, 0 unless secure |
| 132..140 | reserved | 0 |
| 144 | vertical_2nd_stride | camera-orientation buffer |
| 148 | byte_2nd_stride | camera-orientation buffer |

`heap_flags` bits: 0x04 ION, 0x08 TEE-secure, 0x10 secmem, 0x20 secure HWC,
0x01 framebuffer, 0x02 UMP. Only ION buffers are allocated here.

Every entry point validates `version == 12`, `numInts == 34`, `numFds == 1`
and `magic == 0x03141592`; a wrong field logs all four fields with tag
`gralloc` and returns `-EINVAL`.

### 2.2 Alloc device

`alloc_device_t` is 104 bytes (`hw_device_t` is 64 bytes): `close` at 60, `alloc`
at 64, `free` at 68. `open("gpu0")` opens the module's ION client
(`mt_ion_open("gralloc")`); failure returns `-1`. A second `open` creates a
second device but reuses the module's one ION descriptor.

## 3. Allocation rules

### 3.1 Formats and usage rewrite

Formats: `0x1` RGBA_8888, `0x2` RGBX_8888, `0x4` RGB_565, `0x5` BGRA_8888,
`0x11` NV21, `0x14` YCbCr_422_I, `0x22` IMPLEMENTATION_DEFINED, `0x23`
YCbCr_420_888, `0x10c` YUYV, `0x10d` MTK I420_DI, `0x32315659` YV12,
`0x32315669` private block YUV, `0x32315679` YUV_PRIVATE, `0x7f000001`
NV12_BLK. `0x110` NV12 is refused with `-EINVAL`; odd width or height is
refused for NV21, YV12, YUYV, I420_DI and 0x32315669; zero width or height returns `-1`;
`usage & 0x01000000` (SECURE) returns `-1` without a TEE.

Formats `0x22` and `0x23` are rewritten from usage before geometry:

| requested | usage condition | allocated format |
|---|---|---|
| 0x22 | `usage & 0x10000` | YV12 |
| 0x22 | `(usage & 0x60100) == 0x60100` | YV12 |
| 0x22 | `(usage & 0x60800) == 0x60800` | YV12 |
| 0x22 | `(usage & 0x60000) == 0x60000` | 0x14 YCbCr_422_I |
| 0x22 | otherwise | 0x1 RGBA_8888 |
| 0x23 | `(usage & 0x60100/0x60800/0x60000) == mask` | YV12 |
| 0x23 | otherwise | 0x23 unchanged |

Both words 24 and 32 carry the rewritten format. `GFX_USAGE_*` constants in
`graphics_abi.h` include `CAMERA_ORIENTATION` (`0x02000000`) and
`NULL_BUFFER` (`0x80000000`, which makes the ION allocation 0x400 while word
124 keeps the computed geometry size).

### 3.2 Geometry (A(x,n) = round x up to a multiple of n)

| class | formats | stride | byte_stride | vstride | size |
|---|---|---|---|---|---|
| RGB32 | 1, 2, 5 | A(w,16); A(w,32) with HW_FB | stride*4 | h | byte_stride*h |
| RGB16 | 4 | A(w,32) | stride*2 | h | byte_stride*h |
| YUV420 1.5 | 0x11, YV12 | A(w,16) | stride | h | A(w,32)*(A(h,32)+1)*3/2 |
| YUYV | 0x10c, 0x14 | A(w,32) | stride | max(16,A(h,16)) | (2*stride+2)*(vstride+1) |
| I420_DI, block 1.5 | 0x10d, 0x32315669 | w | w | h | (3*A(w,64)/2)*(A(h,64)+1) |
| YUV420 flexible | 0x23 | A(w,16) | stride | h | 2*A(w,64)*(A(h,64)+1) |
| YUV420 block | NV12_BLK, YUV_PRIVATE | A(w,16) | stride | A(h,32) | 2*A(w,64)*(A(h,64)+1) |
| codec blocks | 0x7f000002 | A(w,16) | stride | A(h,32) | 2*W*(H+1) |
| codec blocks, 10 bit | 0x32315689 | A(w,16) | stride | A(h,32) | W*(H+1)*15/8 |
| codec blocks, 10 bit | 0x7f000005 | A(w,64) | stride | A(h,64) | W*(H+1)*15/8 |
| codec blocks, 10 bit | 0x7f000004 | A(w,16) | stride | A(h,32) | w16*(h32+1)*15/8 |
| compressed blocks | 0x10f | A(w,16) | stride | A(h,32) | W*H*3/2 + T(W*H) |
| compressed, 10 bit | 0x7f000007 | A(w,64) | stride | A(h,64) | W*H*15/8 + T(W*H) |
| compressed, 10 bit | 0x7f000006 | A(w,16) | stride | A(h,32) | w16*h32*15/8 + T(w16*h32) |

W = A(w,64), H = A(h,64), w16 = A(w,16), h32 = A(h,32) and
T(n) = A(n/256,64)*3/2 + 320, the compression table. `0x7f000003` is refused.
The sizes were fitted to the stock module's answers for every size of the
sweep; the replacement matches all of them.

For YUYV/422 with `CAMERA_ORIENTATION`, the size becomes
`max(2*(A(w,32)+1)*(A(h,16)+1), 2*(A(h,32)+1)*(A(w,16)+1))`, word 144 becomes
`A(w,16)` and word 148 becomes `A(h,32)`.

Word 100 is 1 by default, 2 when `usage & 0x20000000`, 3 when
`usage & 0x10000000`, and 4 when both bits are set.

### 3.3 ION allocation

Heap mask is `ION_HEAP_FB_MASK` (`1 << 11`) when `usage & GRALLOC_USAGE_HW_FB`,
else `ION_HEAP_MULTIMEDIA_MASK` (`1 << 10`); if the fb heap fails, allocation
retries the multimedia heap. ION flags are `ION_FLAG_CACHED |
ION_FLAG_CACHED_NEEDS_SYNC` when `(usage & SW_READ_MASK) == SW_READ_OFTEN`,
else 0; align 0. Every buffer except `GRALLOC_USAGE_PROTECTED` is mapped
read/write `MAP_SHARED` and gets map_flags `0x40000000`. Allocation failures
return `-1`; failure after sharing/mmap cleans up the fd/handle.

## 4. Handle state and memory operations

- `registerBuffer`: validates; warns if `pid == getpid()`; sets `pid`; locks
  module mutex; framebuffer returns `-EINVAL`; other non-ION flags return
  `-EINVAL`; ION imports the dma-buf (`ion_import`, failure logged and not
  fatal), sets `base = 0`, mmaps `size ? size : 1` shared read/write, records
  `base = p + offset`. Module lookup via `hw_get_module("gralloc")` returns
  `-ENOENT` if unavailable.
- `unregisterBuffer`: validates; warns if `map_flags` has bits outside
  `0xc0000000`; framebuffer returns 0; `pid != getpid()` logs and returns 0
  without changes; otherwise `munmap(base, size)`, `ion_free`, clears `base`,
  `map_flags` and `lock_usage`. It does not close the fd or clear
  `ion_handle`.
- `lock`: validates; secure returns `-EINVAL`; for UMP/ION stores
  `lock_usage = usage & 0xf0`; when `usage & 0xff` and `vaddr` non-NULL writes
  `*vaddr = base`; rectangle arguments are ignored. Unmapped buffers return 0
  with `*vaddr` unchanged (NULL if requested without SW bits).
- `unlock`: validates; secure returns `-EINVAL`; when UMP/ION,
  `lock_usage != 0` and `usage >= 0`, calls the cache sync; otherwise 0. The
  lock usage is never cleared, so a second unlock syncs again.
- Cache sync sends `ion_custom_ioctl(ION_CMD_SYSTEM, ION_SYS_CACHE_SYNC)` with
  `{handle, va=base, size, ION_CACHE_FLUSH_BY_RANGE_USE_VA}`; if `base == 0`
  it logs `abort to flush cache: ...` and sends no ioctl.
- `lock_ycbcr`: validates; stores lock usage; NULL `ycbcr` or `usage & 0xff
  == 0` returns `-EINVAL`; `y = usage < 0 ? NULL : base`, `ystride = stride`,
  `ysize = height * stride`, then:

  | format | chroma_step | cstride | cr | cb |
  |---|---|---|---|---|
  | NV21 | 2 | 2*align16(stride/2) | y+ysize | y+ysize+1 |
  | YV12 | 1 | align16(stride/2) | y+ysize | y+ysize+height*cstride/2 |
  | 0x32315669 | 1 | stride/2 | y+ysize+height*cstride/2 | y+ysize |
  | YUV420_888 | 1 | alignments from sf_info `videobuffer_status` bits 30-25/24-19/18-13; default align16(stride/2) when bit 31 clear | y+ysize+csize/2 | y+ysize |
  | other | - | - | - | `-EINVAL` |

  For YUV420_888 status bits 2..6 equal 8 swaps Cb and Cr. `csize` is
  `cstride * height`.
- `free`: validates; framebuffer path clears the module in-use bit and closes
  word 104; UMP logs a refusal; ION does in order `munmap(base,size)` if base is
  set, `close(fd)`, `ion_free(ion_handle)`, `memset(handle, 0, 152)`, then
  `free(handle)`. Failures are only logged.

## 5. Extra device

`open("extra")` allocates 104 bytes and installs only `common.close` (60),
`query` (88) and `perform` (92); the six deprecated slots 64..84 stay NULL.

`query(attribute, out)` returns `-EIO` (-5) for NULL handle or unknown
attributes, `-EINVAL` for a bad magic; attributes:

| attribute | answer |
|---|---|
| 1 GET_ION_FD | fd when heap_flags has ION bit, else -EIO |
| 2 GET_FB_MVA | 2 (NOT_SUPPORTED) |
| 3 GET_SECURE_HANDLE | secure_handle when secure bit set, else -EIO |
| 4,5 GET_ION_CLIENT/HANDLE | -EIO |
| 10..16 | width, height, stride, vstride, size_2, format, usage |
| 17,18 | words 144/148 |
| 100 GET_SF_INFO | sf_info from `ION_MM_GET_SF_BUF_INFO`; if word 0 is not `0xfee1900d`, answer a freshly initialised structure (`gralloc_extra_sf_init` + magic) |
| 101 GET_ION_DEBUG | `ION_MM_GET_DEBUG_INFO`: four value words and 16-byte name, -EIO on failure |
| 102 GET_SECURE_HANDLE_HWC | sf_info word 12 when non-zero, else -EIO |
| 103,104 | -EIO |
| 105 GET_ORIENTATION | bits 3..5 of status2 when non-zero, else 0; still 0 when the query fails |

`perform(attribute, in)` returns `-EIO` for NULL handle or unknown attribute;
attribute 100 requires `in[0] == 0xfee1900d` and sends
`ION_MM_SET_SF_BUF_INFO`; 101 sends `ION_MM_SET_DEBUG_INFO` and returns -7 on
failure; 102 requires an ION buffer (-EIO), reads sf_info (-7 on failure),
returns -6 if sf_info word 12 or handle secure_handle is non-zero, otherwise
-7 (no TEE); 103 returns 0; 104 requires an ION buffer (returns 1 otherwise),
reads sf_info (returns -7 on failure), and writes it back only when the merged
orientation bits would change status2 (bit layout is unknown, see §11); 105
and unknown attributes return -EIO.

`gralloc_extra_sf_info_t` is 64 bytes (magic, src_crop, dst_crop, status,
pool_id, sequence, secure_handle_hwc, timestamp, status2,
videobuffer_status). `sf_set_status`/`sf_set_status2` merge masked bits into
words at offsets 36 and 56; NULL returns `-EINVAL`. `sf_init` zeroes 64 bytes,
queries format 15, and for formats matching `YV12` (`fmt & ~0x20 == 0x11`),
`YV12 + 0x10` (0x23), `0x7f000001/2`, or `0x10c`, sets status mask
`0xe0000000` to `0x20000000`; it returns 0 even if the query fails.

`gralloc.c` also defines the extra device method offsets and 152-byte handle
layout with static assertions.

## 6. ION library and kernel ABI

The kernel side is `drivers/staging/android/uapi/ion.h`,
`drivers/staging/android/ion/compat_ion.c`,
`drivers/staging/android/ion/ion.c`, `mtk/ion_drv.h`, `mtk/mtk_ion.h`,
`mtk/ion_drv.c`, `mtk/ion_mm_heap.c`, `mtk/ion_fb_heap.c` and
`mtkfb.c:2765`. The exact 32-bit compat numbers and layouts are in
`platform/mt6735-k3.18/graphics_ion.h`: `ION_IOC_ALLOC = 0xc0144900`,
`ION_IOC_CUSTOM = 0xc0084906`, `ion_sys_data_t` = 24 bytes,
`ion_mm_data_t` = 72 bytes; `ION_IOC_FREE/MAP/SHARE/IMPORT/SYNC` keep the uapi
numbers. Heaps are ids 1 (contiguous), 10 (multimedia), 11 (framebuffer); the
carveout id 2 is skipped because its base is 0. Compat unknown ioctl numbers
return `-ENOTTY`; unknown system/multimedia sub-commands return `-EFAULT`.

`libion_mtk` behavior:

- one process-wide legacy probe, **only where the platform's stock libion.so
  has one** (`ION_CLIENT_PROBES_LEGACY_ABI` in the platform `graphics_ion.h`):
  the first of `ion_alloc`, `ion_share`, `ion_import`, `ion_map`, `ion_sync_fd`
  sends `ION_IOC_FREE(handle 0)`; `-ENOTTY` marks legacy and makes `ion_alloc`
  return `-EINVAL`; otherwise the cached value is 2 and `ion_is_legacy()`
  returns 1 (modern) or 0 (legacy). The 3.18 platform's stock libion.so probes
  and exports `ion_is_legacy`/`ion_query_*`; the 4.9 (M5c) platform's stock
  libion.so exports neither and never sends the probe ioctl, so the
  replacement compiles the machinery out there and `ion_is_legacy()` answers
  1 (modern) from the kernel ABI the platform header declares.
- `ion_open` opens `/dev/ion` (`ION_DEVICE_PATH`) read-only with `O_CLOEXEC`,
  returning `-errno`; `ion_close` returns `-EBADF` for a negative fd.
- `ion_alloc` uses the passed heap mask/flags; `ion_alloc_mm` uses
  `1 << 10`; `ion_alloc_syscontig` uses `1 << 1`.
- `ion_mmap(fd, addr, length, prot, flags, share_fd, offset)` takes seven
  arguments, address second, and maps `share_fd`; returns NULL on failure.
  `ion_munmap` wraps `munmap`.
- `ion_share_close(fd, share_fd)` calls `close(share_fd)` and returns its
  result (`-1` on a bad fd, not `-EBADF`).
- `ion_custom_ioctl` wraps `ION_IOC_CUSTOM`; `mt_ion_open(name)` opens the
  device and sends `ION_SYS_SET_CLIENT_NAME` with the name truncated to 15
  bytes; naming failure is not fatal.
- `ion_cache_sync_flush_all` sends `ION_SYS_DMA_OP` with
  `ION_DMA_CACHE_FLUSH_ALL`; `ion_dma_map_area`/`unmap_area` send
  `ION_SYS_DMA_OP` with map/unmap types; the `*_va` helpers take four
  arguments with the ion descriptor first and send `va`, `size`, type and
  direction.

`ion_alloc`/`ion_import`/`ion_share`/`ion_map`/`ion_sync_fd` wrap the plain
dma-buf client ABI described above. `ion_map` maps the returned fd and closes
it; `ion_import` imports a descriptor to a handle; `ion_sync_fd` sends
`ION_IOC_SYNC`. Errors are `-errno`.

## 7. libgralloc_extra forwarder

`get_device()` obtains the singleton through `hw_get_module("gralloc")` and
`module->methods->open(module, "extra", ...)`. The C++ `GraphicBufferExtra`
object stores the device pointer at offset 0; `query`/`perform` call device
slots 88/92, deprecated accessors use slots 64..84. The C entry points forward
directly. When no extra device can be obtained, `query`/`perform` return `-2`,
the six deprecated entry points return `-1`, and `sf_init` returns 0 while
leaving the structure zeroed. `sf_set_status`, `sf_set_status2`, `sf_init` are
described in §5. The C++ methods are exported under Itanium-mangled names with
asm labels; `Singleton` statics `sLock`/`sInstance` are exported with the same
layout the stock library uses.

## 8. memtrack HAL

`mtk_memtrack_get_memory(module, pid, type, records, num_records)` forwards:

- `MEMTRACK_TYPE_GL` (1) to `gl_memtrack_get_memory`: `*num_records = 2`,
  clamp input to 2, return 0 without reading when input is 0. Opens the
  `memtrack_gpu_memory` path (default `MTK_MALI_GPU_MEMORY_PATH`
  `/sys/kernel/debug/mali0/gpu_memory`, mode `"r"`), `-errno` on open failure.
  Copies template records `{0, 0x122}` and `{0, 0x124}`; scans lines with
  `sscanf("  %*s %u %u")` only when the line starts with two spaces, stops at
  the first line whose third field equals `pid` (raw bit compare), sets
  record 1 size to `pages << 12` (32-bit wrap) when two records were requested.
- `MEMTRACK_TYPE_GRAPHICS` (2) to `graphic_memtrack_get_memory`: input 0 sets
  `*num_records = 1` and returns 0. Walks the `memtrack_ion_clients_dir`
  directory (default `MTK_ION_CLIENTS_DIR` `/sys/kernel/debug/ion/clients/`;
  `travel_dir`, ignored failure), records entries whose text before the first
  `-`, parsed by `atoi`, equals a non-zero pid. For each matching entry opens
  the file; open failure logs and returns `-errno`. Per line
  `sscanf("%s %d %8zu %d\n")` must yield 4 fields and token exactly
  `ion_mm_heap`; adds `size / handle_count` (zero divisor adds 0) and logs at
  INFO. Returns `{total, 0x14c}`, `*num_records = 1`. An open error logs the
  `memtrack_ion_clients_log_path` prefix (default
  `MTK_ION_CLIENTS_LOG_PATH` `/sys/kernel/debug/ion/clients`).
- any other type returns `-EINVAL` without touching outputs.

The stock kernel prints the ION heap name with precision 0 (`%16.s`), so the
`ion_mm_heap` token never matches and graphics memory is 0 on this kernel; the
tests cover both the blank-name kernel and a `%16s` kernel (`named` scenario)
and missing files (`missing`), plus a run with no `graphics.conf` at all.
Paths, format strings and their platform defaults are in
`platform/mt6735-k3.18/graphics_memtrack.h`; the keys and their defaults are in
`CONFIG.md`.  The reference phone's `graphics.conf` overrides only
`memtrack_ion_clients_dir` to `/d/ion/clients/`, the older debugfs alias of the
platform default `/sys/kernel/debug/ion/clients/`; the no-config test compares
the answers and reports this documented path difference.

## 9. libged, libgpu_aux and libui_ext

### libged

The stock library is a client of the GED kernel driver
(`/proc/ged` from `ged_main.c:41,320`, one `GED_BRIDGE_PACKAGE` ioctl per call;
ABI in `platform/mt6735-k3.18/graphics_ged.h`). The replacement:

- `ged_bridge_open`: opens `GED_PROC_DEVICE_PATH` read-only, sets `FD_CLOEXEC`,
  returns -1 on failure; `ged_bridge_close(fd)` returns fd for negative values,
  else `close`.
- `ged_bridge_call(fd, func, in, in_size, out, out_size)`: negative fd or
  failed ioctl returns `GED_ERROR_FAIL` (1), else 0.
- `ged_create`: calloc 0x48 bytes, opens bridge (NULL on failure), reads
  `/proc/<pid>/cmdline` into its 64-byte name, `null_driver = 0`.
- `ged_destroy`/`ged_log_disconnect`: NULL returns 0, else close fd and free.
- `ged_query_info(ged, info, size, out)`: `ged == NULL`, `info > 0x11`,
  `out == NULL` gives 7; ioctl failure gives 1; else 0 and writes `*out` only
  when `size == 4`.
- `ged_log_connect(name)`: opens bridge, requests `LOG_BUF_GET` with a 64-byte
  name, returns `{fd, hLogBuf}` or NULL. `ged_log_print`/`ged_log_tpt_print`
  write text with attrs 0/0x200; NULL handle gives 7, ioctl or non-zero driver
  `eError` gives 1, else 0. `ged_log_reset` sends `LOG_BUF_RESET` with the same
  error mapping. `ged_log_tpt_print_ex` is exported but not present in the
  stock symbol list.
- `ged_swd_create(count, name)`: keeps up to 64 contexts; no worker thread.
  `ged_swd_push_fence(swd, mode, fence)`: NULL/fence<0 gives 7, `pushed >=
  count` gives 4, modes 0/1 increment and return 0, other modes return 0;
  `ged_swd_destroy` clears and returns 0.
- `ged_dvfs_probe(ged, pid)`: NULL gives 7, forwards `DVFS_PROBE`, driver
  error 1, else 0.
- `ged_dvfs_set_vsync_offset`, `ged_dvfs_um_return`, `ged_notify_sw_vsync`,
  `ged_boost_gpu_freq`, `ged_boost_host_event`, `ged_event_notify`,
  `ged_vsync_notify`, `ged_vsync_calibration` are no-ops returning 0.
- `ged_check_null_driver_enable` returns the context's `null_driver` flag;
  `ged_update_null_driver_enable` returns the same flag without reading the
  bytes properties.

### libgpu_aux

Only `libGLES_mali.so` imports the eight GpuAux entry points. Stock
`GpuAuxIsSupportFormat(buffer)` reads format at buffer+0x2c and answers 1 for
`(fmt & ~0x10) == 0x32315669`, `0x23`, `0x32315689`, `0x10f`, `0x7f000001/2/4/5`
and `0x14`, else 0 (NULL included). The replacement answers 0 for every format
(deliberate, see §10); context is 0x18 bytes `{queue, idx, src, aux, crop_w,
crop_h}` with fresh `idx = -1`, null buffers. `GpuAuxCreateContext` returns a
calloc'd context (NULL on allocation failure), `GpuAuxDestoryContext` frees and
returns 0, `GpuAuxPrepareBuffer` returns 0, `GpuAuxSetBufferCropSize` stores
`(w,h)` when both > 0 else `(0,0)` and returns 0,
`GpuAuxDoConversionIfNeed` returns 0, `GpuAuxGetCurrentIdx` returns idx (0 if
NULL), `GpuAuxGetCurrentAuxBuffer`/`SourceBuffer` return the pointer or NULL.
The tests compare every probe answer and kernel-call section against the
stock library (103 answers on mt6735, 109 on mt6757); the format table used
to check the stock binary is generated at test time by
`tools/graphics-aux-table.py` from the stock `libgpu_aux.so` (or the file
named by `MTKOSS_graphics_GPU_AUX_LIB` in `BoardConfig.mk`, which `Android.mk`
also reads at build time; see `CONFIG.md`).

On mt6757 (Pro 7s) the stock library is a newer generation and its export
set differs, declared in `platform/mt6757-k4.4/graphics_gpu_aux.h` (found by
ELF symbol, not by offset): no `GpuAuxSetBufferCropSize`, but
`GpuAuxIsUIPQFormat` and `GuiExtAuxIsUIPQFormat`. `GpuAuxIsUIPQFormat` is a
thunk at .text:0x23e0 to `GuiExtAuxIsUIPQFormat` at .text:0x2602: 1 when the
format word at buffer+0x2c is one of 1..4, 0 for NULL and everything else.
Its `GpuAuxIsSupportFormat` (.text:0x25a0) answers 1 for `0x14`, `0x23`,
`0x10f`, `0x32315669/79/89` and `0x7f000001/2/4/5/6/7` — the CT07 set plus
`0x7f000006/7` — else 0 (NULL included); the replacement still answers 0 for
every format (§10). Its `GpuAuxDoConversionIfNeed` (.text:0x24ec, tail call to
0x2884) is a real conversion path that imports `MTKGralloc::getBufferInfo`;
on the probe's synthetic context it answers -1 from userspace validation
without any syscall, where the CT07-era stock dereferences NULL and faults.
The replacement returns 0 on both platforms: no conversion is offered, so
the entry point is unreachable behind `GpuAuxIsSupportFormat` = 0.

### libui_ext

Only `hwcomposer.<platform>.so` imports four symbols: the
`GraphicBufferUtil` constructor, `dump(native_handle const* const&, char const*,
char const*)`, and the `Singleton<GraphicBufferUtil>` `sLock` and `sInstance`
statics. The replacement exports those and the other dump/drawLine entry points
as no-ops returning 0, and implements `getBitsPerPixel(int)` exactly as the
stock: 3 -> 24; 4 and 0x10c -> 16; 0x32315659, 0x32315669, 0x32315679,
0x7f000001, 0x7f000002 -> 12; every other value (including 0 and negative) logs
in the stock and answers 32, which the replacement answers 32 for as well.

## 10. Deliberate differences

Each difference is intentional; the differential tests assert or document it.

1. **gralloc NULL handle returns -EINVAL.** The stock logs then dereferences
   NULL while formatting the log and dies with SIGSEGV. Reason: crashing a
   caller on a bad pointer is worse than an error; no caller in the tree passes
   NULL. (`tests/run.sh` gralloc `errors` runs those calls in children and
   asserts `child status=0xb` for stock versus a return code for replacement;
   the filter drops those two lines.)
2. **gralloc extra query/perform NULL pointers return -EIO.** The stock checks a
   NULL handle but not a NULL output/input pointer (it would fault); the
   replacement refuses both with the stock's unknown-attribute code. Reason:
   safety; callers already expect -5 for invalid attributes.
3. **libion_mtk `mt_ion_open(NULL)` returns a descriptor.** The stock passes
   NULL to `strncpy` and dies; the replacement returns the opened fd without a
   name. Reason: safety; the caller that passes NULL has no usable name anyway.
   (`tests/run.sh` ION part C asserts the difference.)
4. **libion_mtk `*_va` helpers send the caller's size.** The stock never writes
   the size word of `ion_sys_data_t`, leaking stack contents to the kernel.
   The replacement sends the caller's `size` argument. Reason: data integrity;
   the size is not observable in the stock, and the tests compare only the
   fields the kernel reads.
5. **memtrack bounds checks.** The stock overflows its 64 KB directory buffer
   after 256 entries, its 260-slot stack array after 151 matching clients, and
   writes through a NULL `records` pointer when `*num_records != 0`. The
   replacement bounds/guards all three. Reason: safety; normal kernels have far
   fewer entries.
6. **gpu_aux reports no supported format.** The stock answers 1 for `0x14`,
   `0x23`, `0x10f`, `0x7f000001/2/4/5`, `0x32315669/89/79` (mt6757 adds
   `0x7f000006/7`) and would convert those frames with the closed DpBlitStream
   path. The replacement answers 0 so Mali stays on its normal conversion
   path; answering 1 without a prepared aux buffer makes Mali drop the frame.
   `GpuAuxSetBufferCropSize` returns 0 instead of the stock's
   `__android_log_print` leftover, which no caller reads (mt6757 stock has no
   such export at all). On mt6757 the stock `GpuAuxDoConversionIfNeed`
   answers -1 on the probe's synthetic context (its real conversion path
   rejects it) where the mt6735 stock faults; the replacement returns 0 on
   both — the entry point is unreachable behind `GpuAuxIsSupportFormat` = 0.
7. **libged runs no DVFS policy or fence worker.** The stock computes target
   GPU frequencies, writes `/d/ged/hal/vsync_offset_level`, and runs a fence
   thread that waits on pushed fences; the replacement keeps the bridge client,
   query/log/error codes and queue bookkeeping but does not reproduce the policy
   or thread. Reason: keep vendor thermal/power tuning out of the rewrite; the
   kernel devfreq governor stays in charge. `ged_update_null_driver_enable`
   does not read the `ged.nulldriver.*` properties (none set on the reference
   phone). The tests exclude only the worker's extra log buffer.
8. **libui_ext is a debug stub.** Dumps and line drawing do nothing; only
   `getBitsPerPixel` carries a value and matches the stock. Reason: the dumps
   only reach a debug log and no caller reads them.
9. **ION/gralloc log messages are not reproduced except where tested.** The
   stock libraries log failed ioctls on logcat; the replacement emits no such
   log lines. Reason: log text is not an answer to a caller; the tests filter
   those log lines only where they compare raw logs.
10. **`ion_cache_sync_flush_all` sends the kernel's own `ION_DMA_CACHE_FLUSH_ALL`
    value.** On the 4.9 (M5c) platform the stock blob sends `dma_type=4` — the
    CACHE_FLUSH_ALL value of the 2016 userspace header it was built against —
    while the 4.9 kernel enum places CACHE_FLUSH_ALL at 6 and reads
    `dma_type=4` as FLUSH_BY_RANGE (mtk/ion_drv.h:88-95), flushing the range
    of whatever handle word the blob left on its stack. The replacement sends
    6, the value of the kernel it runs against, so the flush it promises
    actually happens. Reason: the stock call is a vintage bug on this kernel,
    not a behaviour to reproduce; on 3.18 both sides send 4 and agree.
    `tests/run.sh` checks each side against its platform header value
    (`ION_DMA_CACHE_FLUSH_ALL` / `ION_DMA_CACHE_FLUSH_ALL_STOCK`) and
    normalizes only those lines.
11. **`lock_ycbcr` without CPU usage bits returns the layout.** The stock
   returns `-EINVAL`. The replacement answers with the planes as offsets from
   NULL and does not touch the lock usage. Reason: Mesa imports every YUV
   buffer with this call, so with the stock behaviour no camera preview reaches
   the screen. (`tests/run.sh` gralloc `layout` asserts both answers.)

## 11. Known differences and open questions

- **`perform(104)` orientation write:** the stock merges an input orientation
  into bits 3..5 of `status2` and writes the sf_info back only when it changes.
  The bit layout is not available in the public headers; the replacement
  reproduces the ION check, read, error codes and no-write-when-unchanged
  behaviour but does not set the bits. A caller passing a new orientation gets
  the right answer but no write.
- **Secure/TEE path:** `GRALLOC_USAGE_SECURE`, `gralloc_alloc_sec_buf` and the
  `perform(102)` TEE allocation are only read, never compared; there is no
  `libsec_mem.so`/TEE in the test environment. The replacement reproduces all
  reachable checks (-EIO/-7/-6) and fails -7 at the TEE call like the stock does
  without a TEE.
- **Framebuffer path:** the stock `framebuffer_device_open` and `/dev/fb*`
  path are unreachable (`open("fb0")` is rejected and nothing imports it); the
  replacement omits it. The framebuffer carveout size and `totalram_pages` of a
  real phone are not known; the emulator uses a configured board model.
- **480x480 YV12 exhaustion:** the stock module asks ION for a zero-length
  buffer on the third identical request in one process and returns a handle of
  format 1/size 64; the replacement allocates normally. The stock trigger is
  internal bookkeeping and not reachable from outside.
- **C++ half of libgralloc_extra:** the `GraphicBufferExtra` class path needs a
  second `hw_get_module` lookup and is not exercised by a differential test; the
  C API and extra-device surface are.
- **`libui_ext` other exports:** the stock exports additional C++ symbols
  (`GraphicBufferExtra`, `GraphicBufferMapper`, `String8`, PNG helpers) that
  belong to other ABI surfaces; only the four hwcomposer-imported symbols and
  the dump/drawLine/getBitsPerPixel entry points are provided here.
- **`GED` flags/return values:** `ged_swd_destroy` on a live handle and
  `ged_destroy`/`log_disconnect` return `free()`'s leftover in the stock; the
  latter are skipped in comparison, the former is not called live because the
  stock worker hangs under qemu. `libged` has no DVFS policy, so GPU frequency
  and fence timing on hardware are not reproduced.

## 12. Tests

`tests/run.sh <outdir>` is the single entry point. It builds every module and
test driver into `<outdir>` against a test configuration directory
(`-DMTKOSS_CONFIG_DIR=...`), installs
`devices/${MTKOSS_DEVICE}/graphics/*.conf` there, and runs:

1. `ion_probe contract` (and `contract-fb` with two framebuffer sizes): asserts
   the emulated `/dev/ion` answers (ioctl numbers, sizes, alloc/free/share/
   import/map rules, errors) against the kernel lines listed in the probe; then
   drives all exported `libion_mtk` functions for stock and replacement and
   diffs outputs and ioctl logs, plus the documented NULL-name difference.
2. gralloc: the full 22x13x11-format allocation sweep and attribute matrix with
   `EMU_GRALLOC` unanswered (documented class 1 filtered), the `round4`
   selection with `EMU_GRALLOC` answered (all attributes and ioctls compared),
   and the stateful `xproc`, `cache`, `errors` and `free` scenarios.
3. `ged_probe` for `libged` and `libgpu_aux`, with the GED emulator and the
   stock-derived aux table generated by `tools/graphics-aux-table.py`.
4. memtrack: export check plus three debugfs scenarios (`kernel`, `named`,
   `missing`) on 10 pids x 7 types x 4 buffer sizes, then the same scenarios
   (or the answers for two of them) with no `graphics.conf` installed to show
   the platform defaults and the documented `/sys/kernel/debug/ion/clients/`
   versus `/d/ion/clients/` path alias.
5. ui_ext: `getBitsPerPixel` over the format matrix.

Exit status is non-zero on any difference; all output is written under the
requested output directory and none is committed.
