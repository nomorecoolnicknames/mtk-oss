# vdec: what this component replaces, and what it must do

This is the interface description the replacement was written from.  Sections 1
to 6 are `libvcodec_utility.so`; section 7 is the open H.264 driver that stands
in for `libvcodecdrv.so`; sections 8 and 9 are the Codec2 component that sits on
it.  Every claim carries its evidence: an address in the blob the claim came
from, or a file and line in the kernel source this repository is built against.
`AUDIT.md` checks the emulated kernel in the tests against that same kernel
source, and `NOTES.md` says which claims rest on the disassembly alone.

The blob described here is the one on the phone:

    /system/lib/libvcodec_utility.so   63 152 bytes, stripped, Thumb-2
    /system/lib/libvcodecdrv.so        511 112 bytes, stripped, the H.264 parser
                                       and register program (replaced by the
                                       libvcodecdrv-h264 component, not by this
                                       one)

Addresses are the offsets `readelf --dyn-syms` reports, without the Thumb bit.

## 1. Exported interface

`libvcodec_utility.so` exports 43 functions and nothing else; 21 of them are used
by `libvcodecdrv.so` (its undefined symbols, `readelf --dyn-syms`).  The ones
H.264 decode needs:

| symbol | offset | size | role |
|---|---|---|---|
| `eHalCmdProc` | 0x8d88 | 2092 | run a register program: the whole of section 3 |
| `eHalInit` | 0x86e4 | 1372 | allocate the HAL handle, open `/dev/Vcodec`, map 13 windows |
| `eHalDeInit` | 0x8c40 | 270 | the reverse, in a fixed order |
| `eHalGetMMAP` | 0x8d50 | 56 | register address → mapped register pointer |
| `eValInit` | 0x61b0 | 468 | open the global `/dev/Vcodec` fd, power the decoder on |
| `eValDeInit` | 0x6384 | 360 | power off, close |
| `eHalHwPowerCtrl` | 0x6150 | 96 | `INC_PWR`/`DEC_PWR` |
| `eVideoLockHW` / `eVideoUnLockHW` | 0x5518 / 0x5570 | 88 / 56 | `LOCKHW` / `UNLOCKHW` on the global fd |
| `WaitISR` | 0x54c4 | 84 | `WAITISR` on the global fd |
| `eBufInit` | 0x7910 | — | bit reader over a caller buffer |
| `eBufGetBits` | 0x7db4 | — | read n bits |
| `eBufNextBits` | 0x8078 | — | peek n bits across the buffer end |
| `eBufGetUEGolomb` / `eBufGetSEGolomb` | 0x8180 / 0x81b8 | — | exp-Golomb values |
| `NextBytesAlignment` | 0x7fcc | — | skip to a byte boundary |
| `eVideoMemAlloc` / `eVideoMemFree` | 0x4f9c / 0x52cc | 816 / 448 | ION buffers for the driver and the decoder |
| `eVideoMemSet` / `eVideoMemCpy` / `eVideoMemCmp` | 0x55b4 / 0x5e28 / 0x4ee4 | — | memory helpers |
| `eVideoFlushCache` / `eVideoInvalidateCache` | 0x56xx | — | cache maintenance |
| `eVideoMMAP` / `eVideoUnMMAP` | 0x64ec / 0x6520 | — | map a buffer for the hardware |
| `eVideoSetParam` / `eVideoGetParam` | 0x56c8 / — | 400 / — | per-codec parameters |

`eBufInitBS` (0x81e0) is **not** implemented in the replacement (section 5.4).
Not implemented at all, and not needed by H.264 decode: `eVideoAtoi`,
`eVideoStrStr`, `eVideoIncLogCount`, `eVideoVcodecSetThreadID`,
`eHalEMICtrlForRecordSize`, `VCodecDrvFlushInvalidateCacheBufferAll`.

## 2. Structures

Sizes are the 32-bit ones the blob was compiled with; `include/vcodec_abi.h`
carries them with static asserts.

### 2.1 `VCODEC_DRV_CMD_T`, 20 bytes — the element of a register program

`hal_api.h:121-127`.  `eHalCmdProc` walks records at `0x8da4 add.w r4,r2,#20`
with the fields at `[r4-0x14]` … `[r4-4]`:

