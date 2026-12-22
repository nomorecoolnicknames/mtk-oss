# M5c (kernel 4.9) — 32-bit userspace compat ion struct sizes: findings & evidence

> **Resolution (round 2):** the design question this document left open —
> userspace layout vs the kernel compat mis-reads — was decided in favour of
> the **userspace layout**: `platform/mt6735-k4.9/graphics_ion.h` now declares
> the blob view (sizes below), the kernel compat view lives in its comments,
> and the emulator parses the blobs' buffers with it. The full differential
> suite passes against the M5c stock with that choice; see `README.md`
> ("M5c state"), `AUDIT.md` and `SPEC.md` §10. The flush-all enum mismatch
> (`CACHE_FLUSH_ALL` 4 in the blob vs 6 in the 4.9 kernel) is handled as a
> documented deliberate difference, not by matching the blob.

Read-only diagnosis for mtk-oss (branch k49). Purpose: make the `_Static_assert`s in
`components/graphics/tests/emu.c:26-30` platform-driven. No files were edited, nothing
committed, no test suites run, no network used.

- Repo: this repository (platform headers `platform/mt6735-k3.18/graphics_ion.h`,
  `platform/mt6735-k4.9/graphics_ion.h`)
- M5c kernel 4.9.188 tree: the M5c kernel 4.9 tree
  (a peer-modified working tree, ReMeizu commits; every claim below verified against
  current file content, peer changes called out)
- M5c stock 32-bit blobs: the M5c stock sysroot `system/lib/`
  (Thumb-2, stripped; disassembled with objdump `-M force-thumb`)
- CT07 (k3.18) references: the CT07 sysroot and the CT07 kernel tree

---

## 1. The five struct sizes as the M5c 32-bit userspace sees them

| # | struct | size | primary evidence |
|---|--------|------|------------------|
| 1 | `struct ion_allocation_data` | **20** | decoded ioctl number from blob + kernel headers |
| 2 | `struct ion_sys_data` (= `ion_sys_data_t`) | **92** | blob stack-canary positions (8 functions) + stock userspace header |
| 3 | `struct ion_mm_data` (= `ion_mm_data_t`) | **72** | blob stack-canary positions (3 functions) + stock userspace header + peer-fixed kernel BUILD_BUG_ON |
| 4 | `struct ion_mm_sf_buf_info` | **68** | blob copy loops + stock userspace header + kernel compat (all agree) |
| 5 | `struct ion_mm_buf_debug_info` | **36** | stock userspace header (`dbg_name[16]`) + blob corroboration of name length |

### 1.1 `ion_allocation_data` = 20

- Blob (decoded ioctl number): `libion.so!ion_alloc` @0xa04 `movw r1,#0x4900` +
  @0xa0a `movt r1,#0xc014` → ioctl constant **0xC0144900** = `_IOC(dir=3, size=0x14=20,
  type='I'=0x49, nr=0)` = `ION_IOC_ALLOC` with `_IOC_SIZE` = 20. Same constant in
  `ion_alloc_fd` @0xc1c/0xc20. Stack layout in `ion_alloc`: 5 words stored at
  `sp+0..16` (`stmia.w sp,{r1,r2,r3,r5}` @0x9f8, `str r1,[sp,#16]` @0xa00), stack
  canary at `[sp,#20]` (frame `sub sp,#24` @0x9e6) — canary immediately after a
  20-byte struct.
- Other generic ioctls decoded from `libion.so` (all confirm the uapi layouts):
  `ion_free` 0xC0044901 (size 4 = `ion_handle_data`), `ion_map` 0xC0084902,
  `ion_share` 0xC0084904, `ion_import` 0xC0084905, `ion_sync_fd` 0xC0084907
  (all size 8 = `ion_fd_data`); `libion_mtk.so!ion_custom_ioctl` @0xbea loads literal
  **0xC0084906** (file offset 0xc20) = `ION_IOC_CUSTOM`, size 8 = `ion_custom_data{cmd,arg}`
  (built at `sp+8..16` in `ion_custom_ioctl` @0xbe4-0xbe6).
