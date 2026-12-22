# Audit of the emulated kernel answers (graphics tests)

The graphics differential tests interpose the kernel with
`tests/emu.c` (`/dev/ion`, the framebuffer node) and `tests/memtrack/emu_dbgfs.c`
(the debugfs files memtrack reads). This file checks the answers those
emulators give against the kernel source, per platform. A harness that
answers what the kernel never would proves nothing.

Two mechanisms keep the audit honest:

- **`ion_probe contract`** (run by `tests/run.sh` on every platform) checks
  the emulator's answers against expectations derived from the kernel
  source: ioctl numbers, error codes, handle-id reuse, the half-of-RAM heap
  limit. 49 cases pass on the M5c (4.9) board model, 49 on the CT07 (3.18)
  one; the over-half-of-RAM lengths are derived from the board RAM the
  emulator uses, not hardcoded.
- **Platform citation macros.** Every kernel file:line the emulator prints
  in its log lines comes from the platform header (`ION_CITE_*` in
  `platform/mt6735-k3.18/graphics_ion.h` and
  `platform/mt6735-k4.9/graphics_ion.h`), so a log can be checked against
  the kernel it models. The CT07 logs are byte-identical before and after
  the M5c port (verified by running the suite on both sides of the change
  and comparing).

## 1. ION answers exercised by the tests, checked against both kernel trees

Paths are relative to `drivers/staging/android/ion/`. "Exercised" means the
answer appears in the committed test runs on that platform.

| Emulator answer | 3.18 (CT07 tree) | 4.9 (M5c tree) | Exercised |
|---|---|---|---|
| `ALLOC` len 0 → -EINVAL | `ion.c:563-567` | `ion.c:481-484` | both |
| `ALLOC` len > 1 GiB → -EINVAL | `ion.c:570-573` | `ion.c:487-491` | both |
| `ALLOC` over half of RAM → -ENOMEM | `mtk/ion_mm_heap.c:180-181` | `mtk/ion_mm_heap.c:277-281` | both |
| `ALLOC` mask naming no heap → -ENODEV | `ion.c:589-591` | `ion.c:508-511` | both |
| carveout heap (id 2, base 0) skipped | `mtk/ion_drv.c:579-583` | `mtk/ion_drv.c:757` | both |
| heap ids 1/10/11, masks 1<<id | `mtk/ion_drv.c:617-649`, `mtkfb.c:2765` | `mtk/ion_drv.c:799-863`, `mtk/mtk_ion.h:15-30` | both |
| `FREE`/`SHARE`/`IMPORT`/`MAP` unknown handle → -EINVAL/-EBADF | `ion.c` handle lookup, `compat_ion.c` forwarders | `compat_ion.c:986-1010` forwards to the native handler | both |
| unknown ioctl number → -ENOTTY | `compat_ion.c:820` | `compat_ion.c:1046-1048` (-ENOIOCTLCMD, ENOTTY via vfs_ioctl) | both |
| `CUSTOM` cmd without a case → 0 | `mtk/ion_drv.c:506` (switch without default) | `mtk/ion_drv.c:531` (switch without default) | both |
| unknown `sys_cmd` → -EFAULT | `mtk/ion_drv.c:488-491` | `mtk/ion_drv.c:509-512` | both |
| `CACHE_SYNC` bad handle → -EINVAL | `mtk/ion_drv.c:131-134` | `mtk/ion_drv.c:144-147` | both |
| `CACHE_SYNC` sync_type ≥ CLEAN_ALL(6) answers 0 without the handle | `mtk/ion_drv.c:252-274` | `mtk/ion_drv.c:135` (`sync_type < ION_CACHE_CLEAN_ALL`, enum at `mtk/ion_drv.h:56-64`) | both |
| `GET_PHYS` bad handle → -EINVAL | `mtk/ion_drv.c:438-441` | `mtk/ion_drv.c:478-483` | both |
| `GET_PHYS` unconfigured mm buffer → -EFAULT, phy=0 len=0 | `mtk/ion_mm_heap.c:348-351` | `mtk/ion_mm_heap.c:513-517`, zeroing at `mtk/ion_drv.c:489-490` | both |
| `GET_PHYS` configured → MVA assigned, answer 0 | `mtk/ion_mm_heap.c:352-366` | `mtk/ion_mm_heap.c:540-558` (`m4u_alloc_mva_sg`); the address itself is a token in the emulator | both |
| `DMA_OP` every dma_type answers 0 (return dropped) | `mtk/ion_drv.c:461-463` | `mtk/ion_drv.c:506-508` | both |
| `DMA_OP` MAP/UNMAP read the handle, *_VA read va/dir | `mtk/ion_drv.c:381-410` | `mtk/ion_drv.c:411-443` | both |
| `SET_CLIENT_NAME` → 0 | `mtk/ion_drv.c:458-460` | `mtk/ion_drv.c:502-505` | both |
| `CONFIG_BUFFER` handle 0 → -EFAULT | `mtk/ion_mm_heap.c:827-830` | `mtk/ion_mm_heap.c:1209-1216` | both |
| `CONFIG_BUFFER` unknown handle → -EINVAL | `mtk/ion_mm_heap.c:763-767` | `mtk/ion_mm_heap.c:1224-1228` | both |
| `CONFIG_BUFFER` not an mm/fb heap → 0 | `mtk/ion_mm_heap.c:821-825` | `mtk/ion_mm_heap.c:1311-1315` | both |
| `SET/GET_DEBUG_INFO` handle 0 → -EFAULT, unknown → -EINVAL, other heap → -EFAULT | `mtk/ion_mm_heap.c:843-907` | `mtk/ion_mm_heap.c:1322-1424` | both |
| `SET/GET_SF_BUF_INFO` handle 0 → -EFAULT, unknown → -EINVAL, other heap → -EFAULT | `mtk/ion_mm_heap.c:922-986` | `mtk/ion_mm_heap.c:1427-1487` | both |
| unknown `mm_cmd` → -EFAULT | `mtk/ion_mm_heap.c:990-992` | `mtk/ion_mm_heap.c:1510-1513` | both |
| 32-bit struct sizes the compat layer expects | `compat_ion.c:26-130` | `compat_ion.c` BUILD_BUG_ONs (72-byte `compat_ion_mm_data`, union at 4) | both |

