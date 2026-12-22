# State of the graphics replacement

What is open in this component, what is not, and what to do if a phone
misbehaves with it. The evidence behind each claim is in `SPEC.md`; the audit
of the emulated kernel answers is in `AUDIT.md`; the M5c ion ABI investigation
is in `M5C-ION-FINDINGS.md`.

**Nothing here has been run on a phone.** The tests prove that the replacement
agrees with the stock modules where they can be measured under emulation, and
that every answer the emulated kernel gives matches the kernel source of the
platform (3.18 CT07 tree and 4.9 M5c tree; `AUDIT.md` lists what is still only
read, not verified). They cannot prove that a phone shows the right pixels.

## Per blob

| stock file | state | notes |
|---|---|---|
| `lib/hw/gralloc.<platform>.so` | **replaced** | buffer allocator over the ion mm heap; every scenario of the differential suite matches the stock on both platforms (CT07 3.18 and M5c 4.9). Deliberate differences: `SPEC.md` §10. |
| `lib/libion_mtk.so` | **replaced** | ION client plus the plain `libion.so` ABI. Matches the stock on both platforms apart from the documented classes (`SPEC.md` §10): the NULL client name, the `*_va` size word, and on 4.9 the flush-all dma_type (stock vintage bug) and the absent legacy probe (platform-faithful, `SPEC.md` §6). |
| `lib/hw/memtrack.<platform>.so` | **replaced** | GPU/ION memory tracker; out, emu and err logs identical to stock on both platforms, with and without `graphics.conf`. Bounds-check differences: `SPEC.md` §10. |
| `lib/libgralloc_extra.so` | **replaced** | forwarder to the gralloc extra device; sweep/round4/scenario logs identical on both platforms. |
| `lib/libui_ext.so` | **replaced** | debug stub; `getBitsPerPixel` identical (22 cases). |
| `lib/libged.so` | **replaced** | GED bridge client without DVFS policy or fence worker (`SPEC.md` §10); 103 answers compared identical on both platforms. |
| `lib/libgpu_aux.so` | **replaced** | "no auxiliary conversion" stub; the answer table is extracted from the stock library at build/test time (`tools/graphics-aux-table.py`), 103 answers compared identical. |

Not replaced and not needed by this component: `libion.so` (AOSP) stays stock —
the replacement `libion_mtk.so` implements the client functions itself and links
no closed helper; `libdpframework`, `libm4u`, `libbwc` stay closed and are
linked by nothing in this component.

## Platform state

- **mt6735-k3.18 (CT07)**: the reference platform; results byte-identical
  before and after the M5c port (run.log, every compared artifact, raw logs
  modulo process ids — `AUDIT.md` §4).
- **mt6735-k4.9 (M5c)**: ported; the full differential suite passes against
  the M5c stock files. The platform header declares the 32-bit userspace
  struct view the M5c blobs were built against (it disagrees with the kernel
  compat view on this kernel line; evidence in `M5C-ION-FINDINGS.md`). Known
  emulator model limits on 4.9 are listed in `AUDIT.md` §3 and in the platform
  header; no committed test exercises them.

## Build

```sh
MTKOSS_COMPONENTS += graphics       # in the device configuration
```

`components/graphics/component.mk` installs the seven modules and lists the
stock files under `MTKOSS_graphics_REPLACES`. Per-phone run-time values come
from `/vendor/etc/mtkoss/graphics.conf` (keys and defaults in `CONFIG.md`);
the gpu_aux answer table needs the stock library's path in `BoardConfig.mk`
(`MTKOSS_graphics_GPU_AUX_LIB`, see `CONFIG.md`).

## Tests

```sh
export MTKOSS_TREE=/path/to/android-11-tree MTKOSS_OUT=/path/to/tree/out \
       MTKOSS_SYSROOT=/path/to/phone-root MTKOSS_PLATFORM=mt6737t \
       MTKOSS_KERNEL_SRC=/path/to/phone-kernel MTKOSS_DEVICE=ctyon-ct07
source tools/emu/env.sh
components/graphics/tests/run.sh /tmp/graphics-test
```

The suite needs no phone and no network. For the M5c use `MTKOSS_PLATFORM=
mt6737m`, `MTKOSS_DEVICE=meizu-m5c` and the M5c sysroot/kernel tree; the stock
HALs there are 32-bit, so `run32` serves them (the 64-bit stock daemons of
other components use `run64`).

## Risks on the first boot

- The framebuffer path (`framebuffer_device_open`, `/dev/fb*`) is not
  reproduced (`SPEC.md` §11); a caller that opens the fb device directly gets
  the stock's rejection, not a working framebuffer.
- The secure/TEE path fails at the TEE call like the stock does without a
  TEE (`SPEC.md` §11); on a phone with a real TEE the replacement has not been
  measured there.
- `perform(104)` orientation writes do not set the status2 bits (`SPEC.md`
  §11); a caller passing a new orientation gets the right answer but no write.