- Kernel: `drivers/staging/android/uapi/ion.h:87-93` (`ion_allocation_data`, 5 fields),
  `:105` (`ion_fd_data`), `:114` (`ion_handle_data`), `:126` (`ion_custom_data`), `:161`
  (`ION_IOC_MAGIC 'I'`), `:169-225` (ioctl numbers); compat mirrors at
  `drivers/staging/android/ion/compat_ion.c:27-42`.

### 1.2 `ion_sys_data` = 92  (4 = sys_cmd + 88 = largest union member `ion_sys_record_t`)

Blob evidence — the ARM stack canary is placed immediately above the largest local, so
"canary offset − struct offset = 92" in eight independent functions:

| blob / function | frame | canary | struct at | check |
|---|---|---|---|---|
| `libion_mtk.so!mt_ion_open` | `sub sp,#100` @0xc2a | `[sp,#92]` @0xc36 | sp+0 | 0+92=92 |
| `libion_mtk.so!ion_cache_sync_flush_all` | `sub sp,#96` @0xc96 | `[sp,#92]` @0xcac | sp+0 | 92 |
| `libion_mtk.so!ion_dma_map_area` | `sub sp,#96` @0xcd2 | `[sp,#92]` @0xce6 | sp+0 | 92 |
| `libion_mtk.so!ion_dma_unmap_area` | `sub sp,#96` @0xd12 | `[sp,#92]` @0xd28 | sp+0 | 92 |
| `libion_mtk.so!ion_dma_map_area_va` | `sub sp,#96` @0xd52 | `[sp,#92]` @0xd66 | sp+0 | 92 |
| `libcamdrv.so!IMemDrvImp::doIonCacheFlush` | `sub sp,#124` @0xb4aa | `[sp,#116]` @0xb4b8 | sp+24 | 24+92=116 |
| `libvcodec_utility.so!eVideoInvalidateCache` / `eVideoFlushCache` | frame 108 | `[sp,#100]` @0x4eec/0x4f78 | sp+8 | 8+92=100 |
| `gralloc.mt6737m.so!gralloc_backend_sync` | `sub sp,#116` @0x3d14 | `[sp,#108]` @0x3d28 | sp+16 | 16+92=108 |

Field-layout confirmation from the same blobs (all stores relative to the struct base
passed as `ion_custom_ioctl` arg):
- `mt_ion_open` @0xc4a-0xc62: `[sp]=4` (sys_cmd = `ION_SYS_SET_CLIENT_NAME`), then
  `strncpy(sp+4, name, 15)` @0xc50-0xc58 → union at offset 4, `client_name_param.name`
  is **16 bytes** (`ION_MM_DBG_NAME_LEN 16` in userspace); cmd r1=0 (`ION_CMD_SYSTEM`).
- `gralloc_backend_sync` @0x3d62-0x3d7c: sys_cmd=0 @struct+0, handle @+4, va @+8,
  size @+12, sync_type=5 @+16 → `cache_sync_param{handle,va,size,sync_type}` at
  union offsets 0/4/8/12.
- `libcamdrv.so!doIonCacheFlush` @0xb4f0-0xb4fe: sys_cmd=0, handle, sync_type=2 at
  struct+16; `cacheSyncbyRange` @0xb6b0-0xb6f8 same shape, cmd r1=0.
- `libvcodec_utility.so!eVideoInvalidateCache` @0x4ed8-0x4ee8 / `eVideoFlushCache`
  @0x4f64-0x4f74: sync_type 7 (`ION_CACHE_INVALID_ALL`) / 8 (`ION_CACHE_FLUSH_ALL`)
  stored at struct+16.
- `libion_mtk.so!ion_dma_map_area` @0xcd6-0xcea / `ion_dma_unmap_area` @0xd16-0xd2c /
  `ion_dma_map_area_va` @0xd56-0xd6a: sys_cmd=5 (`ION_SYS_DMA_OP`) @+0, handle @+4,
  dma_type 0/1/2 @+16, dma_dir @+20 → `dma_param` = 5 words at union offset 0.