| offset | field | meaning |
|---|---|---|
| 0x00 | `eCmd` | 0 .. 13, section 3; 14 ends the array |
| 0x04 | `u4Addr` | register address, or a physical address for sysram |
| 0x08 | `u4Offset` | byte offset inside the addressed window |
| 0x0c | `u4Value` | value to write, or the value read back |
| 0x10 | `u4Mask` | used by case 6 only |

### 2.2 `HAL_HANDLE_T`, 200 bytes — one decoder instance (`hal.md` section 2)

| offset | field | note |
|---|---|---|
| 0x00 | `i4Fd` | `/dev/Vcodec` fd of this instance |
| 0x08 | `rMem` | `VAL_MEMORY_T` of the 200-byte handle itself |
| 0x60 + 4·g | `mmap[g]` | 13 register windows, section 2.4 |
| 0xa4 | `eDriverType` | 0 = decoder, copied from `eValInit`'s argument |
| 0xa8 | `i4Timeout` | 50, written by `eHalInit` |
| 0xac | `i4FrameCount` | |
| 0xb0 | `pfOutParam` | never used, see section 3.9 |
| 0xb4 | `i4Profiling` | |
| 0xb8 | `i4HwTime` | |
| 0xc8 | — | 200 is the size `eHalInit` allocates (`0x87xx movs r1,#0xc8`) |

### 2.3 `VAL_MEMORY_T`, 88 bytes (`val_types_public.h:301-345`)

The blob's own size is proven twice: `eVideoMemAlloc` rejects any parameter size
other than `0x58` (`0x4fa0 cmp r1,#0x58`) and copies twelve word-sized fields at
0, 8, 16, 24, 32, 40, 48, 56, 60, 64, 72, 80.  The kernel's `COMPAT_VAL_MEMORY_T`
(`videocodec_kernel_driver_D1.c:1884-1950`) describes 48 bytes instead — that is
a different structure, see `AUDIT.md` section 2.  H.264 decode uses two fields of
it: `pvAlignMemVa` at +0x28 and `i4IonShareFd` at +0x3c… in practice the callers
read only +16 (`pvMemVa`) and +40 (`pvAlignMemVa`); everything else is the
library's own bookkeeping (`mem.md` section 4).

### 2.4 The thirteen register windows (`eHalInit`, 0x86e4)

Each slot is `mmap64(NULL, len, PROT_READ|PROT_WRITE, MAP_SHARED, fd, phys)`:

| group | phys | len | mmap instruction |
|---|---|---|---|
| 0 | 0x16000000 | 0x100 | 0x87bc |
| 1 | 0x16020000 | 0x200 | 0x87f0 |
| 2 | 0x16021000 | 0x400 | 0x8828 |
| 3 | 0x16021000 | 0x1000 | 0x8858 |
| 4 | 0x16022000 | 0x1000 | 0x888c |
| 5 | 0x16023000 | 0x1000 | 0x88c0 |
| 6 | 0x16024000 | 0x300 | 0x88f8 |
| 7 | 0x16028000 | 0x1000 | 0x892a |
| 8 | 0x16024000 | 0x1000 | 0x895c |
| 9 | 0x16025000 | 0x1000 | 0x8994 |
| 10 | 0x16026000 | 0x1000 | 0x89cc |
| 11 | 0x16027000 | 0x1000 | 0x8a08 |
| 12 | 0x16027000 | 0x1000 | 0x8a3c |

A failed `mmap` zeroes the slot and logs (`0x87c4`, `0x87ce`); later code does
not check for that, so a NULL window is a crash waiting for a missing mapping.

### 2.5 `VAL_HW_LOCK_T`, 32 bytes; `VAL_ISR_T`, 96 bytes; `VAL_POWER_T`, 24 bytes

`val_types_public.h:422`, `:401`; `val_types_private.h:126`.  `eHalCmdProc`
builds the lock and ISR structures on the stack at `sp+0x38` and `sp+0x58` and
does not initialise every field of them before the ioctl — see section 3.9.

### 2.6 The bit reader handle, 184 bytes

`bits_api.h`'s `VBITS_HANDLE_T` as the compiled code uses it (`bits.md` section
1): the caller passes `*a_phBitsHandle`, and `eBufInit` fills a buffer pointer,
a bit counter and a 32-bit cache.  The replacement keeps exactly those offsets,
which the differential test `tests/util_t.c bits` proves by comparing the
values both libraries produce.