- On 4.9 the replacement's `ion_cache_sync_flush_all` really flushes (dma_type
  6) where the stock blob's call is misread by the kernel as a range flush of
  a garbage handle — a deliberate fix, but it changes timing on that call.

## Going back to the blob

Remove `graphics` from `MTKOSS_COMPONENTS` (or set
`MTKOSS_graphics_REPLACES` empty) and rebuild: the device makefile then
installs the stock files again. No state is kept by the replacement outside
the ion client fd, so no migration is needed.

# Meizu Pro 7s (mt6757-k4.4) notes


What was compared against the stock blobs, what was only read in the
disassembly, and what is unknown. Platform-specific verdicts live in
`platform/<family>-k<line>/README.md`; this file records the evidence.

## memtrack on the Pro 7s (mt6757): no stock module, nothing to replace

The Pro 7s stock image (dump 20261130) contains **no memtrack HAL module**:

- `find <dump> -iname '*memtrack*'` returns exactly two files:
  `system/lib/libmemtrack.so` and `system/lib64/libmemtrack.so`.
- No `memtrack.<variant>.so` exists in any `lib/hw` directory
  (`system/lib/hw`, `system/vendor/lib/hw`, and the 64-bit counterparts);
  the image file list (`file-list.txt`) agrees.
- `system/lib/libmemtrack.so` is the AOSP client library
  (`system/core/libmemtrack` of its Android base): it exports
  `memtrack_init`, `memtrack_proc_new/get/destroy`,
  `memtrack_proc_graphics_pss/total`, `memtrack_proc_gl_pss/total`,
  `memtrack_proc_other_pss/total` and imports `hw_get_module`
  (undefined dynamic symbol). `memtrack_init` (stock 0x9d0) calls
  `hw_get_module("memtrack", ...)`; with no module file present the lookup
  fails and every `memtrack_proc_*` reports no memory.

Verdict for mt6757: **delete / not applicable** — there is no closed
memtrack blob on this platform to replace. The platform declares the
absence in `platform/mt6757-k4.4/graphics-no-memtrack-hal`, and
`components/graphics/tests/run.sh` proves it (no `memtrack.*.so` anywhere
in the sysroot, client library resolves the module by name) instead of
running a differential comparison. The CT07 (mt6737t) keeps its
`memtrack.mt6737t.so` replacement and differential test unchanged.

Unknown: whether a hypothetical Android 11 Pro 7s build would want a
memtrack HAL at all. AOSP 11 provides its own memtrack implementation
(`system/memory/libmemtrack` over the `android.hardware.memtrack@1.0`
HIDL service); that is an AOSP module, not an mtk-oss component.

## gpu_aux on the Pro 7s (mt6757): newer stock generation, same stub verdict

Compared live (differential probe under run32, both sides): every
`GpuAux*` answer and every emulated-kernel call section matches, with the
documented exceptions below. Read in the disassembly only: the export sets
and the format tables.

- Export set (ELF dynamic symbols, pro7s `vendor/lib/libgpu_aux.so`): no
  `GpuAuxSetBufferCropSize`; adds `GpuAuxIsUIPQFormat` (thunk .text:0x23e0 ->
  `GuiExtAuxIsUIPQFormat` .text:0x2602) and `GuiExtAuxIsUIPQFormat`. The
  platform header `platform/mt6757-k4.4/graphics_gpu_aux.h` declares this and
  gates both the probe cases and the replacement's exports.
- `GpuAuxIsUIPQFormat`: 1 when the format word at buffer+0x2c is 1..4, 0 for
  NULL and everything else (read at .text:0x2602-0x2612; confirmed live for
  formats 1, 5 and NULL). The replacement implements the same classification.
- `GpuAuxIsSupportFormat` (.text:0x25a0): supported set is `0x14`, `0x23`,
  `0x10f`, `0x32315669/79/89`, `0x7f000001/2/4/5/6/7` — the CT07 set plus
  `0x7f000006/7`. Extracted at test time by `tools/graphics-aux-table.py`
  (which learned IT-block conditions and the modified-immediate ORR/AND/EOR/
  ORN/ADC/SBC encodings for this) and confirmed live for the eight probed
  formats. The replacement answers 0 for all formats on both platforms
  (SPEC.md §10 item 6).
- `GpuAuxDoConversionIfNeed` (.text:0x24ec -> 0x2884): the pro7s stock is a
  real conversion implementation (imports `MTKGralloc::getBufferInfo`, NEON
  save, 8 KiB stack frame). On the probe's synthetic context it returns -1
  from userspace validation with no intercepted syscall; the CT07-era stock
  faults on the same input. The replacement returns 0 on both platforms; the
  compare rule for this key follows the platform header
  (`MTK_GPU_AUX_HAS_IS_UIPQ_FORMAT`) so each generation is checked against
  what its own stock does.
- `GpuAuxPrepareBuffer` still faults the pro7s stock on the synthetic buffer
  (SIGSEGV, no syscall before the fault), same as CT07.

