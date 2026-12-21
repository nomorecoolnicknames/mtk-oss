# jpeg — specification

What the closed JPEG stack of the Ctyon CT07 does with the kernel, and what this component
replaces. Kernel references are `file:line` in the MediaTek 3.18 tree
(`drivers/misc/mediatek/jpeg/v2/`); binary references are `library+0xADDR`, read from the phone's
own `system/lib/libJpgEncPipe.so` (identical in the stock Android 6 tree and the LineageOS 16
tree, md5 558dd773…). Uncertain statements say so.

- The ABI values are in `platform/mt6735-k3.18/jpeg.h`, one line per value with its source.
- What is implemented today, and what is not, is in `NOTES.md`.
- The emulated kernel used by the tests is checked against the kernel source in `AUDIT.md`.

## 1. The node and the driver's state model

`/proc/mtk_jpeg` is a proc node, not a char device (`proc_create("mtk_jpeg", …)`,
jpeg_drv.c:1357; name at :100). There is no mmap and no data read (`jpeg_read`,
jpeg_drv.c:1193-1197, returns 0). Everything happens through ioctls on a descriptor opened
read-only or read-write; the driver never looks at the open flags.

Two pieces of state gate every command:

- a **per-descriptor word** in `file->private_data`, allocated by `jpeg_open`
  (jpeg_drv.c:1176-1197) and set to `JPEG_ENC_PROCESS` (2) by a successful encoder INIT
  (:730-737) or `JPEG_DEC_PROCESS` (1) by a decoder INIT (:460-465);
- a **global `enc_status`** (jpeg_drv.c:163) that makes the encoder single-user: INIT returns
  `-EBUSY` while another descriptor holds it (:381-400), and CONFIG/START/WAIT/DEINIT answer
  `-EFAULT` when it is 0 (:757-761, :859-863, :873-877, :951-955).

`close` is not neutral: `jpeg_flush` (jpeg_drv.c:1208-1232) deinitialises the encoder if the
descriptor still holds `JPEG_ENC_PROCESS` and the global is set. A client that closes without
DEINIT still powers the hardware down; a client that leaks the descriptor keeps the encoder busy
for everyone else.

## 2. The five encoder commands

The handler is `jpeg_enc_ioctl` (jpeg_drv.c:698-1021). All addresses in the configuration are
**physical**; the driver writes them into DMA registers unchanged.

| Command | Number (32-bit caller) | Semantics | Error paths |
|---|---|---|---|
| INIT | `0x0000780b` | takes the global lock, powers the encoder on, resets it (`jpeg_drv_enc_verify_state_and_reset`, jpeg_drv_enc.c:150-172) | `-EBUSY` if held |
| CONFIG | `0x4040780c` | copies the 64-byte `JPEG_ENC_DRV_IN` from the caller and programs the registers: image size, format, block count, strides, source and destination addresses, quality, restart interval, EXIF mode (jpeg_drv.c:750-851) | `-EFAULT` on status checks; `-EFAULT` if width/height exceed 16 bits, format has bits outside 0-3, `totalEncDU < 4`, a stride is misaligned, or `dstBufferSize < 624` (jpeg_drv_enc.c:202-269, :295-320, :351-375) |
| START | `0x0000780f` | sets the CTRL enable and interrupt-enable bits (jpeg_drv_enc.c:176-184) | `-EFAULT` on status checks |
| WAIT | `0xc010780d` | waits for the encode-done interrupt up to `timeout_ms` (converted to jiffies, jpeg_drv.c:906-916), then reports the file size (`DMA_ADDR0 - DST_ADDR0`, jpeg_drv_enc.c:434-436), a result code from the interrupt status bits (:439-455) and the cycle count, **through the three pointers inside the 16-byte compat block** (jpeg_drv.c:929-941) | `-EFAULT` on status checks or a bad user pointer |
| DEINIT | `0x0000780e` | drops the global lock, resets and powers off (jpeg_drv.c:943-958, :403-413) | `-EFAULT` on status checks |

Result codes through the WAIT result pointer: 0 = done, 1 = stall (the output buffer filled before
the image was complete), 2 = vcodec irq, 3 = no status bit (jpeg_drv_enc.c:439-455; bits at
jpeg_drv_reg.h:74-77). On a non-zero result the driver dumps its registers and warm-resets the
hardware (jpeg_drv.c:921-926).