Stock userspace header (see §4 for provenance): `ion_sys_data` union contains
`ion_sys_record_t` = 6×u32 + `backtrace[10]` + `backtrace_num` + 4 pointers + `fd`
= **88 bytes** in 32-bit (header lines 125-139), largest union member → 4+88 = **92**.

### 1.3 `ion_mm_data` = 72  (4 = mm_cmd + 68 = largest union member `ion_mm_sf_buf_info`; union at offset 4)

Blob evidence — canary exactly at struct end in three functions:

| blob / function | frame | canary | struct at | check |
|---|---|---|---|---|
| `gralloc.mt6737m.so!gralloc_mtk_private_get_ion_sf_info` | `sub sp,#88` @0x4884 | `[sp,#84]` @0x4894 | sp+12 | 12+72=84 |
| `gralloc.mt6737m.so!gralloc_mtk_private_set_ion_sf_info` | `sub sp,#100` @0x4be2 | `[sp,#92]` @0x4bec | sp+20 | 20+72=92 |
| `libMtkOmxVenc.so!OmxIonMVAMap::configIonBuffer` | `sub sp,#84` @0x8dba | `[sp,#76]` @0x8dcc | sp+4 | 4+72=76 |

Field-layout confirmation:
- `get_ion_sf_info` @0x48ba-0x48ca: mm_cmd=4 (`ION_MM_GET_SF_BUF_INFO`) @struct+0,
  handle @struct+4, arg = struct base, cmd r1=1 (`ION_CMD_MULTIMEDIA`); after the call
  `info[0]` is checked at struct+8 and 16 words (64 bytes) are copied out from
  struct+8 (loop @0x4908-0x4912, bound `r7+60`).
- `set_ion_sf_info` @0x4c38-0x4c60: mm_cmd=3 (`ION_MM_SET_SF_BUF_INFO`) @struct+0,
  handle @struct+4, `info[16]` written at struct+8..struct+72 (loop @0x4c4c-0x4c56).
- `configIonBuffer` @0x8dc6-0x8de6: mm_cmd=0 (`ION_MM_CONFIG_BUFFER`) @struct+0,
  handle @+4, module_id = `eVideoGetM4UModuleID()` @+8, security @+12, coherent @+16,
  cmd r1=1 — i.e. the 4-field, 16-byte `config_buffer_param`; nothing stored at
  struct offsets 20/24. `libcamdrv.so!mapPhyAddr` @0xc248 checks the return against
  0x10000 (`ION_ERROR_CONFIG_LOCKED`).
- Kernel agreement (peer-fixed tree): `BUILD_BUG_ON(sizeof(struct compat_ion_mm_data)
  != 72)` and `offsetof(..., config_buffer_param/sf_buf_info_param) != 4` at
  `compat_ion.c:519-523`, re-asserted in `compat_ion_ioctl` at `compat_ion.c:946-947`.

### 1.4 `ion_mm_sf_buf_info` = 68

- Blob: `gralloc!set/get_ion_sf_info` copy exactly 16 words between param offset 4 and
  the caller's `gralloc_extra_ion_sf_info_t` (loops bounded at +60, i.e. 16×4 bytes),
  handle at param offset 0 → 4 + 64 = 68. mm_cmd values 3 (SET) / 4 (GET) stored at
  `ion_mm_data` offset 0.
- Stock userspace header lines 176-182 (`handle` + `info[ION_MM_SF_BUF_INFO_LEN=16]`).
- Kernel compat `compat_ion.c:125-131` — identical layout. All three sources agree.

### 1.5 `ion_mm_buf_debug_info` = 36

- Stock userspace header lines 164-174: `handle` + `dbg_name[ION_MM_DBG_NAME_LEN]` +
  `value1..4`, with `ION_MM_DBG_NAME_LEN 16` at line 114 → 4+16+16 = **36**.
- Blob corroboration of the name length: `libion_mtk.so!mt_ion_open` copies the client
  name with `strncpy(dst=struct+4, src, 15)` @0xc50-0xc58 (15 + NUL = 16);
  `client_name_param` uses the same `ION_MM_DBG_NAME_LEN` macro.