Unknown: what the pro7s conversion path does with a real buffer (never
exercised — no phone, and the replacement never offers a conversion).

## gralloc on the Pro 7s (mt6757): newer stock generation, not yet ported

Verdict: **partly** — the replacement compiles for mt6757 and the ION/ged/
ui_ext/gpu_aux halves of the graphics stack pass their differential tests,
but the gralloc half does not. Evidence, all from the pro7s stock
`vendor/lib/hw/gralloc.mt6757.so` unless noted:

- The stock module is a newer generation than the CT07 one: it imports
  `ashmem_create_region` and exports `gralloc_buffer_attr_allocate`
  (.text:0x49b8), `gralloc_buffer_attr_free` (.text:0x4a78),
  `mg_alloc_sec_hwc`/`mg_free_sec_hwc`; the CT07 stock has none of these.
- Every stock alloc currently fails inside the test emulator: the alloc flow
  calls `alloc_backend_alloc` and then `gralloc_buffer_attr_allocate(handle)`,
  which does `ashmem_create_region("gralloc_shared_attr", 4096)`, mmaps the
  region, memsets it and stores the fd at handle+0x10 (handle+0x68 = -1). The
  emulator (`components/graphics/tests/emu.c`) models only /dev/ion, the fb
  devices and /dev/mali0; /dev/ashmem falls through to a real open and
  returns ENOENT, the attr allocation fails ("Failed to allocate page for
  shared attribute region") and the alloc frees the backend buffer and
  returns -1 — visible as ret=-1 for every case in the stock sweep output.
- Even where both sides allocate, the sizes differ: the same request makes
  the stock send `ION_IOC_ALLOC len=6272` where the replacement sends 8320
  (sweep emu log) — the pro7s stock rounds and aligns differently.
- Secure HWC allocations: the stock sends ION_IOC_ALLOC for the secure heap
  and gets -ENODEV ("mg_alloc_sec_hwc ... allocate sec_hwc fail,
  size=327680") because the emulator's heap model only knows the CT07 set
  {FB=11, MM=10, CONTIG=1}; the 4.4 kernel registers heaps 1 (system_contig),
  10 (mm), 12 (mm_for_camera), 13 (sec), 14 (mm_for_va2mva) plus FB 11
  (mtk/ion_drv.c:739-792).
- Handle layout unknown: the stock reads/writes fields at +0x10 (attr fd),
  +0x1c, +0x20/0x24, +0x28, +0x68, +0x70; the test driver crafts
  CT07-derived 152-byte handles (stride@72, vstride@120), so the stock's
  register/lock/unlock/unregister validation answers differ in the errors
  scenario.

What would settle it: reverse `alloc_backend_alloc` and the
register/lock validation in the pro7s stock to fix the handle layout and the
size/align rules; model /dev/ashmem (open, ASHMEM_SET_NAME/SET_SIZE, mmap)
in the emulator; add the 4.4 heap set to the emulator's ion model; implement
the attr region allocate/free in the replacement behind a platform macro.
None of that is done; the gralloc scenarios therefore still fail on mt6757
and the component is not enabled for the Pro 7s.

## libion_mtk on the Pro 7s (mt6757): export set completed

Compared live (ION api probe, both sides): the pro7s stock exports three
symbols the CT07 one does not, and the replacement now exports them too
behind `platform/mt6757-k4.4/graphics_ion_exports.h`:

- `ion_alloc_camera` (stock .text:0xc24): tail-calls `ion_alloc` with heap
  mask `1 << 12`. The emulator models the camera heap (id 12) as the mm
  heap's allocate — the 4.4 kernel registers `ion_mm_heap_for_camera` with
  type MULTIMEDIA, so `ion_mtk_heap_create` gives it `ion_mm_heap_create`
  (ion_drv.c, `ion_mtk_heap_create` and the platform heap list at
  ion_drv.c:739-792). Allocations, shares and frees match the stock
  answer for answer.
- `ion_cache_sync_flush_range` (stock .text:0xdb1): the same address as
  `ion_cache_sync_flush_all` — an alias, so it sends
  `ION_DMA_CACHE_FLUSH_ALL` (6 on this kernel), which the replacement
  reproduces by calling its own `ion_cache_sync_flush_all`.
- `ion_cache_sync_flush_range_va` (stock .text:0xdfc): sends
  `ION_SYS_DMA_OP` with va and size from the arguments and dma_type 5
  (`ION_DMA_FLUSH_BY_RANGE_USE_VA`); the kernel reads va and size for that
  type (ion_drv.c:439-441) and drops the return value like every dma_type
  (ion_drv.c:496-498), so the emulator logs the three words and answers 0.

The API probe compares 261 output lines and 480 emulator log lines on
mt6757 (234/397 on mt6735, where the three compile out). Open item, not
exercised here: the 4.4 kernel also registers heaps 13 (sec) and 14
(va2mva); the emulator still answers -ENODEV for masks naming them, which
is wrong for the real kernel — that belongs to the gralloc secure-heap
work above.
