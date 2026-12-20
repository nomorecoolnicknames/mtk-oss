# vdec: what the emulated kernel in the tests answers, checked against the kernel

The differential tests run the stock library and the replacement inside
`qemu-arm` with `tests/emu.c` preloaded.  That library answers every syscall the
two libraries make on the video device: `open`, `mmap`, `munmap`, `ioctl` on
`/dev/Vcodec`, and the ION, M4U and BWC calls around it.  None of that exists in
this environment, so every answer is a claim about a kernel — and a harness that
answers what the kernel would never answer proves nothing.  This file checks
each answer against the kernel source the phone runs.

Kernel tree: `drivers/misc/mediatek/videocodec/`.  The D1 file below is
`mt6735/videocodec_kernel_driver_D1.c` — the mt6735/mt6737 family is what the
phone uses (`MTKOSS_PLATFORM=mt6737t`).

## 1. The device and its ioctls

| emulator does | kernel does | verdict |
|---|---|---|
| `open("/dev/Vcodec", O_RDWR)` returns an fd and logs it | `vcodec_open` (`.open = vcodec_open`, `:2278-2290`) | matches: any flags are accepted, one file per instance |
| `open("/dev/devmap")`, `open("/dev/swvcodec")` return `ENOENT` | not part of this kernel driver: the nodes belong to the closed vcodec stack's other halves and are absent on this phone | matches for this configuration; `SPEC.md` 3.6 |
| **every handled ioctl returns `255`** | the switch falls through to `return 0xFF` at `:1630`; `255` is the driver's own "handled" value, not an errno | matches.  Round 1 of this component answered `0` here; the callers only test for negative values, so nothing changed except the truth |
| an unknown ioctl returns `255` and logs it | `:1624 default:`, then `:1630` | matches |
| `VCODEC_LOCKHW` (0x40044d0d): accepts any caller, records the holder for the decoder and encoder types, ignores any other type | `:1433` → `vcodec_lockhw` `:812`: `copy_from_user(&rHWLock, …, sizeof(VAL_HW_LOCK_T))`, then locks only for the types listed at `:836-846` (decoders) and `:952-960` (encoders); **any other type locks nothing and succeeds** | matches.  The command engine locks with `eDriverType = 0` and relies on that.  Round 1's emulator answered `0` for every lock, which hid the difference |
| `VCODEC_LOCKHW` with a second instance while the lock is held: granted, and logged as a model line | the kernel **blocks** until the holder releases it (`:850-960`), warning if the same instance locks twice | **not modelled.**  Every test here runs one instance; `NOTES.md` lists it as a limit |
| `VCODEC_UNLOCKHW`: clears the holder; an unlock by a non-holder fails for the encoder types only | `:1442` → `vcodec_unlockhw` `:1130`: the decoder branch clears the holder if the caller is the holder (`:1149-1160`), the encoder branch returns `-EFAULT` when it is not (`:1169-1205`) | matches |
| `VCODEC_WAITISR` (0x40044d0b): requires the caller to be the lock holder, otherwise `-1`/`EFAULT`, and otherwise returns after taking the register and buffer snapshots | `:1516` → `vcodec_waitisr` `:1213`: copies `VAL_ISR_T`, checks that the caller holds the lock (`:1236-1247`, `-EFAULT`), then waits on the decoder's event with `val_isr.u4TimeoutMs` | **models success and the missing-lock error only.**  The kernel returns `-2` on timeout (`:1254`); the emulator gives the "hardware signalled in time" answer, which is the phone's answer on a working decoder, and that is why the register dump is taken here |
| `VCODEC_MB` (0x40044d34) returns `255` and logs | `:1619 case VCODEC_MB: mb();` — a memory barrier and nothing else | matches |
| `VCODEC_INC_PWR` / `DEC_PWR` (0x40044d27/28) return `255` | `:1451`/`:1483`, `vcodec_inc_pwr`/`dec_pwr`: clock and power on/off, refcounted | matches as a return value.  The power state itself is not modelled |
| `VCODEC_INC_*_EMI` / `DEC_*_EMI` (0x40044d15-18) keep a counter, add or subtract one (unsigned, wrapping) and write it back | `:1349-1432`: `gu4DecEMICounter++`/`--` under a mutex, then `copy_to_user(…, &gu4DecEMICounter, 4)` | matches; the counter is per process here, kernel-wide there (one process in the tests) |
| `VCODEC_INITHWLOCK` / `DEINITHWLOCK` return `255` | `:1525-1535`: empty cases that only log | matches |
| `mmap` of a register window: checked against the four regions, else `EAGAIN`, otherwise anonymous memory | `vcodec_mmap` `:2227-2274`: the same four regions with the same `&&`/`||` grouping, then `remap_pfn_range` | matches, including the quirk that the region check only rejects an address when *all four* tests fail.  `window_ok` is a transcription of `:2239-2243` |
| `munmap` of a window frees the mapping | `vcodec_vma_close` via `vcodec_remap_vm_ops` (`:2274`) | matches |