## 3. `eHalCmdProc`: device nodes, ioctls, order

Signature: `VAL_RESULT_T eHalCmdProc(VAL_HANDLE_T a_hHalHandle, HAL_CMD_T
a_eHalCmd, VCODEC_DRV_CMD_T *a_pCmd, void *a_pvOutParam)`.

### 3.1 Return values

Only `0` (`VAL_RESULT_NO_ERROR`) and `2` (`VAL_RESULT_INVALID_PARAMETER`); the
top-level dispatch is at `0x8d92`: `a_eHalCmd == 0` runs the program, `1` and `2`
return 0 without doing anything (`HAL_CMD_SET_POWER`/`SET_ISR` are stubs), 3 and
above return 2.

### 3.2 Records

`eCmd == 14` (`END_CMD`) ends the array; the return value of the whole call is
then 0 unless a case below returned 2 earlier.  Records are 20 bytes apart
(`0x8da4`), the jump table is at `0x8db8` (15 entries).

### 3.3 The cases

| `eCmd` | name (`hal_api.h:87-103`) | offset | what happens |
|---|---|---|---|
| 0 | ENABLE_HW | 0x8dfc | writes a bit, then `eVideoLockHW` |
| 1 | DISABLE_HW | 0x8e46 | `eVideoUnLockHW` |
| 2 | WRITE_REG | 0x8f14 | `mmap[group][(addr+0x800)>>2] = value` |
| 3 | READ_REG | 0x9064 | the same read back into `u4Value` |
| 4 | WRITE_SYSRAM | 0x91dc | write one word into the sysram window |
| 5 | READ_SYSRAM | 0x91e6 | read one word back |
| 6 | MASTER_WRITE | 0x91f4 | read-modify-write with `u4Mask` |
| 7 | WRITE_SYSRAM_RANGE | 0x95a8 | returns 2: not implemented |
| 8 | READ_SYSRAM_RANGE | 0x95a8 | returns 2 |
| 9 | SETUP_ISR | 0x95a8 | returns 2 |
| 10 | WAIT_ISR | 0x93d2 | `WaitISR(&VAL_ISR_T)` |
| 11 | TIMEOUT | 0x95a0 | stores `u4Value` at handle+0xa8 |
| 12 | MB | 0x93c6 | raw `ioctl(handle->fd, VCODEC_MB, NULL)` |
| 13 | POLL_REG_STATUS | 0x94ba | reads until `(*value & mask) != 0`, at most 10001 times |

### 3.4 Address → window

`TransToMMGRoup(uint32_t phys)` at 0x8634 (168 bytes) is a 13-way compare chain
returning 0..12; the replacement uses a table with the same result.  Then
`index = (offset) >> 2` and `address = handle->mmap[group] + 4*index`.

### 3.5 The `+0x800` adjustment

Three register addresses are not inside their group's window at their offset but
at +0x800: 0x16021800 (group 3), 0x16026800 (group 10), 0x16027800 (group 12).
Cases 2, 3, 6 and 13 add 0x800 to the *offset* for the first two
(`0x8f3c`, `0x908c`, `0x921e`, `0x94e8`); `eHalGetMMAP` adds it to the *base* for
all three (`0x8d74`).  The asymmetry is in the blob and is reproduced.

### 3.6 Device nodes and ioctls

`open("/dev/Vcodec", O_RDWR)` happens in `eHalInit` (per instance) and in
`eValInit` (once, library-global).  Ioctl numbers are `_IOW('M', nr, unsigned
int)` (`videocodec_kernel_driver.h:4,19,20,47,52`):

| ioctl | number | issued from | fd |
|---|---|---|---|
| `VCODEC_LOCKHW` | 0x40044d0d | `eVideoLockHW`, 0x552a | global |
| `VCODEC_UNLOCKHW` | 0x40044d33 | `eVideoUnLockHW`, 0x5582 | global |
| `VCODEC_WAITISR` | 0x40044d0b | `WaitISR`, 0x54d2 | global |
| `VCODEC_MB` | 0x40044d34 | case 12, 0x93cc | instance |
| `VCODEC_INC_PWR` | 0x40044d27 | `eHalHwPowerCtrl` | global |
| `VCODEC_DEC_PWR` | 0x40044d28 | `eHalHwPowerCtrl` | global |
| `VCODEC_INC_DEC_EMI` | 0x40044d17 | `eValInit`, 0x62xx | global |
| `VCODEC_DEC_DEC_EMI` | 0x40044d18 | `eValDeInit` | global |

