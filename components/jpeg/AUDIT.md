# AUDIT — the emulated kernel against the kernel source

Every answer `tests/emu.c` gives is checked here against the MediaTek 3.18 kernel source
(`drivers/misc/mediatek/jpeg/v2/`, tree `$MTKOSS_KERNEL_SRC`). A harness that answers what
the kernel never would proves nothing, so each row names the line that permits the answer. The
kernel is arm64 with `CONFIG_COMPAT=y` (ct07_go_defconfig:488), so a 32-bit caller always enters
through `compat_jpeg_ioctl` first.

| Emulated answer | Kernel source that permits it |
|---|---|
| `open("/proc/mtk_jpeg", any flags)` succeeds and gives a fresh status word of 0 | `jpeg_open` allocates the word and sets it to 0 without looking at the flags (jpeg_drv.c:1176-1197); the node is created at :1357 |
| INIT while another descriptor holds the encoder → `-EBUSY` | `jpeg_drv_enc_init` takes the spinlock and returns -EBUSY when `enc_status != 0` (jpeg_drv.c:381-400), called from the INIT case (:730-737) |
| INIT success → per-descriptor word becomes 2 | `*pStatus = JPEG_ENC_PROCESS` (:735-736); the constant is 2 (:106) |
| CONFIG/START/WAIT/DEINIT with word != 2 → `-EFAULT` | the checks at :752-754, :855-857, :869-871, :947-949 |
| CONFIG/START/WAIT/DEINIT with the global `enc_status` 0 → `-EFAULT`, and CONFIG clears the word | :757-761, :859-863, :873-877, :951-955 (`*pStatus = 0` on the CONFIG path) |
| CONFIG rejects width/height with bits above 16 | `jpeg_drv_enc_set_img_size` (jpeg_drv_enc.c:250-253), called from :763-770 via `jpeg_drv_enc_set_src_image` (:60-69); a 0 return makes the ioctl answer -EFAULT (:771-773) |
| CONFIG rejects format with bits outside 0-3 | `jpeg_drv_enc_set_encFormat` (:207-210) |
| CONFIG rejects `totalEncDU < 4` | `jpeg_drv_enc_set_blk_num` (:264-266) |
| CONFIG rejects YUYV/YVYU strides not 32-byte aligned | `jpeg_drv_enc_set_src_buf` (:79-86); the format values 0/1 are YUYV/YVYU (jpeg_drv_common.h:22-27) |
| CONFIG rejects either stride not 16-byte aligned | `jpeg_drv_enc_set_image_stride` (:311-314) and `jpeg_drv_enc_set_memory_stride` (:297-300) |
| CONFIG rejects `dstBufferSize < 624` | `jpeg_drv_enc_set_dst_buff` (:354-357) |
| CONFIG does **not** reject quality 8 or 0xC | `jpeg_drv_enc_set_quality` returns 0 for them (:235-237) but `jpeg_drv_enc_ctrl_cfg` ignores the return (:103), so the ioctl still answers 0 — the emu models this by not checking quality at all |
| CONFIG records the destination for WAIT | the driver writes `DST_ADDR0 = dst & ~0xF` (jpeg_drv_enc.c:368); WAIT computes the file size as `DMA_ADDR0 - DST_ADDR0` (:434-436), so the emu's register model keeps exactly those two values |
| WAIT reports fileSize / result / cycleCount **through the pointers in the 16-byte block** | the compat handler builds a 64-bit copy (jpeg_drv.c:1108-1128) and the native handler `copy_to_user`s through `enc_result.fileSize/.result/.cycleCount` (:929-941); the compat block layout is jpeg_drv.h:559-565 |
| WAIT with the DONE bit → result 0; STALL → 1; VCODEC_IRQ → 2; no bits → 3 | `jpeg_drv_enc_get_result` (jpeg_drv_enc.c:439-455); the bits are jpeg_drv_reg.h:74-77 |
| WAIT after a timeout still answers, with result 3 and the unmoved DMA address | `wait_event_interruptible_timeout`'s return is ignored (jpeg_drv.c:910-916) and the registers are read regardless (:918-926); with no interrupt status bits the result is 3 (:451-455) and the size is `DMA - DST` (:434-436), which is 0 until the hardware moves the DMA address |
| DEINIT success → global lock dropped, word cleared | :956-957 and `jpeg_drv_enc_deinit` (:403-413) |
| `close` on a descriptor still holding word 2 deinitialises the encoder | `jpeg_flush` (jpeg_drv.c:1208-1232): `*pStatus == JPEG_ENC_PROCESS && enc_status != 0` → `jpeg_drv_enc_deinit()` (:1219-1223) |
| Any other command number → `-ENOIOCTLCMD` | a 32-bit caller reaches `compat_jpeg_ioctl` (jpeg_drv.c:1062-1145), whose `default:` returns -ENOIOCTLCMD (:1144); the encoder commands the emu accepts are exactly the cases at :1132-1141 |
| The emu does not model register writes, power clocks or the interrupt itself | those happen inside the kernel (jpeg_drv_enc.c throughout) and are invisible to userspace; the only userspace-visible effects are the return codes and the three WAIT outputs, which is what the emu models |

## What the emu deliberately does not answer

- The decoder commands: the decoder is compiled in (v2/Makefile adds `-DJPEG_DEC_DRIVER` unless
  `CONFIG_ARCH_MT6735M`; the defconfig has no such symbol), but this component does not implement
  the decode direction, so no test drives it and the emu refuses those commands like the compat
  handler would refuse an unlisted one. When the decoder is implemented, its answers must be
  audited here first.
- `WARM_RESET`/`DUMP_REG`/`RW_REG`: unreachable from 32-bit userspace (compat_jpeg_ioctl has no
  case, jpeg_drv.c:1132-1144), so the emu's `-ENOIOCTLCMD` for them is the kernel's own answer.

## The stock library's own answers, checked the same way

The differential test compares the stock library against the replacement under this emu, so the
emu's fidelity is the foundation of that comparison. The stock library's *userspace* behaviour
(the derived `imgStride`/`totalEncDU`, the global-fd rule, the return conventions) is specified in
SPEC.md section 4 with the disassembly addresses, and confirmed by execution: the config bytes the
stock library sends match the formulas field for field (tests/run.sh re-checks this on every run
through the `encode` scenarios, whose traces carry the full 64-byte argument blocks).