Regions (`:2239-2243`, `include/videocodec_kernel_driver.h`): `VENC_BASE`,
`VDEC_BASE_PHY` 0x16000000 with `VDEC_REGION` covering 0x16000000-0x17ffffff,
`HW_BASE`, `INFO_BASE`.

## 2. Structures the ioctls carry

| structure | blob | kernel | verdict |
|---|---|---|---|
| `VAL_HW_LOCK_T` | 32 bytes | `sizeof(VAL_HW_LOCK_T)` at `:830`; `val_types_public.h:422` | same size, same fields; the kernel reads `eDriverType`, `u4TimeoutMs`, `pvHandle`, `bSecure` |
| `VAL_ISR_T` | 96 bytes | `:1233`; `val_types_public.h:401` | same; the kernel reads `eDriverType`, `pvHandle`, `u4TimeoutMs` |
| `VAL_POWER_T` | 24 bytes | `:1451`; `val_types_private.h:126` | same.  The stock caller leaves `eDriverType` uninitialised on the power-down path, so the emulator does not compare that field (`SPEC.md` 3.7) |
| `VDEC_DRV_RINGBUF_T`, `VDEC_DRV_FRAMEBUF_T`, `VDEC_DRV_SEQINFO_T` | 56, 120 and 40 bytes (`include/vdec_drv.h`) | `vdec_drv_if_public.h:431-444`, `:461-486`, `:557-568` | same.  These never cross the ioctl boundary: they are the interface between the component and the decoder library, so the kernel header is still the authority for them, and the static asserts in `include/vdec_drv.h` check it |
| `VAL_MEMORY_T` | 88 bytes (proven: `eVideoMemAlloc` rejects other sizes, `0x4fa0`) | `COMPAT_VAL_MEMORY_T` in `:1884-1950` describes 48 bytes for the 64-bit kernel's compat path | **not the same structure**, and it does not have to be: the 88-byte one never crosses the ioctl boundary.  It is ION's descriptor in userspace, and ION is entered through `libion_mtk` |

## 3. ION