The three that `eHalCmdProc` reaches use the **library-global** fd from
`eValInit`, not the instance's fd: a register program from two instances shares
one lock.  That is a property of the blob, reproduced deliberately.

### 3.7 Files, sockets, properties, threads

No files besides `/dev/Vcodec`, no sockets, no threads of its own.  One property
is read, once, in `eHalInit`: `property_get("mtk.vdec.regdump", buf, "0")`
(`0x8b6c`, strings at 0xdb45 and 0xca98) — a debug register dump, off by
default; the replacement does not implement it.

### 3.8 Start-up order

Client calls, in order: `eValInit(&eDriverType)` → `eHalInit(a_phHandle, &fd?)`
→ register programs → `eHalDeInit` → `eValDeInit`.  `eHalInit` allocates the
200-byte handle with `eVideoMemAlloc`, memsets it, copies the driver type, opens
the device, maps the windows in group order 0..12; the vector encoder's window
13 (0x17002000) is mapped separately and closed separately.  `eHalDeInit` unmaps
0..12, closes the instance fd, unmaps 13, closes the vector fd, frees the handle
(`hal.md` section 3).  Any mmap failure returns 3; an open failure returns 1.

### 3.9 Error paths and uninitialised data

* `mmap[group] == NULL` is never checked (section 2.4).
* `a_pvOutParam` is never written (`0x8dae` is a literal load): the function
  cannot return data through it.
* The `VAL_HW_LOCK_T` at `sp+0x38` and the `VAL_ISR_T` at `sp+0x58` are partly
  uninitialised before their ioctl (`cmdproc.md` section 8).  The kernel copies
  them in and ignores the fields in question, so this is observable only in the
  ioctl argument bytes; the tests compare those bytes and the replacement
  zeroes the structures instead — a deliberate difference, `NOTES.md`.
* `WaitISR` maps errno −1/−2 to `VAL_RESULT_ISR_TIMEOUT` (5, `0x54d6`);
  `eVideoLockHW` returns 0 or 6; `eVideoUnLockHW` returns 0 on every path.

## 4. Register groups used by H.264 decode

Named from the kernel headers
`drivers/misc/mediatek/videocodec/include/vdec/hal_api.h` and
`.../vdec/h264_dec/h264_hal.h`; the group number is the `TransToMMGRoup` result.

| window | name | H.264 use |
|---|---|---|
| 0 | VDEC_SYS | reset handshake, clock and fetch-ok status |
| 1 | VDEC_MISC | interrupt status and enable, idle status at +0x104 |
| 2/3 | VDEC_VLD | slice bit reader, picture parameters |
| 4 | VDEC_AVCVLD | AVC-specific slice parameters |
| 5 | VDEC_VLD2 | second VLD bank (dual core paths) |
| 6/8 | VDEC_MISC2 | codec selection and work buffers |
| 10 | VDEC_VLD3 | reference picture list registers |

The open driver's register program is the specification of what is written where
and why; this component only requires that the utility maps the windows the
program addresses.

## 5. The bit reader (`eBuf*`)

### 5.1 Buffer ownership

`eBufInit` takes a caller buffer; the handle is allocated by the caller
(`*a_phBitsHandle`) and its memory is the caller's.  The stock library never
allocates bit-reader memory of its own, which is why the tests compare the bit
reader without the ION log (`run.sh`, "nolog").

### 5.2 Reading

`eBufGetBits(h, n)` = `(Cur32Bits << off) >> (32 - n)` masked to n bits
(`0x7db4`); a read refills the 32-bit cache from the buffer with
`eBufNextBits`'s rules.  `eBufNextBits` crosses the buffer end at
`(nBitCnt + room) >> 3`, but its tail path uses `nBitCnt >> 3` — a quirk of the
blob, reproduced and covered by the `bits-rbsp_*` cases.

### 5.3 Golomb

`eBufGetUEGolomb` returns the codeNum, unbounded: at the end of the buffer the
blob treats the missing bits as ones, so the value depends on its own state
whenever the code crosses the buffer end.  Those values are **not** reproduced
(the replacement stops at the end of the buffer) and the differential test
compares Golomb values only for inputs whose one bits are inside the buffer.
`eBufGetSEGolomb` maps the codeNum with the parity rule (`0 → 0`, `1 → 1`,
`2 → -1`, `3 → 2`, …).