- No direct blob layout proof for this struct: a census of **all** `ion_custom_ioctl`
  call sites in the seven blobs that import it (`libvcodec_utility.so`,
  `libdpframework.so`, `libcamdrv.so`, `libMtkOmxVenc.so`, `libcamdrv_FrmB.so`,
  `libMtkOmxVdecEx.so`, `hw/gralloc.mt6737m.so`) shows only SYS CACHE_SYNC(0) /
  GET_PHYS(1) / SET_CLIENT_NAME(4) / DMA_OP(5) and MM CONFIG_BUFFER(0) /
  SET_SF_BUF_INFO(3) / GET_SF_BUF_INFO(4). No blob issues SET/GET_DEBUG_INFO (mm_cmd
  1/2), CONFIG_BUFFER_EXT (5), pool, or iova commands, and none uses sys_cmd 3.
  (`libbwc.so` and `libm4u.so` issue no ion ioctls at all.)

---

## 2. Kernel compat layer vs 32-bit userspace header — disagreements on the M5c

Kernel citations are to the M5c kernel tree (current content).
"Stock header" = the 2016 MTK 32-bit userspace header, see §4.

1. **`ION_MM_DBG_NAME_LEN`: kernel 48 vs userspace 16.**
   - Kernel: `drivers/staging/android/ion/mtk/ion_drv.h:124` (`#define
     ION_MM_DBG_NAME_LEN 48`; present already in the original vendor import, commit
     `3aff4df04` — not a peer change). Userspace: stock header line 114 (`16`),
     corroborated by blob `strncpy` length 15.
   - Consequence A: `compat_ion_sys_data` = **52** (`compat_ion.c:74-91`; largest
     member `client_name_param` = `char name[48]`; the compat union has **no**
     `record_param`) vs userspace **92**. Memory-safe direction (the compat layer
     copies field-by-field into `compat_alloc_user_space` buffers,
     `compat_ion.c:843-881`, never validating the userspace buffer size), but
     `ION_SYS_SET_CLIENT_NAME` reads 48 bytes from userspace offset 4 where the blob
     wrote 16 (`compat_get_ion_sys_data` → `compat_get_ion_sys_client_name`,
     `compat_ion.c:794-799`; native copy at `ion_drv.c:502-504`) → 32 garbage tail
     bytes land in `client->dbg_name`. `mt_ion_open` (called by gralloc at startup)
     is the affected caller.
   - Consequence B: `compat_ion_mm_buf_debug_info` = **68** (`compat_ion.c:105-115`,
     `dbg_name[48]`, value1..4 at param offsets 52/56/60/64) vs userspace **36**
     (values at param offsets 20/24/28/32). SET/GET_DEBUG_INFO would read/write the
     wrong slots — a real break, currently latent (no stock blob sends mm_cmd 1/2).
2. **`config_buffer_param` width**: kernel compat has 6 fields = 24 bytes, adding
   `reserve_iova_start/end` at param offsets 16/20 (`compat_ion.c:93-103`; native
   `mtk/ion_drv.h:163-173`) vs userspace 4 fields = 16 bytes (stock header lines
   153-161; every blob CONFIG_BUFFER site — `libcamdrv.so!mapPhyAddr` @0xc22e-0xc23e,
   `libMtkOmxVenc.so!configIonBuffer` @0x8dc6-0x8de6, `libdpframework.so!
   DpIonHandler::mapHWAddress` @0x2c3d0-0x2c3da, `libvcodec_utility.so!
   eVideoMemAlloc` @0x50a2-0x50b8 — stores only struct offsets 4/8/12/16).
   Benign for `ION_MM_CONFIG_BUFFER` (kernel reads only handle/module_id/security/
   coherent, `ion_mm_heap.c:1252-1267`); `ION_MM_CONFIG_BUFFER_EXT` (mm_cmd 5) would
   read uninitialized userspace stack (`ion_mm_heap.c:1258-1261, 1283-1286,
   1305-1308`) — but cmd 5 does not exist in the stock userspace enum (header lines
   30-36) and no blob sends it.