| emulator does | kernel does | verdict |
|---|---|---|
| `mt_ion_open("val_public")` → fd | `drivers/staging/android/ion/ion.c` `ion_open`, name only used for debug | matches |
| `ion_alloc_mm(fd, len, align, flags=3)` → handle and an MVA from a bump allocator | `ion_alloc_mm` → `ion_ioctl(ION_IOC_ALLOC, …)` with flags 3, which is `ION_FLAG_CACHED | ION_FLAG_CACHED_NEEDS_SYNC` (`drivers/staging/android/uapi/ion.h:59-63`), not a "non cached" flag | matches as an interface; the addresses are the model.  The allocator hands out page-aligned MVAs in increasing order, each buffer a page past its own length, so that two runs (and freed buffers) cannot alias |
| `ion_share`, `ion_mmap`, `ion_free`, `ion_share_close` | same driver, refcounted | matches.  `ion_mmap` returns real anonymous memory, so the libraries' `memcpy`s into ION buffers work |
| `ion_custom_ioctl(ION_CMD_MULTIMEDIA, ION_MM_CONFIG_BUFFER)` with module 7 | `drivers/misc/mediatek/ion/mm.c`: records the M4U port for the buffer (`ion_drv.h:12-20,132-140`) | matches; the module id is logged, not enforced |
| `ion_custom_ioctl(ION_CMD_SYSTEM, ION_SYS_GET_PHYS)` returns the buffer's physical address | `mm.c`: `ion_mm_ioctl` copies the PA of the buffer | matches.  A real buffer's PA depends on the heap; the emulator's is synthetic and constant, which is what makes the register dumps comparable |
| an unknown handle in `ION_SYS_GET_PHYS` returns `-1`; any other `mm_cmd` or `sys_cmd` is refused and logged | `mm.c` returns an error for a handle the client does not own | matches as an answer; the *set* of handles is the model's.  The emulator used to ignore the command word, which hid that the replacement utility sent `mm_cmd` 0x10 and `sys_cmd` 0 (a cache sync) where the kernel and the stock utility use 0 and 1 (`ion_drv.h:16-31`, stock 0x50a4/0x50dc); fixed in `src/hal/vcodec_mem.c` |
| `ion_custom_ioctl(ION_CMD_SYSTEM, ION_SYS_CACHE_SYNC)` (`sys_cmd` 0) is logged with its sync type, and with handle and size for the range types; nothing is flushed | `ion_drv.c:120` `ion_sys_cache_sync`: the `*_ALL` types (6..8) flush the whole inner cache without a handle (`:255-272`), the range types need the client's handle | matches as an interface.  This is the call an earlier version answered as an "unknown handle" GET_PHYS: the stock driver's per-picture `eVideoFlushCache(NULL, 0, 0)` is FLUSH_ALL (8), and is now compared |

## 4. M4U and BWC

`libm4u.so` and `libbwc.so` are this repository's own components
(`components/media`), so the emulator only has to accept their calls:
`m4u_alloc`/`m4u_dealloc`/`m4u_cache_sync`/`m4u_config_port*` and
`BWC::VideoDecodeCodec_Set`/`Profile_Change`.  Each logs a `model:` line, and
`run.sh` excludes `model:` lines from the comparison.

The exception is the port array.  The stock H.264 driver configures the
decoder's ports after every lock (`SPEC.md` 6.4); the open driver does the same
through `/proc/m4u` directly.  The emulator fills the array in
`m4u_port_array_init`/`_add` as libm4u does (EN, plus VIRTUAL when asked, plus
SEC) and answers `open("/proc/m4u")` and ioctl `MTK_M4U_T_CONFIG_PORT_ARRAY`
(`m4u_priv.h:331`, handled at `m4u/2.0/m4u.c:2109`); both end in the same
`m4u config_port_array` line, which is compared.  The translation itself is not
modelled: MVAs are the emulator's synthetic addresses.

## 5. The hardware model

The decoder's registers are memory: the driver writes and reads the mapped
windows.  Some things a real VDEC does cannot be produced by plain memory, and
the emulator fakes them.  Every faked answer is listed here; none is a datasheet
fact.