### 5.4 What is not implemented

Formats 6 (MPEG-4/DivX), 25 and 29 are refused, `eBufInitBS` (which takes the
bitstream from a hardware buffer instead of a caller's memory) is not
implemented, and the "bypass" read mode is not implemented.  No `H264_*`
function in the stock driver calls `eBuf*` at all: the closed H.264 parser uses
its own bit reader inside `libvcodecdrv.so` (its header declares no such import),
which is why the differential test for the bit reader runs through `util_t`
rather than through a decode.

## 6. Memory

### 6.1 `eVideoMemAlloc` (0x4f9c)

Accepts types 0..2 (`VAL_MEM_TYPE_FOR_SW`, `_HW_CACHEABLE`,
`_HW_CACHEABLE_MCI`); type 3 and 4 fall to a non-cacheable path the blob
allocates through the kernel's legacy allocator and the replacement refuses
(`SPEC.md` 6.4 in `mem.md`).  The ION path is: `mt_ion_open("val_public")`,
`ion_alloc_mm(fd, size, align, 3)`, `ion_share`, `ion_mmap`, then
`ion_custom_ioctl(ION_MM_CONFIG, module 7)` and `ION_CUSTOM_IOCTL_SYS_GET_PHYS`.

### 6.2 `eVideoMemSet` / `Cpy` / `Cmp`

Plain memory operations on the 88-byte descriptor; `eVideoMemCmp` returns 0
always in the blob (both in `+16` and through the cached pointer), reproduced.

### 6.3 Cache maintenance

`eVideoFlushCache` / `eVideoInvalidateCache` go through M4U on the stock library;
the replacement's are explicit no-ops, listed in `NOTES.md` as a gap, and the
tests exclude M4U traffic (`model:` lines) from the comparison for that reason.

### 6.4 `eVideoSetParam`

Only the HEVC path calls it in the stock driver; the replacement refuses
everything (returns `VAL_RESULT_INVALID_PARAMETER`), which is what the open
driver expects for H.264.

## 7. The open driver: `libvcodecdrv` for H.264

The stock `libvcodecdrv.so` is one library with a driver per codec (MPEG-4,
H.263, MPEG-2, VP8/VP9, HEVC, H.264) behind the nine `eVDecDrv*` entries.  This
component implements the H.264 path of it (`src/drv/`) and leaves the rest to the
stock library, which therefore stays on the device (`component.mk`).

### 7.1 The interface

`vdec_drv_if_public.h:702-820`, copied into `include/vdec_drv.h`:

| entry | state | behaviour |
|---|---|---|
| `eVDecDrvCreate` | implemented | accepts `VDEC_DRV_VIDEO_FORMAT_H264` (1<<8) and nothing else; opens an ION client (`mt_ion_open("val_public")`) and allocates the 840-byte block the stock driver allocates first, so the ION handles and MVAs of the following allocations are the same |
| `eVDecDrvInit` | implemented | opens `/dev/Vcodec` twice (one fd for the ioctls, one for the window mappings), sends `VCODEC_INC_PWR_USER` and `VCODEC_INC_DEC_EMI_USER`, allocates the 200-byte lock handle, maps the thirteen windows (2.4), parses the SPS/PPS out of `ringbuf->rBase`, allocates the hardware's buffers (7.2) and fills `VDEC_DRV_SEQINFO_T` |
| `eVDecDrvDecode` | implemented | walks the NAL units in `ringbuf->rBase`; parameter sets update the sequence, a VCL NAL starts or extends a picture, and a picture is programmed on the call *after* the one that queued it.  A NULL or empty ring buffer flushes the queued picture |
| `eVDecDrvDecodeEx` | implemented | calls `eVDecDrvDecode`; the fourth argument is unused on this path |
| `eVDecDrvDeInit` | implemented | discards a queued picture, frees the buffers in the order the stock driver frees them, unmaps the windows, frees the lock handle, sends `VCODEC_DEC_DEC_EMI_USER` and `VCODEC_DEC_PWR_USER`, closes both fds |
| `eVDecDrvRelease` | implemented | frees the 840-byte block, closes the ION client, frees the state |
| `eVDecDrvQueryCapability`, `eVDecDrvGetParam`, `eVDecDrvSetParam` | **stub** | return `VDEC_DRV_MRESULT_FAIL`.  The component does not call them; a caller that wants the stock profile/level tables or the H.264 frame-packing parameter gets a refusal instead of a guess |

`readelf --dyn-syms` on the built library shows the nine entries with default
visibility and nothing else (`-fvisibility=hidden`; the prototypes in
`include/vdec_drv.h` carry the visibility attribute the stock library has).

### 7.2 The buffers

All of them are ION, cached with manual cache management (flags 3 =
`ION_FLAG_CACHED | ION_FLAG_CACHED_NEEDS_SYNC`,
`drivers/staging/android/uapi/ion.h:59-63`), reached by the hardware through M4U
(`ION_MM_CONFIG_BUFFER` with `eModuleID` 7, section 6.1).  The allocator is
`src/drv/vdec_ion.c`, which the component's picture buffers use too.  Sizes and alignments
are the ones the stock driver asks for, in that order:

| buffer | size | alignment | use |
|---|---|---|---|
| handle | 840 | 1 | the stock driver's private allocation; kept so the MVA order matches |
| lock | 200 | 1 | `VAL_HW_LOCK_T.pvHandle` for lock, wait and unlock (3.6) |
| small-buffer table | 32768 | 1024 | AVCMV reference tables |
| reference buffers | 17 × `small_size` | 4096 | one per DPB slot: `small_size = (width_mbs × aligned_mbs + 8) × 64`, `aligned_mbs = ceil(height/32)×2` |
| coefficient buffer | 122880 | 2048 | MC scratch |
| MV buffer | 61440 | 2048 | MC scratch |
| work buffers | 2 × 3145728 | 64 | the bitstream the hardware reads (7.6) |

`small_size` for 64x64 is 1536 bytes and for 1920x1088 26112; the 17 slots are
more than any level allows, and the allocator picks them per picture (7.5).

### 7.3 The ring buffer and the access unit

`VDEC_DRV_RINGBUF_T` is 56 bytes, not 48: the TEE-extended unions make
`u4Read`/`u4Write` 8-byte slots, so they sit at 0x18 and 0x20
(`vdec_drv_if_public.h:431-444`; `include/vdec_drv.h` asserts both offsets).
The driver reads `rBase` (VA and size) and nothing else: it parses the access
unit the caller filled, one per call.  `u4Read`, `u4Write` and `u4InputFlag` are
left to the caller; the stock library's ring-pointer arithmetic is not modelled.

Correction to round 1 of this component: the header then described a 48-byte
ring buffer with 4-byte read/write pointers.  No test distinguished the two,
because the stock driver in this harness never uses the ring pointers; the
kernel header is what settles it.

### 7.4 The parser

`src/drv/h264_parse.c` reads the RBSP of SPS, PPS and the slice header up to the
first macroblock (ITU-T H.264 clause 7.3): the fields the register program
writes and the ones that size the picture buffer, and nothing else.  The
macroblock layer is not parsed; the hardware reads it.

Covered: profile/level, chroma format and bit depths, frame/field flags, the
cropping window, the VUI bitstream-restriction fields, the scaling lists (skipped
by size), HRD (skipped), the reference-index and weighted-prediction syntax, the
memory-management control operations, and picture order count types 0, 1 and 2.

The VUI is optional metadata and some encoders write a truncated or nonsensical
one; the picture still decodes, and the stock library accepts such a stream.  So
the parse fails only if the mandatory part fails (through the cropping window),
and the two VUI values this driver uses — `bitstream_restriction_flag`'s
`max_dec_frame_buffering` and `max_num_reorder_frames` — are dropped when the
tail does not parse.  One stream in the tests (`NOTES.md` section 4) needs this:
its VUI claims two HRD parameter blocks and then runs out of bits.

Not covered: separate colour planes, SP/SI slices, and any use of the
`delta_pic_order` fields for field pictures — all parsed, none programmed
specially (7.9).

### 7.5 Picture order, the DPB and the picture slots

`h264_compute_poc` implements the three picture order count types.  The DPB size
is `min(16, max(level's MaxDpbMbs / picture MBs, max_num_ref_frames))`, raised to
`max_dec_frame_buffering` when the VUI declares one.  The slot allocator picks
the lowest free slot of `dpb_size + 1`, and when all are live it frees the oldest
picture that is not in the reference list.

The reference bookkeeping keeps at most `max_num_ref_frames` entries, newest
first, honours the IDR long-term flag and MMCO operation 1; the other MMCO
operations are parsed and ignored (7.9).  Two orderings are built per picture
because the hardware is given lists rather than commands: the P list by
`PicNum` (descending, short-term first) and the B lists by POC (past before
future for the first, the mirror for the second).

This allocator is an empirical model of the stock driver's `AllocateFBuf`: it
reproduces the stock picture-slot choice on every stream in `tests/` and the
streams listed in `NOTES.md`, and a different reordering or DPB configuration is
unknown.

### 7.6 The work buffer

The VCL NAL units of the picture are copied into the first work buffer exactly as
they arrived, followed by a five-byte access unit delimiter (`00 00 00 01 09`).
The hardware reads the slice from there: `VLD+0xb4`/`+0xb8` are the buffer's MVA
shifted right by 6, `VLD+0x110` its end, and `VLD+0xb0` the start the barrel
shifter begins at.  The bytes after the delimiter are left as they were, as the
stock driver leaves them.

### 7.7 The register program

One fixed sequence per picture, written through the mapped windows (2.4) under
the hardware lock: reset (`write_hw_reset`, sixteen writes), the bit reader
(`write_barrel_shifter`, twenty-one), the reference tables, the sequence and
slice parameters, the output addressing, and two writes that start the decoder,
then `VCODEC_WAITISR`.  The registers, with what each carries:

| window | offsets | contents |
|---|---|---|
| SYS | 0x00, 0x18 | reset and the fetch-ok pattern the hardware answers |
| MISC | 0x00, 0x04, 0xc8, 0xcc, 0xec, 0xf0, 0x160, 0x178, 0x28, 0x3c, 0x40, 0x54, 0x58 | reset, the BWC configuration, the weighted-prediction switch, the picture buffer's luma and chroma base, the small-buffer range |
| VLD | 0x108, 0x110, 0xb0, 0xb4, 0xb8, 0xc0, 0xcc, 0x8c | reset, the work buffer and the barrel shifter |
| VLD_TOP (+0x800) | 0x50, 0x54, 0x58, 0x68, 0x6c, 0x70, 0x28 | picture geometry, error concealment, the small-buffer table |
| MC | 0x24, 0x90, 0x208, 0x20c, 0x220, 0x224, 0x228, 0x22c, 0x238, 0x250, 0x260, 0x264, 0x3dc, 0x45c, 0x4dc, 0x560, 0x564, 0x568, 0x56c, 0x5e4, 0x768, 0x850, 0x854, 0x858, 0x980, 0xa20, 0xa24 | the output picture and its geometry, the reference tables (32 and 64 entries), the MC scratch buffers |
| AVC_VLD | 0x84, 0x88, 0x8c, 0x90, 0x94, 0x98, 0x9c, 0xa0, 0xa4, 0xa8, 0xf0, 0x128, 0x1a8, 0x228, 0x22c, 0x230, 0x234, 0x238, 0x280, 0x28c, 0x2c8, 0x2d0, 0x2d4, 0x2d8 | the H.264 syntax: SPS word (0x88), PPS words (0x90, 0x94), slice control (0x98, 0x9c), frame-num wrap (0xa0, 0xa4), the P/B lists (0xa8, 0x128, 0x1a8), CABAC (0x234), the start and the interrupt |
| AVC_MV | 0x00-0x7c, 0x80-0x1c4, 0x200, 0x204, 0x208, 0x20c, 0x220 | the reference slot numbers and picture order counts per list entry |

`src/drv/h264_pic.c` holds the sequence; the value encoders above it fold the
SPS (`0x88`), the PPS (`0x90`, `0x94`) and the slice header (`0x98`, `0x9c`) into
single words.  Which bit carries which syntax element was read out of the stock
driver's own writes; the tests compare the whole program, register by register,
against the stock library for every stream (section 8.4 of `NOTES.md`).

### 7.8 Files, threads, properties

The driver opens `/dev/Vcodec` twice and the ION client once, and touches no
other node, file, socket or property.  It starts no thread: the caller decides
where the ioctls run.  Power is taken in `Init` and released in `DeInit`; the
interrupt is waited for with a 200 ms timeout (`VCODEC_WAITISR.u4TimeoutMs`), the
stock value.

### 7.9 What the driver does not implement

* Every format but H.264: `Create` fails.  A caller that hands it MPEG-4 gets a
  refusal, not a decoder that produces nothing.
* MMCO operations 2, 3, 4 and 6 (parsed, the reference list is not changed),
  long-term references with a non-zero index or POC, weighted prediction with
  explicit tables (`weighted_bipred_idc` 1 for B slices is signalled, the tables
  are not), reference-list reordering commands (the lists are built from the
  default order), field and MBAFF pictures, SP/SI slices, and scaling matrices.
* `eVDecDrvQueryCapability`, `GetParam` and `SetParam` (7.1).

## 8. The component: c2.mtkoss.avc.decoder

### 8.1 Component traits

Name `c2.mtkoss.avc.decoder`, kind `KIND_DECODER`, domain `DOMAIN_VIDEO`, media
type `video/avc`, rank 0 (`src/c2/MtkossStore.cpp`).  The store registers it over
hwbinder as `android.hardware.media.c2@1.1::IComponentStore/mtkoss`
(`configs/manifest_media_c2_mtkoss.xml`), and the framework's Codec2 client
enumerates every registered store
(`frameworks/av/media/codec2/hidl/client/client.cpp:858`), so no framework change
is needed.

### 8.2 Interface

Parameters (`src/c2/C2MtkossAvcDec.cpp`): picture size 2..1920x1088;
max picture size; profile/level; max input buffer size; output pixel format
`HAL_PIXEL_FORMAT_YV12`, const; coded colour info 4:2:0; output delay 1.

### 8.3 Access units and the ring buffer

One `C2Work` buffer carries one access unit (Annex B, start codes included).
The component copies it into an ION buffer and hands it to the driver through
`VDEC_DRV_RINGBUF_T` (`vdec_drv_if_public.h:431-444`) with `u4Read`/`u4Write` as
virtual addresses, `u4Timestamp` from the work item.  The driver finishes a
picture on the call *after* the one that queued it, so the component keeps the
fed work items in a queue and finishes the one whose timestamp the driver
reports; flush feeds an empty access unit to push the last picture out.

### 8.4 Output

`VDEC_DRV_FRAMEBUF_T` (`vdec_drv_if_public.h:461-495`) carries the picture
buffer and comes back with `u4DispWidth`, `u4DispHeight` and `u4DispPitch`.  The
component copies the luma plane and de-interleaves the chroma into a gralloc
buffer of format YV12 (`components/graphics/gralloc/gralloc.c:83-93,659-666` —
NV12 is not in this gralloc's list, NV21 and YV12 are).  The layout the hardware
writes is *not* part of the driver interface: see `NOTES.md`.

### 8.5 Error paths

No driver handle when a work item arrives: `C2_NO_INIT`.  Driver refusal of an
access unit: the work item fails with `C2_BAD_VALUE` and the component records
that it is in error, so later work items fail rather than decode from a broken
state.  No output buffer from the pool: the work item fails with the pool's
status.

## 9. Files installed

Installed by default; nothing stock is replaced by these:

| file | what |
|---|---|
| `/system/bin/android.hardware.media.c2@1.1-service.mtkoss` | the Codec2 service, with the open driver (section 7) linked into it |
| `/system/etc/media_codecs_mtkoss.xml` | the component list fragment |
| `/system/etc/init/init.mtkoss.c2.rc` | the service definition (`class hal`, `user mediacodec`, `group camera`) |
| `/system/etc/seccomp_policy/android.hardware.media.c2@1.1-mtkoss-seccomp-policy` | the policy the service enters with `SetUpMinijail` |
| `/vendor/etc/vintf/manifest/manifest_media_c2_mtkoss.xml` | the HIDL declaration, in the device manifest (NOTES.md 2.2) |

Installed only with `MTKOSS_VDEC_REPLACE_VCODEC=1` in the product makefile
(`component.mk`), for a device that drops the whole closed video stack:

| file | what |
|---|---|
| `/system/lib/libvcodecdrv.so` | section 7 as a drop-in replacement for the stock library; H.264 only |
| `/system/lib/libvcodec_utility.so` | sections 1-6, the command engine and bit reader the stock driver calls; H.264 only |