Two driver behaviours a client must know:

- **Stride alignment is format-dependent.** For YUYV/YVYU (format 0/1) both strides must be
  32-byte aligned or CONFIG fails (jpeg_drv_enc.c:79-86); for NV12/NV21 only the 16-byte check of
  the individual setters applies (:295-320).
- **`totalEncDU` is sent minus one.** The stock library computes the DU count and stores
  `count - 1` (section 4); the driver only checks `>= 4` (jpeg_drv_enc.c:262-269). What the
  hardware does with the value is not visible from the kernel source.

### The compat layer

A 32-bit caller on this arm64 kernel reaches `compat_jpeg_ioctl` (jpeg_drv.c:1062-1145) first.
It follows the pointer-carrying WAIT block into a 64-bit copy on the user stack
(:1108-1128) and passes the pointer-free commands through unchanged. Commands it has no case for
answer `-ENOIOCTLCMD` (:1144): from 32-bit userspace `WARM_RESET`, `DUMP_REG` and `RW_REG`
(jpeg_drv.h:635-637) are unreachable, whatever number the caller computes.

## 3. The decoder (not implemented this round)

The same node carries the decoder commands (jpeg_drv.h:609-624): INIT `0x7801`, CONFIG, FLOW,
START `0x7804`, WAIT, DEINIT `0x7806`, plus RESET/BREAK/CHKSUM/RESUME/FLUSH_CMDQ. The decoder is
compiled into this kernel: the v2 Makefile adds `-DJPEG_DEC_DRIVER` unless
`CONFIG_ARCH_MT6735M=y`, and the phone's defconfig sets `CONFIG_MTK_PLATFORM="mt6735"` with no
`CONFIG_ARCH_MT6735M` (ct07_go_defconfig:178), so the `#ifdef JPEG_DEC_DRIVER` blocks in
jpeg_drv.c are live. The stock decoder library is `libJpgDecPipe.so` (C API `jpegDecStart`,
`jpegDecUnlock`, … plus the `JpgDecHal`/`ImgCdpPipe` classes). This component does not implement
the decode direction yet; `NOTES.md` records what is missing. The CONFIG size field depends on
`sizeof(JPEG_DEC_DRV_IN)` as the caller's header computes it and has not been verified against
this kernel.

## 4. The stock encoder library's C API

`libJpgEncPipe.so` exports five plain C functions (plus the `JpgEncHal` C++ class and the
`imgMmu_*`/`imgIon_*` helpers, which do the VA→PA conversion the C API does not do). They are the
interface the closed camera stack (`libcam.iopipe.so`'s `IJpegCodecBridge`, `libcam.camadapter.so`,
`libfeatureio.so`, `libcam.client.so` — all found by scanning the phone's `system/lib` for the
`libJpgEncPipe.so` NEEDED entry and dlopen strings) uses, and this component exports the same five
so the replacement is a drop-in.

| Function | Address | Behaviour |
|---|---|---|
| `int jpegEncLockEncoder(int *fd)` | 0x37bc | `open("/proc/mtk_jpeg", O_RDONLY)` (0x37ca), `ioctl(fd, 0x780b)` INIT (0x37e8); on success stores the fd through the pointer (0x37ce) **and into a file-scope global** (0x3808-0x3810), returns 0; on failure closes, sets `*fd = -1`, returns 1 |
| `int jpegEncUnlockEncoder(int fd)` | 0x3824 | `ioctl(fd, 0x780e)` DEINIT (0x382c), then `close(fd)` (0x3844); returns 0. On a DEINIT failure it logs and returns 1 **without closing** (0x3834-0x3840) — the descriptor leaks |
| `int jpegEncConfigEncoder(int fd, JPEG_ENC_HAL_IN in)` | 0x3850 | refuses (returns 1) unless `fd` equals the global stored by lock (0x386a-0x3872); builds the 64-byte `JPEG_ENC_DRV_IN` on its stack (memset at 0x3880) and issues `ioctl(fd, 0x4040780c, &cfg)` (0x399c); returns 0, or 1 if the ioctl failed |
| `int jpegEncStart(int fd)` | 0x39c8 | same global-fd check; `ioctl(fd, 0x780f)` (0x39d8); returns 0/1 |
| `int jpegEncWaitIRQ(int fd, long timeout_ms, unsigned *fileSize, JPEG_ENC_RESULT_ENUM *result)` | 0x39ec | same global-fd check; builds the 16-byte compat WAIT block `{timeout, &fileSize_slot, &result_slot, &cycle_slot}` at 0x3a02-0x3a12 and issues `ioctl(fd, 0xc010780d, block)` (0x3a14); copies the file size out (0x3a1c-0x3a1e) and maps the result code: 0 → `*result = 0`, 1 → 1, 2 → 2, anything larger leaves `*result` untouched (0x3a20-0x3a32); returns the ioctl's status |