| faked | why | evidence that it is the hardware's behaviour |
|---|---|---|
| `VDEC_SYS +0x00` reads `0x111` after the driver wrote 1 | the reset sequence waits for a "fetch ok" pattern that nothing produces here | the value the stock library's own reset expects and what the closed driver compares against; **not** checked against a datasheet — it is a model |
| `VDEC_MISC +0x104` reads `0x11` | the driver polls the decoder's idle status after an interrupt; the emulator never runs the decoder, so nothing would clear it | the same: the value the stock library's post-ISR path expects (`cmdproc` case 13 in the round-1 notes), not a datasheet |
| `VDEC_VLD +0xe8` reads bit 0 set | the barrel-shifter "done" flag the stock library waits for | same |
| `VDEC_SYS +0x00` reads `0x111` only until the `WAIT_ISR` of that lock | after its interrupt the decoder is no longer active (bit 4), which the post-interrupt and unlock checks look at | `dec_isr` returns without an event while that bit is set (`videocodec_kernel_driver_D1.c:528-570`), so after a real interrupt it is clear |
| `VDEC_AVC_VLD +0x228` reads `0` | the slice start bit is self-clearing | same |
| `VDEC_AVC_VLD +0x2d8` reads `0` | the start-code search the driver starts there finishes at once | the stock driver polls bit 0 until it clears; without this it spins 2^20 reads per picture and goes on as after a timeout, which the phone would not do |
| the open driver's reads of the bit reader (`AVC_VLD +0`, `+4n`, `+0x23c`, `+0x240`) are answered from the work buffer | the open driver reads the slice header through the hardware like the stock one (`SPEC.md` 7.7.1) | the reader is primed from the bitstream address the driver programmed (VLD+0xb0) when it steps over the start code (+0x80); the decoder's own list-modification and weight-table parsers (+0x22c, +0x230) consume their syntax using the slice type and reference counts in AVCVLD+0x98, the word they would read |
| the stock utility's command lists (lock, unlock, wait-then-write) are traced as register accesses | the utility writes through its own mapping, which the emulator does not see | the record layout is the stock driver's (`H264_HAL_WaitISR` 0x1f8b6); the VDEC_SYS activity checks the utility makes (after the wait, before the unlock) are traced as reads |
| the closed library's `H264_HAL_Write*`/`Read*` are replaced by direct accesses to the mapped windows | the closed library keeps its window bases in its own HAL handle; routing its writes through the emulator is what makes both libraries' register programs land in the same place and be comparable | the offsets it reads (`+4` … `+32`) are the closed library's own layout, read from its accessors |
| the closed library's bit reader (`H264_HAL_GetRealBitStream`, `…Flg`, `…UeCodeNum`, `…SeCodeNum`) is answered from the access unit the driver just handed over | on the phone those bits come from the decoder's own bit reader, which is fed from the work buffer the driver filled | the emulator unescapes the same buffer, starting after the NAL header, and consumes the reference-list/weighted-prediction syntax in step with the library's parser.  It reads the slice type and reference counts from offsets in the library's H.264 context (`+0x60`, `+8`, `+0x3c`, `+0x40`), which belong to this firmware's `libvcodecdrv.so` |
| with `EMU_PIXELS`, the output picture is written at each decoder interrupt | nothing decodes here, so the picture and display-order checks (`pic-*`) need pixels where the hardware would leave them | the pixels are a reference decoder's picture for that position in decode order (`tests/make_ref.py`), written in the MM21 layout at the luma and chroma bases and pitch the program set (MC 0x224, 0x228, 0x22c; `SPEC.md` 8.4).  What it proves is the engine's ordering and the conversion, not the layout itself, which the phone confirmed for luma |
| the closed library's own `parseSliceHeaderHW` (offset 0x224c0), `H264_HAL_Reording` (0x1e6fc) and `H264_HAL_PredWeightTable` (0x1cd3c) are called at those offsets | the emulator has to prime its bit reader before the library parses, and has to consume the same syntax it does | **build-specific.**  A different `libvcodecdrv.so` makes the stock run crash (loudly) rather than silently pass |

The closed driver also reads its status registers straight out of the mapping
rather than through the utility's wrappers, so the emulator seeds the windows as
well as intercepting the accessors: a read wrapper cannot fake a value for code
that does not call it.  This is the one place where the tests necessarily run
against values the kernel would not produce by itself; `NOTES.md` says what that
leaves unproven.

## 6. What the emulator cannot show

* **That the hardware decodes.**  It does not: what is compared is what the
  driver wrote into the emulated registers and into the ION buffers the hardware
  would read.  The only pixels in this harness are a reference decoder's,
  painted in by the emulator for the `pic-*` cases (section 5); they test the
  engine's display order and the block-to-planar conversion, not decoding.
* **That the closed driver programs the decoder in the component's own usage**
  is shown only since the engine passes the parameter sets through `Decode`
  once, as `drv_t` does: before that the closed driver returned buffers without
  calling its slice-header parser in the `core-*` cases.
* **Timing.**  `WAITISR` returns immediately, power and clock changes do nothing,
  so nothing here says how long a decode takes or whether it completes in time.
* **Contention.**  One instance per test; the kernel's blocking lock acquisition
  is not modelled (section 1).
* **The M4U translation.**  The register programs contain the MVAs the emulator
  handed out.  Whether those are the addresses the hardware would accept is the
  closed M4U's business, and the tests only prove both libraries use the same
  ones.