3. **sys_cmd 3 (`ION_SYS_SET_HANDLE_BACKTRACE`)**: the userspace header carries
   `record_param` for it (lines 125-139, 148); the kernel compat struct has no
   `record_param` member and no copy case (`compat_ion.c:82-91, 759-807`), and
   `ion_sys_ioctl`'s switch has no case 3 → default `-EFAULT` ("Invalid command",
   `ion_drv.c:508-512`). No blob uses sys_cmd 3.
4. **Enum value break (not a size)**: blobs send `dma_type=4` meaning
   `ION_DMA_CACHE_FLUSH_ALL` per the 3.18-era enum (`libion_mtk.so!
   ion_cache_sync_flush_all` stores sys_cmd=5/`ION_SYS_DMA_OP` at `[sp]` and 4 at
   `[sp,#16]` @0xc9a-0xca6; CT07 k3.18 header `ion_drv.h:59-65` has the 5-value enum
   with `CACHE_FLUSH_ALL=4`). The 4.9 kernel enum inserts `ION_DMA_FLUSH_BY_RANGE=4`
   and `ION_DMA_FLUSH_BY_RANGE_USE_VA=5`, making `CACHE_FLUSH_ALL=6`
   (`mtk/ion_drv.h:88-96`) — on the 4.9 kernel this call is reinterpreted as
   FLUSH_BY_RANGE with the blob's uninitialized va/size.
5. **Peer modification changes the layout vs the original vendor kernel** (must be
   kept in mind when citing the kernel as evidence):
   - Original vendor import (git `3aff4df04` "Initial commit", already 4.9.188):
     `compat_ion_mm_get_iova_param` **without** `__packed`, and `compat_ion_mm_data`'s
     union **without** `sf_buf_info_param` (members: config_buffer_param,
     buf_debug_info_param, pool_info_param, get_phys_param), no BUILD_BUG_ONs, no
     sf_buf copy functions. Because `compat_u64 phy_addr` is 8-aligned on arm64, the
     whole union required 8-byte alignment → `compat_ion_mm_data` was **80 bytes with
     the union at offset 8**, vs userspace 72/@4 — every `ION_MM_*` field read one
     slot late (the camera-lane "can't get handle by id:20" / "port=0" failures
     described in the peer comment). The original compat also had no way to service
     SET/GET_SF_BUF_INFO.
   - Current tree (peer, committed): `__packed` on `compat_ion_mm_get_iova_param`
     (`compat_ion.c:158-170`, comment block `:133-157`), `sf_buf_info_param` added to
     the union (`:172-181`) plus `compat_get/put_ion_mm_sf_buf_info`, and
     `BUILD_BUG_ON(sizeof == 72)` / `offsetof == 4` gates (`:519-523`, `:946-947`).
     After the fix the kernel compat `ion_mm_data` **agrees** with the userspace on
     total size (72) and union offset (4); the member-level disagreements in items
     1-2 above remain.

---

## 3. Proposed `_Static_assert`s (platform-driven)

Design: move the asserts out of `emu.c:26-30` into each platform's
`graphics_ion.h`, pinning the **32-bit userspace (blob) layout** — that is the ABI
`emu.c` must parse, since it intercepts the stock blobs' ioctl buffers. Note
`emu.c` reads `p->buf_debug_info_param.dbg_name` with `sizeof(...)`
(`emu.c:626, 646, 652-654`) and `client_name_param.name` into a 16-byte buffer
(`emu.c:547-550`), so the declared `dbg_name` length changes emulator behavior and
must be 16.

Prerequisite for the k4.9 header: `platform/mt6735-k4.9/graphics_ion.h` currently
declares the **kernel-compat view** (`ION_MM_DBG_NAME_LEN 48`, no `record_param`,
6-field `config_buffer_param`, plus `pool_info_param`/`get_phys_param` with a
`uint64_t` in the `ion_mm_data` union). Compiled for 32-bit that yields
`ion_sys_data`=52, `ion_mm_data`=**80** (uint64_t forces 8-byte union alignment —
the pre-fix vendor-kernel layout), `ion_mm_buf_debug_info`=68 — which is why
`emu.c:26-29` fail today. The header must instead declare the userspace layout:
`ION_MM_DBG_NAME_LEN 16` for the userspace-facing structs, `ion_sys_record_t`
(88 bytes) in the `ion_sys_data` union, 4-field `config_buffer_param`, and no
pool/get_iova members in the userspace `ion_mm_data` union (the kernel-only view can
stay as comments with the `compat_ion.c` citations).