### `JPEG_ENC_HAL_IN`, 44 bytes

The struct is passed **by value** (the mangled name carries `15JPEG_ENC_HAL_IN`); the config
function rebuilds it contiguously at `sp+124` from the argument registers and the stack
(0x385a-0x385e). Each field's destination in the 64-byte kernel block was read off the stores:

| Offset | Type | Meaning | Lands in kernel block |
|---|---|---|---|
| +0 | u32 | destination buffer, physical | `& ~0xF` → +0 (DST_ADDR0); `& 0xF` → +60 (BYTE_OFFSET_MASK) |
| +4 | u32 | destination size | +4 |
| +8 | u32 | width | +8 |
| +12 | u32 | height | +12 |
| +16 | u32 | restart interval | +32 |
| +20 | u32 | memory stride | +48 |
| +24 | u32 | source luma, physical | +36 |
| +28 | u32 | source chroma, physical | +40 |
| +32 | u8 | enable EXIF | +16 (byte) |
| +36 | u32 | quality (enum index, section 2) | +20 |
| +40 | u32 | format 0=YUYV 1=YVYU 2=NV12 3=NV21 | +24 |

Two kernel-block fields are always zero (memset, never stored): +28 `disableGMC` and +56
`dstBufAddrOffset`; +17 `allocBuffer` is never set either.

Two fields are **derived** by the library, not taken from the caller (0x38ba-0x3944), with
`isNV = format ∈ {2,3}`:

- `imgStride` (kernel +44): NV → `(((width+1) & ~1) + 15) & ~15`; YUYV/YVYU →
  `((((width+1) & ~1) * 2) + 31) & ~31`;
- `totalEncDU` (kernel +52): `ceil16(width)/16 * (alignedHeight >> (isNV ? 4 : 3)) * (isNV ? 6 : 4) - 1`,
  where `alignedHeight` is `(height+15) & ~15` for NV and `(height+7) & ~7` for YUYV/YVYU — i.e.
  MCUs per row × MCU rows × DUs per MCU (6 for 4:2:0, 4 for 4:2:2), minus one.

Both formulas were confirmed by execution, not only by reading: driving the stock library with
640×480 NV12 through the emulated kernel produced the exact 64 bytes the formulas predict
(`imgStride` 640, `totalEncDU` 7199 = 40×30×6−1, offset mask 3 for a destination ending in 3) —
see `tests/run.sh`, which repeats that comparison on every run.

### The software fallback inside the stock library

`JpgEncHal::onSwEncode` (0x2889) encodes through `libmtkjpeg.so`'s `jpeg_*_MTK` symbols when the
hardware path is unavailable or the format is unsupported (the log strings at
"JpgEncHal::unsupported format %d => force to use sw" etc.). `libmtkjpeg.so` is a libjpeg-turbo
derivative with renamed symbols **and an MTK-extended ABI**: its `jpeg_compress_struct` is 832
bytes, while every open jpeglib.h layout is smaller (376 bytes at `JPEG_LIB_VERSION` 62, 432 at
80, measured by compiling the Android 11 tree's headers for arm32). Calling it from open code
would require reversing that extended layout field by field; this component does not do that (see
`NOTES.md`), and its software path uses the platform `libjpeg` instead.

## 5. What this component implements

- `src/jpeg.c`: the five C functions above, byte-compatible in behaviour (same derived values,
  same global-fd rule, same return conventions), plus a convenience API for the camera HAL
  (`mtkoss_jpeg_encode_*`) that picks the hardware path when the node answers and falls back to
  software.
- `src/swcodec.c`: software encode (YUV → JPEG) and decode (JPEG → YUV/RGB) through the platform
  `libjpeg` (libjpeg-turbo in the Android 11 tree), used as the fallback and for the decode
  direction the hardware decoder would provide.
- The decoder commands of section 3 are **not** implemented; `NOTES.md` says what that costs.