The M5c kernel tree is a peer-modified working tree (ReMeizu); every citation
above was verified against its current file content, and the peer's ion
changes are committed there (see `M5C-ION-FINDINGS.md`).

## 2. Policies where 3.18 and 4.9 disagree (platform-driven in the emulator)

| Policy | 3.18 | 4.9 | Macro |
|---|---|---|---|
| CONFIG_BUFFER reconfigure once the MVA exists | -ION_ERROR_CONFIG_LOCKED on a sec/coherent change (`mtk/ion_mm_heap.c:780-793`) | keeps the old config, answers 0 (`mtk/ion_mm_heap.c:1247-1250` mm, `:1273` fb) | `ION_MM_CONFIG_LOCKED_ON_RECONFIG` |
| CONFIG_BUFFER negative module_id | no check | -EFAULT on the mm heap (`mtk/ion_mm_heap.c:1240-1246`) | `ION_MM_CONFIG_NEG_MODULE_EFAULT` |
| legacy-ABI probe in libion_mtk | stock libion.so probes, exports `ion_is_legacy` | stock libion.so has neither | `ION_CLIENT_PROBES_LEGACY_ABI` |
| flush-all dma_type | 4 = CACHE_FLUSH_ALL | 6 = CACHE_FLUSH_ALL; stock blob still sends 4 (deliberate difference, `SPEC.md` §10) | `ION_DMA_CACHE_FLUSH_ALL[_STOCK]` |

No committed test exercises a reconfiguration after the MVA exists or a
negative module_id, so no logged answer depends on the first two rows; the
emulator nonetheless models the platform's own policy so a future test cannot
be answered what the kernel never would.

## 3. Known model limits on the 4.9 kernel (not exercised; what would settle them)

- `ION_MM_CONFIG_BUFFER_EXT` (mm_cmd 5), `ION_MM_ACQ_CACHE_POOL` (6),
  `ION_MM_QRY_CACHE_POOL` (7) exist on 4.9 (`mtk/ion_drv.h:30-42`,
  `mtk/ion_mm_heap.c:1208,1488-1510`); the emulator answers -EFAULT for them.
  Settle by: a scenario that sends those commands, after modelling the compat
  translation of their parameters (`compat_ion.c:528-572`).
- `ION_MM_GET_IOVA/EXT` (8/9) are translated by `compat_ion.c:537-541` but not
  implemented in `ion_mm_ioctl`, so the -EFAULT answer matches; the compat
  copy-back of `get_phys_param` on error is not modelled. Settle by: comparing
  the caller's buffer after a failed cmd 8/9 against the real kernel.
- The multimedia-sec heap (id 13) takes CONFIG_BUFFER and debug info on 4.9
  (`mtk/ion_mm_heap.c:1280-1305`); the emulator has no such heap. Settle by:
  an allocation with `ION_HEAP_MULTIMEDIA_SEC_MASK`.
- `ion_alloc` skips PAGE_ALIGN for the MAP_MVA heap mask (`ion.c:478-479`);
  the emulator always aligns. Settle by: an unaligned alloc with mask 1<<14.
- The emulator sets its MVA token only on GET_PHYS; where the 4.9 kernel sets
  MVA elsewhere is not modelled. Settle by: a map-then-configure sequence.
- `ION_SYS_SET_HANDLE_BACKTRACE` is compiled out only for non-eng builds
  (`mtk/Makefile:28-32`, `CONFIG_MTK_ENG_BUILD`); the emulator answers as
  compiled out. Settle by: building the kernel with the eng config.
- The memtrack debugfs files (`emu_dbgfs.c`) are a synthetic model: the
  directory contents and the `gpu_memory` line format mirror what the stock
  HAL parses (`SPEC.md` §8); the exact kernel print formats on the 4.9 tree
  (ion clients debugfs, kbase `gpu_memory`) are not re-verified line by line.
  Settle by: reading the 4.9 tree's debugfs print code and comparing formats.

## 4. CT07 regression proof

The M5c port must not change the CT07 results. Verified by running
`tests/run.sh` on the CT07 environment before and after the port (stash,
run, unstash, run) and comparing: `run.log` identical, every compared
artifact (`.f`, `.diff`, `.out`, `.txt`) identical, raw `.emu`/`.err` logs
identical modulo the process ids that every run assigns freshly. Only the
rebuilt binaries differ, as their sources changed.