```c
/* platform/mt6735-k4.9/graphics_ion.h — after correcting the declarations above */
_Static_assert(sizeof(struct ion_sys_data) == 92,
               "k4.9 32-bit ion_sys_data: sys_cmd + 88-byte record_param union member");
_Static_assert(sizeof(struct ion_mm_data) == 72,
               "k4.9 32-bit ion_mm_data: mm_cmd + 68-byte sf_buf_info, union at offset 4");
_Static_assert(sizeof(struct ion_mm_sf_buf_info) == 68,
               "sf buf info is 68 bytes");
_Static_assert(sizeof(struct ion_mm_buf_debug_info) == 36,
               "debug info is 36 bytes (dbg_name[16])");
_Static_assert(sizeof(struct ion_allocation_data) == 20,
               "allocation data is 20 bytes");
```

```c
/* platform/mt6735-k3.18/graphics_ion.h — unchanged values */
_Static_assert(sizeof(struct ion_sys_data) == 24, "compat ion_sys_data is 24 bytes");
_Static_assert(sizeof(struct ion_mm_data) == 72, "compat ion_mm_data is 72 bytes");
_Static_assert(sizeof(struct ion_mm_sf_buf_info) == 68, "sf buf info is 68 bytes");
_Static_assert(sizeof(struct ion_mm_buf_debug_info) == 36, "debug info is 36 bytes");
_Static_assert(sizeof(struct ion_allocation_data) == 20, "allocation data is 20 bytes");
```

And delete `emu.c:26-30` (the hardcoded CT07 values).

Follow-up flag (outside this task's scope): the k3.18 value 24 pins the repo's
*reduced* view — CT07's own kernel header also carries `record_param` in the
`ion_sys_data` union (CT07 kernel `drivers/staging/android/ion/mtk/
ion_drv.h:104-127`), so CT07's faithful 32-bit `ion_sys_data` is likely 92 as well.
The CT07 sysroot contains no userspace ion header to
settle it.

---

## 4. Provenance notes / caveats

- **Stock userspace header**: the M5c device tree `libion_mtk/
  include/ion_drv.h` does **not** exist in the working tree (the kernel peer comment
  at `compat_ion.c:133-157` cites it at that path, line 184 = the `ion_mm_data`
  typedef). It survives in device-tree git history:
  `git -C <M5c device tree> show 1140675:mtk/libion_mtk/include/ion_drv.h`
  (250 lines; added as `libion_mtk/include/ion_drv.h` in `c2f4712` "Init", renamed in
  `1140675`, deleted in `273beb2` and `21641a2`). Line references in this document
  (`:114`, `:125-151`, `:153-191`, …) are to that file.
- The blob build header is **not identical** to that checkpoint header: the blobs
  behave as if `ION_DMA_CACHE_FLUSH_ALL=4` (3.18-era 5-value enum, like CT07's
  kernel header) while the checkpoint header has the 7-value 4.9-style enum
  (`CACHE_FLUSH_ALL=6`). The struct layouts cited above (name[16], record_param,
  4-field config param, 3-member mm union) are nevertheless confirmed independently
  by the blob disassembly (canary positions, store offsets, copy-loop bounds), so
  the size conclusions do not rest on the header alone.
- Kernel tree is a peer-modified working tree (ReMeizu). All kernel citations were
  verified against current file content; the peer's ion changes are committed
  (tree clean for `drivers/staging/android/ion/`), introduced in `d429ce02c`
  "Meizu M5c kernel for LineageOS 20" on top of vendor import `3aff4df04`.
- Blob addresses are file offsets = virtual addresses (first PT_LOAD at 0) in the
  stripped Thumb-2 shared objects under the M5c stock sysroot 
  system/lib/`; function names from `.dynsym`.
