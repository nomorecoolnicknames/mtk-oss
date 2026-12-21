# venc: what this component replaces, and what it must do

Status: characterization complete for the H.264 path. This file records
what is proven about the stock H.264 encoder path on the CT07 (MT6737T,
kernel 3.18, stock Android 6 blobs), with the evidence for each claim.
Everything here was obtained by running the stock `libvcodecdrv.so`
under `qemu-arm` against an emulated kernel (`tests/probe/venc_emu.c`,
derived from `components/vdec/tests/emu.c`) and by reading its
disassembly; no phone was attached. The central finding (section 4b):
the hardware encoder is driven by closed firmware embedded in
`libvcodecdrv.so`, which sets what an open replacement can and cannot
do — see NOTES.md.

## 1. The blobs and which one is the hardware path

| file | role | evidence |
|---|---|---|
| `lib/libMtkOmxVenc.so` | OMX IL video encoder component | imports `eVEncDrv*` (UND symbols), dlopens `libvcodecdrv.so` (string in .rodata) |
| `lib/libvcodecdrv.so` | encoder/decoder driver wrapper **and** the H.264 **hardware** encoder driver | exports `eVEncDrv*`, `h264_enc_*`, `EncH264*`; contains the `H264_ConfigM4UPort` log strings (4 occurrences); see below |
| `lib/libh264enc_sb.ca7.so` | **software** H.264 encoder | imports only `VCodecMemCopy/MemSet/OALInit/Pthread_*/QueryMemType/SwitchMemType/BindingCore` — no lock, ISR, MMAP or HAL import; dlopen'd by `GetEncoderAPI` (libvcodecdrv.so 0xd48c) |
| `lib/libh264enc_sa.ca7.so` | **software** H.264 encoder (variant) | same import set as `_sb`; dlopen'd at libvcodecdrv.so 0xd4a0 |
| `lib/libmp4enc_sa.ca7.so` | software MPEG-4 encoder | `MP4SwEnc*` exports; no HW imports |
| `lib/libmp4enc_xa.ca7.so` | MPEG-4 encoder, hybrid variant | imports `VCodecLockHW/UnLockHW/MMAP/InitHWLock` (UND) — touches the hardware lock |
| `lib/libvp8enc_sa.ca7.so` | VP8 encoder | `VP8Encoder*` exports |
| `lib/libhevce_sb.ca7.android.so` | HEVC encoder | dlopen'd by `GetEncoderAPI` for format bit 8 (libvcodecdrv.so 0xd568) |
| `lib/libvcodec_utility.so` | VAL/HAL command engine, ION/M4U memory, power/lock/ISR | shared with the decoder; `components/vdec` already replaces part of it |
| `lib/libvcodec_oal.so` | OS abstraction layer (`VCodec*`) | shared with the decoder |

**Which is the hardware path on MT6737:** the hardware H.264 encoder driver
lives *inside* `libvcodecdrv.so` (`h264_enc_init` at 0x3295d, `h264_enc_encode`
at 0x32b65, `h264_enc_setParameter` at 0x32ea1, `h264_enc_deInit` at 0x33401)
— and, per section 4b, the encoding itself runs as closed firmware on the
engine's embedded core. `libh264enc_sb.ca7.so` and `libh264enc_sa.ca7.so`
are both pure software: they import no hardware-access function at all.

`GetEncoderAPI` (libvcodecdrv.so 0xd3b8) is the software-encoder dispatcher;
every library path in it is now resolved (literal-pool resolution against the
ELF program headers):

| dispatch case | dlopen path (address) | dlsym |
|---|---|---|
| MPEG-4 | `/system/lib/libmp4enc_xa.ca7.so` (0xd422) or `/system/lib/libmp4enc_sa.ca7.so` (0xd42a) — selection condition not yet determined | `GetMPEG4EncoderAPI` (0xd44e) |
| H.264 | `/system/lib/libh264enc_sb.ca7.so` (0xd48c) when the 4th argument is 1, else `/system/lib/libh264enc_sa.ca7.so` (0xd4a0) | `GetH264EncoderAPI` (0xd4c4) |
| VP8 | `/system/lib/libvp8enc_sa.ca7.so` (0xd502) | `GetVP8EncoderAPI` (0xd522) |
| HEVC | `/system/lib/libhevce_sb.ca7.android.so` (0xd572) or `/system/lib/libhevce_sc.ca7.so` (0xd592, not present on this phone) | `GetHEVCEncoderAPI` (0xd59c) |

Which of the two MPEG-4 libraries and which dispatch value selects which case
is decided on arguments of `GetEncoderAPI` that were not fully traced; the
import sets (below) say what each library is:

| library | hardware access imports | verdict on its nature |
|---|---|---|
| `libmp4enc_sa.ca7.so` | none (only `VCodec*` memory/OAL helpers) | pure software MPEG-4 encoder |
| `libmp4enc_xa.ca7.so` | `VCodecLockHW/UnLockHW/InitHWLock/DeInitHWLock/MMAP/UnMMAP/WaitISR/BindingCore` | hybrid: drives the MP4 VENC engine (0x15009000) through the lock/mmap/ISR ABI |
| `libvp8enc_sa.ca7.so` | none (memory + semaphore helpers) | pure software VP8 encoder |
| `libhevce_sb.ca7.android.so` | none (only `VCodecOALInit` + libm) | pure software HEVC encoder |
| `libh264enc_sb/sa.ca7.so` | none (memory helpers) | pure software H.264 encoders |

When the wrapper takes the hardware path is decided per chip name and format
inside `eVEncDrvCreate`/`eVEncDrvInit` (chip-name comparisons against 14/15/16
= `VAL_CHIP_NAME_DENALI_1/2/3` at 0xcb5a-0xcc04 and 0xce22-0xce72). On
DENALI_1 (what `/proc/chip/hw_code` = "6737" maps to, see section 2) the
H.264 init took the hardware path in our runs (section 4).

## 2. Chip identification

* `/proc/chip/hw_code` and `/proc/chip/sw_ver` are printed by the kernel as
  `%04X` (`drivers/misc/mediatek/chip/mt_chip_common.c:38-41,61`), from the
  CHIPID registers (`drivers/misc/mediatek/chip/mt6735/mt_chip.c:67-79`).
* The stock `GetChipVerAPI` reads them with `fopen`/`fread` and maps the value
  to a `VAL_CHIP_NAME_T`; "6737" maps to `VAL_CHIP_NAME_DENALI_1` (14)
  (observed in the probe log `[getChipName][D] VAL_CHIP_NAME_DENALI_1 6737`).
  The exact table for other values is not yet extracted.
* `libmtk_drvb.so` (MediaTek's platform checker, loaded by the video stack)
  reads `/sys/bus/platform/drivers/dev_info/dev_info`: a u32 entry count
  followed by that many u32 entries; entry 20 is the hardware code, entry 47
  the function code (`__chip_func_code`, mt_chip.c:104-108). Without a valid
  record the stock library crashes or refuses to run (observed: SIGSEGV at
  0xddeeaadd without it; the ccci component's shim documents the same format,
  `components/ccci/tests/ccci_mdinit/shim.c:480-503`).
* The dev_info **function code changes the advertised encoder capability**
  (observed): with entry 47 = 0 the H.264 capability is 1920x1088 level 4.0
  17 Mbps; with the dev_info node absent the driver logs
  `venc eFuse dev open fail, limit to 720P` and `VideoBond: 1280x720` and
  advertises 1280x720 level 3.1 9 Mbps. What the phone's real eFuse contains
  is **unknown** (no phone attached); it would be settled by reading
  `/sys/bus/platform/drivers/dev_info/dev_info` on the device.

## 3. Capability query results (stock, hw_code=6737, dev_info hw=0x337 func=0)

`eVEncDrvQueryCapability` (libvcodecdrv.so 0xc2a9), `VENC_DRV_QUERY_TYPE_T`
from `drivers/misc/mediatek/videocodec/include/venc_drv_if_public.h:20-34`:

| query | result |
|---|---|
| `CHIP_NAME` (6) | 14 (DENALI_1) |
| `VIDEO_FORMAT` (1) for H.264 (5) | profile 0x15 (baseline\|main\|high), level 14, resolution 14, 1920x1088, 17 Mbps, 30 fps |
| `VIDEO_FORMAT` for MPEG-4 (1) | 1920x1088, 30 Mbps, 30 fps |
| `VIDEO_FORMAT` for H.263 (4) | 1920x1088, 30 Mbps |
| `VIDEO_FORMAT` for VP8 (9) | 1920x1088, 60 Mbps, profile 0xffffffff |
| `VIDEO_FORMAT` for HEVC (11) | 1280x720, level 16, 60 Mbps |
| `VIDEO_FORMAT` for 2, 6, 7, 8, 10 | FAIL (ret=1) |
| `VIDEO_PROPERTY` (2) H.264 640x480@30, 1280x720@30 | valid; 176x144, 320x240, 1920x1080 invalid |
| `INPUT_BUF_LIMIT` (7) H.264 640x480 | stride 640, slice height 480 |
| `MCI_SUPPORTED` (5) | FAIL (ret=1) |
| `PROPERTY` (4) | ret=0 but the output struct was not written in our probe (fields still 0xAA) — the exact output layout needs a re-probe |

With the dev_info node absent the H.264 row becomes 1280x720, level 11,
9 Mbps (the "VideoBond" limit).

## 4. The hardware init sequence (observed, stock driver, H.264)

`eVEncDrvCreate(handle, VENC_DRV_VIDEO_FORMAT_H264=5)` then
`eVEncDrvInit(handle)`, under the emulated kernel, in order:

1. `eVideoMemAlloc` 872 bytes align 32 (the wrapper handle), then 256 bytes
   align 32 — both ION allocations through `mt_ion_open("val_public")` +
   `ion_alloc_mm` + `ion_mm_config(module=39)` + `ion_get_phys`
   (module 39 = VENC, log `[M4U] VENC_MODULEID(39), VENC_PORTID(39)`).
2. `eValInit` with driver type 5 (`VAL_DRIVER_TYPE_H264_ENC`): opens
   `/dev/Vcodec` (fd 100), `eHalHwPowerCtrl(type=5, enable=1)` → ioctl
   `VCODEC_INC_PWR_USER` (0x40044d27), ioctl `VCODEC_INC_ENC_EMI_USER`
   (0x40044d15), BWC `VideoEncodeCodec_Set(BWCVT_H264)` +
   `Profile_Change(BWCPT_VIDEO_RECORD, true)`.
3. `eHalInit(handle, 1)` (HAL codec type 1 = VENC): allocates a 200-byte lock
   handle (ION), opens `/dev/Vcodec` again (fd 101), mmaps the **VENC register
   window pa=0x17002000 len=0x1000** (the window the kernel accepts,
   `videocodec_kernel_driver_D1.c`, VENC_BASE 0x17002000), then configures the
   M4U ports through `/proc/m4u`: ports **35, 36, 37, 38, 39, 44, 45, 46, 47**
   all set to 3 (EN|VIRTUAL) — log `[M4U][n] eVencPortID(35..39,44..47)` and
   `[H264_ConfigM4UPort]`.
4. Properties read on the way: `mtk.vcodec.1080p`, `ro.config.low_ram`,
   `mtk.venc.mci`, `mtk.venc.drvdump`, `mtk.venc.drvinfo`, `mtk.venc.rcinfo`,
   `ro.mtk_hardware_enhance_ver`, `mtk.vdec.regdump`, `mtk.vdec.prof`.

Both `eVEncDrvCreate` and `eVEncDrvInit` returned 0 (success) in this run.

## 4a. The per-frame encode sequence (observed, stock driver)

Probe: `tests/probe/enc_t.c` — create, init, `setParam(PARAM_ENC)`
(320x240 YV12, baseline, 384 kbps, 30 fps, intra 30), allocate one input
frame (115200 B) and one bitstream buffer (262144 B) with
`eVideoMemAlloc`, then `eVEncDrvEncode` per frame. All register writes
below were captured by interposing `H264_WriteHW`/`H264_ReadHW`
(libvcodecdrv.so 0x34a38/0x34a80, the driver's own register access
layer); buffer physical addresses are the emulated ION ones.

Call order that works: **create → init → setParam(PARAM_ENC) → encode**.
`setParam` before `init` crashes the stock driver (NULL driver handle,
`H264_SetEncParam` dereferences `[NULL+0x640]`). `setParam(PARAM_ENC)`
is what allocates the work buffers (section 4b).

Per frame, in order (lock type 5 = `VAL_DRIVER_TYPE_H264_ENC`):

1. `eVideoLockHW(type=5, timeout=1000)` → ioctl `VCODEC_LOCKHW`
   (0x40044d0d).
2. Reset poll on register **0xa8**: W 0, W 0, R, W 1, R (the read must
   return what was written; the emu models the window as plain memory).
3. Configuration writes (values for 320x240 baseline@384k):
   `0x04=0x5807801e 0x08=0x626e5fae 0x0c=0x104e0000 0x24=0x012c0f14
   0x28=0x6280a000 0x30=0x07c00000 0x48=0x00040000 0x4c=0x001e0503
   0x50=0x00002308 0x12c=0x1f4` (PA 0x1700212c). The meaning of these words is
   **unknown** (no hardware documentation); they are constant across
   the frames we traced.
4. Frame-type word **0x10**: `0x0010b406` for the forced IDR, `0x00108400`
   for a P frame; then `0x14`/`0x18` = frame index (0/0 for IDR, 1/1 for
   the first P), `0x1c=0`. `0x48/0x4c/0x50` are written a second time,
   then `0x124=0, 0x128=0`.
5. Buffer physical addresses, each stored **>>4**:
   `0x68=0x800` (constant), `0x64` = bitstream buffer PA,
   `0x6c` = input frame PA, `0x70` = input U plane PA, `0x94` = input V
   plane PA, `0x74..0x90` = the eight work-buffer PAs. The work-buffer
   order **rotates between frames** (reference/reconstructed frame
   switching): frame 1 has `0x74=0x2000e00 0x78=0x2002300
   0x7c=0x2002e00 0x80=0x2004300`, the IDR had them in a different
   order.
6. QP at **0xa4** (`0x3f` in our two traced frames — initial QP; the
   driver varies it over time through its software rate control,
   section 4c).
7. GO at **0x00**: `0x0f60bff0` (IDR) / `0x0fa0bff0` (P).
8. ION `cache_sync` (type 8), then `0xec=1`, `0x58=4` (IRQ enable, FRM
   bit), then `WaitISR(type=5, timeout=50)` → ioctl `VCODEC_WAITISR`
   (0x40044d0b); the kernel copies back `u4IrqStatus[0]`
   (D1.c:1286-1295). Our model answers status 4 (FRM done).
9. Read **0x98** — the produced byte count (section 4c) — then
   `0xec=0`, `eVideoUnLockHW(type=5)` → ioctl `VCODEC_UNLOCKHW`
   (0x40044d33).

Result reporting (observed): with the emu answering byte count 1234 at
0x98, frames report `msg=1 (VENC_DRV_MESSAGE_OK)`, `bsSize=1234`.
`eVEncDrvEncode` with opt=5 (`VENC_DRV_START_OPT_ENCODE_KEY_FRAME`)
is **rejected by the stock driver** ("key frame not supported yet",
msg=0): the driver forces the first frame to be an IDR itself
("IDR id = 1") and later frames follow the intra period. The driver
also parses the produced bitstream to verify the frame type ("H264_
EncodeFrame Is Key check fail" when the emu does not synthesize
bitstream bytes) — that check cannot pass under emulation.

SPS/PPS are generated **in software** by the driver (`H264_EncodeSPS`
0x37635 and callers, using its own bit writer); they are not produced
by the hardware.

## 4b. The hardware encoder is firmware-driven (RCPU) — proven

The single most important finding of this stream: **the MT6737 H.264
"hardware" encoder executes closed firmware on an embedded core.**

* `libvcodecdrv.so` embeds ten 16448-byte firmware images,
  `ucH264RCPUCode_{8135,6589,6797,rome,K2}`, `ucH264RCPUCode`,
  `ucWFDH264RCPUCode_{,6797,rome}`, `ucVILTEH264RCPUCode`
  (dynamic symbol table; all exactly 16448 bytes).
* `H264_GetRCCode` (0x34714) selects one per chip name
  (handle+0x60c) through a jump table (chips 6..22) plus special cases
  (handle+0x5a8==1 → WFD variants, handle+0x7c8==1 → the ViLTE
  variant); the selection lands on GOT slots that hold the images'
  addresses.
* `H264_AllocWorkBuf` (0x37e50, run from `setParam(PARAM_ENC)`)
  allocates the work buffers — 1024, **16448**, 81920, 40960, 81920,
  40960, 2944, 2944, 128 bytes, all align 128 (observed) — and copies
  the selected image into the 16448-byte buffer with `eVideoMemCpy`
  (0x37efe-0x37f12; for chip name 6 the copy instead happens per frame
  in `H264_EncodeFrameEnc` 0x38e54).
* **Runtime proof** (emu `eVideoMemCpy` trace): for chip DENALI_1 the
  copy source is lib base + 0x5d3f0 = `ucH264RCPUCode_K2`, 16448
  bytes, destination = the 16448-byte work buffer; the first 16 bytes
  match the file bytes at the image's file offset 0x5c3f0
  (`00 00 00 00 b9 00 00 00 ...`).
* The work buffer's physical address is programmed into the VENC
  register window per frame (the 16448-buffer PA>>4 = 0x2000800
  appears at register **0x8c** in the traced program), i.e. the engine
  reads the image from that buffer.
* **Kernel-side confirmation**: the kernel's own M4U port enum names
  the encoder's ports `M4U_PORT_VENC_RCPU` (ID 35), `VENC_REC` (36),
  `VENC_BSDMA` (37), `VENC_SV_COMV` (38), `VENC_RD_COMV` (39),
  `VENC_CUR_LUMA`/`CUR_CHROMA` (44/45) and `VENC_REF_LUMA`/`REF_CHROMA`
  (46/47) — `drivers/misc/mediatek/m4u/mt6735/mt6735/m4u_port.h:47-59`.
  These are exactly the nine ports the stock driver configures at init
  (35-39, 44-47, section 4). The video encoder therefore contains an
  "RCPU" that masters memory through the M4U like any other engine
  port — the port list is a kernel fact; that the RCPU *executes* the
  16448-byte image is the inference, now strongly supported.

What is proven: a per-chip 16448-byte blob is selected by chip name,
copied into an ION buffer at setParam time, and that buffer's physical
address is handed to the engine through the port the kernel itself
names `VENC_RCPU`. What is **inferred** (marked as such): that the
RCPU *executes* this image as code, making all encoding decisions
(motion estimation, mode decision, entropy coding, per-frame QP)
inside closed firmware. The symbol names, the per-chip/per-feature
image variants, the fixed image size, and the kernel's `VENC_RCPU`
port name support this; the alternative — the image being pure data
tables for a hardwired engine — cannot be fully excluded without
running the hardware. Either way the encoding behaviour is defined by
closed data inside `libvcodecdrv.so`, not by the register program,
which only moves buffers and starts the engine.

The port names also decode the per-frame buffer registers (inferred
from buffer identity and size, not proven register-by-register):
`0x6c` input frame Y (VENC_CUR_LUMA), `0x70`/`0x94` input U/V
(VENC_CUR_CHROMA), the rotating `0x74..0x90` set the reference and
reconstructed frames (VENC_REF_*), `0x64` the bitstream output
(VENC_BSDMA), and `0x8c` the firmware image (VENC_RCPU).

Consequence for this component: an open driver can reproduce the
ioctl/register interface (section 4a), but an open *encoder* producing
H.264 bitstreams on this hardware would require new firmware for an
undocumented core. That is out of reach for this project; see
NOTES.md for the verdicts.

## 4c. Rate control: split between firmware and software

* The driver writes a QP to register **0xa4** per frame (0x3f in the
  two frames traced — the initial value; how it evolves over a long
  run was not traced).
* After each frame the driver reads the produced size from register
  **0x98** (`H264_EncodeFrameEnc` 0x39254; also
  `H264_EncodeFrameHndlFull` 0x36e26, `H264_EncodeFramePartEnc`
  0x36f28), stores it as the bitstream size in the result, and feeds
  it to software rate-control helpers: `H264_BitRateAdjustment`
  (0x37391), `H264_DoANRPRefine`, `H264_SwGenNonRefP` (0x37281),
  `H264_RefPicReorderAndMark`, gated by properties
  (`mtk.venc.h264.rfs.*`, `mtk.venc.rcinfo`). The kernel's named
  `VENC_BYTE_COUNT` at +0x680 (D2.c:276, marked "hybrid") is a
  different register — the H.264 path uses 0x98.
* So: per-frame encoding decisions happen in the firmware (4b); the
  driver closes the loop in software by reading the produced size and
  adjusting subsequent targets — in every probed scenario that loop is
  exactly the register-0x50 state machine of 8.2a, and nothing else
  observable moves. A bit-exact open reimplementation would have to
  match both halves.

## 5. Kernel side (from the kernel source, for the AUDIT)

* VENC registers: `VENC_BASE 0x17002000`, region 0x1000
  (`drivers/misc/mediatek/videocodec/mt6735/videocodec_kernel_driver_D2.c:251-258`);
  IRQ status at +0x5C, ack at +0x60; status bits SPS=1, PPS=2, FRM=4,
  DRAM=8, PAUSE=0x10, SWITCH=0x20 (D2.c:284-289). MP4 venc at 0x15009000.
* Encoder lock types: H264_ENC=5, JPEG_ENC=27, HEVC_ENC=28 take the VENC
  hardware lock, power and IRQ (D1.c:951-953 for LOCKHW, D1.c:1174-1176 for
  UNLOCKHW; enum values `val_types_public.h:128,151-152`).  The decoder
  types take the VDEC lock instead (D1.c:836-842).
* `VCODEC_WAITISR` for an encoder waits on `EncIsrEvent` and copies back
  `u4IrqStatus[0] = gu4HwVencIrqStatus` (D1.c:1286-1295).
* The userspace ABI headers the blobs were built against are in the kernel
  tree: `drivers/misc/mediatek/videocodec/include/venc_drv_if_public.h`
  (query/set/get types, `VENC_DRV_PARAM_ENC_T`, `VENC_DRV_PARAM_FRM_BUF_T`,
  `VENC_DRV_PARAM_BS_BUF_T`, `VENC_DRV_DONE_RESULT_T`, the `eVEncDrv*`
  prototypes at :726-889).

## 6. What the emulated kernel answers (probe harness)

`tests/probe/venc_emu.c` is `components/vdec/tests/emu.c` plus: fake
`/proc/chip/*` files (content from `EMU_hw_code`/`EMU_sw_ver`), a fake
dev_info record (u32 count 48 + entries; entry 20 from `EMU_DEVINFO_HW`,
entry 47 from `EMU_DEVINFO_FUNC`), `property_get` answers, `__android_log_print`
to stderr, a `dlopen` trace, and function-level trace wrappers around
`eValInit`/`eHalInit`/`eHalHwPowerCtrl`/`eVideoLockHW`/`eVideoUnLockHW`/
`WaitISR`/`eVideoMMAP`/`eVideoMemAlloc`/`VCodecOALInit`.

Two harness facts that cost time and are worth recording:

* The probe must **link** the stock libraries (`-lvcodecdrv -lvcodec_utility
  -lvcodec_oal`), not `dlopen` them with `RTLD_LOCAL`: the emulation's
  `dlsym(RTLD_NEXT, ...)` lookups only find symbols in the global scope, and
  with RTLD_LOCAL every wrapped call silently failed (this produced the
  misleading `[ERROR] init ISR error` / `set power on error` logs).
* The stock `eHalHwPowerCtrl` takes `(VAL_POWER_T *, size)` — two arguments,
  not the three the vdec header declares — and `WaitISR` takes
  `VAL_ISR_T *`. Wrapper signatures must match the stock call sites or they
  crash the process (observed SIGSEGV at 0x20 from a wrong wrapper).

## 7. Open questions

Solved since the first draft: the per-frame encode sequence and register
program (4a), the produced-size readback register 0x98 (4c), and the
firmware-driven architecture (4b).

Solved in round 2 (sections 8-11): the configuration words as functions
of the encoder parameters (8), the driver-side rate control and the
0x50/0x12c/0x1c words (8.2a, 8.2, 8.3), the work-buffer size formulas
and the YV12 plane geometry (8.4), the bitrate units and the chip name
(8.6), the SPS/PPS the driver generates in software (9), the
rate-control loop's observable behaviour (10), and the cache-operation
policy of the open driver (11).

Still open:

1. The exact dispatch condition inside `GetEncoderAPI` (which argument
   value selects MPEG-4 xa vs sa, and the H.264 sb-vs-sa 4th argument).
2. The phone's real dev_info function code (entry 47) and therefore the real
   VideoBond limit — only readable on the device.
3. Whether `libmp4enc_xa.ca7.so` (the hybrid MPEG-4 encoder that imports
   `VCodecLockHW`) actually drives the MP4 VENC hardware at 0x15009000 on this
   chip when selected, or whether the wrapper never selects it.
4. The RCPU core's ISA and the firmware image format (4b) — unknown;
   would need MTK documentation or hardware tracing to settle.
5. The semantics of the configuration words that stayed constant across
   every probe (0x08, the high half of 0x48, the 0x58 byte of 0x04) — no
   hardware documentation; they are reproduced as captured constants
   (section 8). (0x50, 0x12c and 0x68, on this list in round 1, turned
   out to be the rate-control state, a chip-name formula and the
   bitstream buffer size — 8.2a, 8.2.)
6. How the QP at 0xa4 evolves on real hardware over a long encode — the
   software rate control never moved the register in any emulated
   scenario (section 10); only a phone run can settle it.
7. The level enum to level_idc mapping (u4Level 11 and 40 both produced
   level_idc 31, section 9).

## 8. Round 2: the register program as a function of the parameters

Method: `tests/probe/enc2_t.c` drives the stock driver through
`tests/probe/venc_emu.c` (round 1 harness, extended with a scripted
produced-size model, `EMU_VENC_BYTE_SEQ`); `tests/probe/char.sh` runs the
parameter grid. Every value below was captured from the emu register
trace of the named run; the grid and its raw traces are reproducible
with one command. "Proven on" lists the parameter points the formula
was checked against; words that never varied are captured constants,
not understood semantics.

Register names in this section are window offsets from VENC_BASE
0x17002000 unless a full PA is given.  Correction (round 2, driver
bring-up): the register earlier drafts called `0x212c` is at window
offset **0x12c** (PA 0x1700212c) — `0x212c` was the low half of the
traced PA, not the offset.  Evidence: the stock call site passes the
offset in r1 — libvcodecdrv.so 0x35e82 `mov.w r1, #300 @ 0x12c` before
`blx H264_WriteHW` with r2 = 0x1f4 (H264_SeqLvlMMRSetting); the same
site has an untaken branch writing 0x600 instead (condition not
determined; every probe wrote 0x1f4).  The kernel maps only a 0x1000
region at VENC_BASE (D2.c:253-254), so no register can live at
+0x212c.

Notation: `wMBc = ceil(width/16)`, `hMBc = ceil(height/16)`,
`intra = extra.u4IntraFrameRate`, `fps = eFrameRate`,
`bitrate = extra.u4BitRate` in **bits per second** (8.6 — the kernel
header's "kbps" comment is stale). Buffer PAs are programmed `>> 4`.

### 8.1 Per-frame write order (proven, all runs)

LOCKHW(type 5, timeout 1000) → reset poll on 0xa8 (W 0, W 0, R, W 1, R)
→ 0x04, 0x08, 0x0c, 0x24, 0x28, 0x30, 0x48, 0x4c, 0x50, 0x12c → 0x10,
0x14, 0x18, 0x1c → 0x48, 0x4c, 0x50 again (same values), 0x124, 0x128 →
0x68, 0x64, 0x6c, 0x70, 0x94, 0x74, 0x78, 0x7c, 0x80, 0x84, 0x88, 0x8c,
0x90 → 0xa4 → 0x00 (GO) → cache sync → 0xec=1, 0x58=4 → WAITISR(type 5,
timeout 50) → R 0x98 → 0xec=0 → UNLOCKHW.

### 8.2 Configuration words

| reg | value | proven on |
|---|---|---|
| 0x04 | `0x58000000 + intra * 0x4001` | intra ∈ {10, 15, 30, 60} with u4NumPFrm decoupled (runs i10, i15n, i30n9, i60, base): the field follows `extra.u4IntraFrameRate`, not `u4NumPFrm+1` |
| 0x08 | `0x626e5fae` constant | every run (60+) |
| 0x0c | `0x104e0000` baseline, `0x924e0000` any other profile | p1 vs p2/p3/p4/p8/p16 |
| 0x24 | `(wMBc*hMBc)<<16 \| hMBc<<8 \| wMBc` | 17 resolution points incl. odd sizes (w200, h100, h200, h300, w200h180, r320x180 …) |
| 0x28 high16 | `0x6000 + (((w+31)>>5)<<6) + (w>>9)` | 12 fitting widths + 7 held-out widths predicted correctly (w448…w1600); independent of height (h100…h300 all identical at w=320) |
| 0x28 low16 | `((wMBc<<11) + (hMBc*16 - height)) & 0xFFFF` | same grid; the second term is the bottom crop in lines |
| 0x30 | `0x07c00000` baseline, `0xa7e00000` main (enum 4), `0xc7e00000` other | p1, p4, p2/p3/p8/p16 |
| 0x48 | `0x00040000 \| (bitrate / 1000)` (integer division, bitrate in bps) | bitrate ∈ {64000, 128000, 384000, 1000000, 2000000} bps (runs b64k, b128k, base, b1m, b2m, q640, q176); the high `0x0004` never varied. The round-1 grid (field at 128…2000) was 128…2000 **bps**, not kbps — 8.6 |
| 0x4c | `(fps << 16) \| 0x0503` | fps ∈ {15, 30} (f15, f30); `0x0503` = BfrmQLimiter 5, PfrmQLimiter 3 (driver log line), constant |
| 0x50 | `(fc << 8) \| 8`, written twice per frame while the rate-control gate is on; `fc` is the driver-side rate-control state (8.2a) | every run. Round-1 runs all had bitrate ≤ 2000 bps, which pins `fc` at its start value 35 (`0x2308`) — the variation was invisible there |
| 0x12c (PA 0x1700212c) | `0x600` when `(chip_name & ~4) == 9` or `(chip_name & ~2) == 20`, else `0x1f4` | chip 14 (this phone) → `0x1f4` in every run; the `0x600` branch is read from the disassembly (0x35e5e..0x35e86), not probed. The stock write is additionally skipped when its handle+0x5dc flag is clear — meaning unknown, set in every probed configuration |
| 0x124 | `0` constant | every run |
| 0x128 | `0` baseline, `0x00010000` any other profile | p1 vs the rest |
| 0x68 | bitstream buffer size in 128-byte units: `rBSAddr.u4Size >> 7`, written per frame just before 0x64 | `H264_EncodeFramePartEnc` 0x36ede..0x36ee6 (`ldr r2, [r6, #16]` = rBSAddr.u4Size, `lsrs r2, r2, #7`); proven at 131072 → `0x400` (bs128k), 262144 → `0x800` (every older run), 307200 → `0x960` (bs300k, core_q640). Round 1 recorded the constant `0x800` because every probe used a 256 KiB bitstream buffer |

### 8.2a Register 0x50: the driver-side rate control

Round 1 recorded 0x50 as the constant `0x00002308`. That was an artifact
of the round-1 bitrate units (8.6): with the field at 384 the RC target
is 0 and the state never moves. With the bitrate in bps the stock
driver's `H264_BitRateAdjustment` (libvcodecdrv.so 0x37390, called from
`H264_EncodeFrameEnc` 0x39254..0x3926e after every completed frame,
gated on handle+0x7bc) runs and 0x50 follows it. The model below
reproduces the stock register trace exactly on every probed scenario
(tests/run.sh cases rc_below, rc_target, rc_above1, rc_above4, rc_seq,
rc_down — 40 frames each — plus the base/seq/big/small/long runs):

- State, all fields of the stock driver handle: `ec` (handle+0xec), an
  8x EMA of the produced byte count; `fc` (handle+0xfc), the stepping
  value — the high byte of 0x50; `f0` (handle+0xf0), the target;
  `fps` (handle+0x94); `counter` (handle+0x4f4), the frame index,
  incremented after each adjustment.
- Setup at `setParam` (`H264_SetEncParam` 0x39b80..0x39c34): the gate
  handle+0x7bc is set only for chip names {12, 14, 15, 16, 19, 21, 22}
  (MT6752, Denali-1/2/3, MT8163, MT6755, MT6797 —
  val_types_public.h:62-84) with the ViLTE/WFD mode flags clear (always
  clear in the open driver, which has no such modes). `fc` starts at 35,
  or 38 for chip 22. `f0` = `kbps*1000` when w*h < 921600, else
  `(kbps*128000)/100`, all in wrapping uint32, with
  `kbps = bitrate/1000`; `fps` = the high halfword of
  `u4FrameRateQ16`.
- Per frame, after the 0x98 readback of the produced size `p`:
  - counter 0: `ec = p << 3`, no adjustment;
  - otherwise `ec = (p*8 + 7*ec) >> 3` (wrapping uint32);
  - the adjustment runs only when counter > 15 (handle+0xdc), i.e. from
    frame index 16: `r1 = ec * fps`; if `r1 > f0` then
    `ratio = r1/f0` and `fc += step`; else if `fc > 35` then
    `ratio = f0/r1` and `fc -= step`; clamp `fc` to [35, 51].
  - `step` = 1..7 by which of six thresholds `ratio` falls below,
    else 7. The thresholds are the exact binary64 literals of the stock
    pool at 0x375d8..0x37600, which the stock scales by
    handle+0xe4/128.0 (= 1.0 in every probed configuration):
    `0x1.1f24fa8b4bf90p+0`, `0x1.424d099e0e736p+0`,
    `0x1.69c304ccee5acp+0`, `0x1.960dcb9a9da59p+0`,
    `0x1.c7c4d22c881e4p+0`, `0x1.ff92189bd8384p+0`. Infinite/NaN ratios
    (f0 = 0 or r1 = 0) fall through to step 7, matching the stock's
    unordered VFP compare chain.
- 0x50 is written `(fc << 8) | 8` twice per frame (SeqLvl 0x35e4e,
  FrmLvl 0x3628c), both writes gated on the RC gate, with the value
  *before* that frame's adjustment. Worked example (run rc_down, 3000
  bytes/frame for 17 frames then 1500, bitrate 384000 bps at 30 fps →
  f0 = 384000, target 1600 bytes/frame): frames 0..16 write `0x2308`
  (fc 35); the frame-16 adjustment sees ratio 720000/384000 = 1.875 →
  step 6 → fc 41 (`0x2908` at frame 17); the EMA then decays toward the
  1500-byte input, giving steps +5, +5 (fc 46, 51, clamped), and once
  the EMA-driven r1 falls below f0, steps of -1 per frame
  (`0x3208`, `0x3108`).

What this loop does **not** do in any probed scenario: move the QP
written at 0xa4 (10).

### 8.3 Frame words

| situation | 0x10 | 0x00 (GO) |
|---|---|---|
| first frame (forced IDR) | `0x0010b406` | `0x0f60bff0` |
| later IDR (intra period) | `0x0010b40e` | `0x0fa0bff0` |
| first P after an IDR | `0x00108400` | `0x0fa0bff0` |
| other P | `0x00108500` | `0x0fa0bff0` |

`0x14` and `0x18` both get the frame index, counting every encoded frame
from 0 and never resetting at an IDR (long run, 35 frames: IDR at 0 and
30, indices 0…34). `0x1c` gets the index rounded down to a GOP multiple,
`(counter / intra) * intra` (`H264_FrmLvlMMRSetting` 0x361ba..0x361ce,
gop = handle+0xc0 = `extra.u4IntraFrameRate` set at 0x39790..0x39798):
0 for the first GOP, `intra` from frame `intra` on. Round 1 recorded
"`0x1c` is always 0" — wrong for any run that crosses a GOP boundary:
the long run (intra 30, 35 frames) writes `0x1e` from frame 30 on, and
the 40-frame rc_* runs show the same step. The low byte of the IDR word
(0x06 first, 0x0e later) is consistent with an `idr_pic_id` bit at bit 3
— inferred from two IDRs, marked as inference. The driver forces the
first frame to be an IDR itself; `opt = ENCODE_KEY_FRAME` (5) is
rejected ("key frame not supported yet", msg=0, no lock, no register
traffic) and consumes no index.

The IDR period follows `extra.u4IntraFrameRate`, not `u4NumPFrm + 1`
(proven with the two decoupled: intra 15 / NumP 29 puts the later IDR at
frame 15; intra 10 / NumP 2 at frame 10; intra 30 / NumP 9 at frame 30 —
runs idrp/i15n29, idrp/i10n2, idrp/i30n9, 20/15/35 frames). The frame
immediately after every IDR gets the "first P" word `0x00108400`, all
other P frames `0x00108500`.

### 8.4 Buffer registers

Work buffers, in allocation order at `setParam(PARAM_ENC)` (all align
128, ION module 39), with the stock driver's size formulas
(`H264_AllocWorkBuf` 0x37e50, sizes at 0x37f2c..0x3811c; proven against
the stock allocation trace on 25 resolutions):

| buffer | size | at 320x240 |
|---|---|---|
| W0 | 1024 (constant) | 1024 |
| W1 | 16448 (constant; the RCPU image, 4b) | 16448 |
| W2, W4 | `align16(w) * align32(h)` | 81920 |
| W3, W5 | W2 / 2 | 40960 |
| W6, W7 | `2 * floor64(2*align16(h)*ceil(w/128) + 63)` | 2944 |
| W8 | 128 (constant) | 128 |

(`align16(x) = (x+15)&~15`, `align32(x) = (x+31)&~31`,
`ceil(w/128) = (w+127)>>7`, `floor64(x) = x&~63`.) W8 is never
programmed. The stock code has a second branch for each of W2/W6/W7
when its handle+0x650 / handle+0xc4 feature flags are set; those flags
are never set in the probed configuration and the open driver does not
implement the branches (11). Per frame, with `n` the frame index:

| reg | even n | odd n |
|---|---|---|
| 0x74 | W4 | W2 |
| 0x78 | W5 | W3 |
| 0x7c | W2 | W4 |
| 0x80 | W3 | W5 |
| 0x84 | W6 | W7 |
| 0x88 | W7 | W6 |
| 0x8c | W1 (RCPU image) | W1 |
| 0x90 | W0 | W0 |

Proven on 8 consecutive frames (base run) and 35 frames (long run):
strict parity alternation of the three buffer pairs. Also per frame:
`0x64` = bitstream buffer PA, `0x6c` = input Y PA, `0x70` = input U PA,
`0x94` = input V PA (all `>>4`). For YV12 input the plane geometry is
the **buffer** geometry (`u4BufWidth`/`u4BufHeight`, the stock
handle+28/+32), not the display size
(`H264_EncodeFrameEnc` 0x38f14..0x38fae): with `bw = u4BufWidth`,
`bh = u4BufHeight`,

- Y (0x6c) = frame PA,
- V (0x94) = frame PA + `bw*bh`,
- U (0x70) = frame PA + `bw*bh` + `(bh/2) * align16(bw/2)`.

The chroma stride is `align16(bw/2)`, not `bw/2`, so a width that is
not a multiple of 32 needs more than `w*h*3/2` bytes of frame buffer —
this matters for every caller that allocates the input (the Codec2
component, ct07_venctest). With `bw = w`, `bh = h` (what the probe
harness always sets) and w a multiple of 32 this reduces to the
round-1 formula `Y = pa`, `V = pa + w*h`, `U = pa + w*h + w*h/4`
(driver log "Y:… U:… V:…", base run) — YV12 order is Y, V, U. Which
register carries V depends on the chip name (disassembly, only chip 14
probed): chips 9, 13-16, 19-22 put V at 0x94, the others at 0x130;
chip 14 → 0x94.

### 8.5 Input formats

YV12 (format 5) is accepted. NV12 (format 6) is **rejected by the stock
driver** ("format 6 unsupported", "enc format error": the encode aborts
after the 0x24 write and unlocks; run nv12). An open component that
offers NV12 must convert to YV12 in software before the engine sees the
frame (section 11).

### 8.6 Units and the chip name

**`u4BitRate` is bits per second, not kbps.** The kernel header comment
(`venc_drv_if_public.h:507`, "kbps") is stale. Evidence:

1. The stock driver divides the field by 1000 to program register 0x48
   and to compute the RC target `f0` (8.2a) — so the field itself is
   1000x the kbps the hardware sees.
2. Dimensional analysis of the RC loop: `r1 = ec * fps` with
   `ec = 8 * EMA(produced bytes)` is bits per second (bytes/frame × 8 ×
   frames/s); `f0` is compared against it directly, so `f0` — and hence
   the field it is derived from — is bps.
3. The stock OMX component (`libMtkOmxVenc.so`, `InitEncParams`) fills
   the bitrate member with bps-scale defaults (64000 for QCIF,
   0xa618→0xa6b6 in the disassembly).

Consequence: every round-1 grid point with the field at 128…2000 was
128…2000 **bps** (kbps = 0, f0 = 0, the RC pinned at its start value) —
this is why round 1 saw 0x50 as a constant. The probe harness now
defaults to 384000 bps and the run.sh grid spans 64000…2000000 bps.

**The chip name is a device-config key.** The stock driver derives a
`VAL_CHIP_NAME_T` enum value from `/proc/chip/hw_code`
(`getChipName` → `eVEncDrvQueryCapability(VENC_DRV_QUERY_TYPE_CHIP_NAME
= 6)`). Probed under the emulated /proc files with
`tests/probe/qcap_t.c`: hw_code "6737" returns **14** =
`VAL_CHIP_NAME_DENALI_1` (val_types_public.h:76). The open driver
cannot run the stock `getChipName` (it lives in the blob), so the value
is the `chip.name` key of `devices/ctyon-ct07/venc/venc.conf`. It
selects: the RCPU image variant (4b), whether the driver-side rate
control runs at all (8.2a), the 0x12c value (8.2), the RC start value
(38 for chip 22, else 35), and which register carries the V plane
(8.4). The open driver refuses to start without the key rather than
guess.

## 9. Round 2: SPS/PPS are generated in software

`eVEncDrvEncode` with `opt = ENCODE_SEQUENCE_HEADER` (1) writes SPS+PPS
into the bitstream buffer with the CPU and returns their size in
`u4BSSize` (26 bytes at 320x240 baseline); `opt = 2` writes the SPS
alone (18 bytes), `opt = 3` the PPS alone (8 bytes). No lock, no
register traffic, no cache sync (preopts run). The bytes, decoded
field by field (all runs sps_*):

SPS: profile_idc 66 (profile enum 1) / 77 (enum 4) / 100 (every other
enum value — the driver special-cases only baseline and main);
constraint flags 0; level_idc 31 in every run (u4Level 11 and 40 both
gave 31 — the enum→idc mapping is not extracted, open question 7);
sps_id 0; log2_max_frame_num_minus4 12; pic_order_cnt_type 0;
log2_max_pic_order_cnt_lsb_minus4 12; max_num_ref_frames 1;
gaps_in_frame_num_value_allowed_flag 0; pic_width_in_mbs_minus1 =
wMBc-1; pic_height_in_map_units_minus1 = hMBc-1; frame_mbs_only_flag 1;
direct_8x8_inference_flag 1; frame_cropping_flag 1 when width % 16 != 0
**or** height % 16 != 0, with crop_right = (wMBc*16 - width)/2 and
crop_bottom = (hMBc*16 - height)/2 (chroma samples, hence the /2 for
4:2:0) and the other offsets 0 — proven at 320x180 (crop_bottom 6 only),
200x180 (crop_right 4, crop_bottom 6) and 200x240 (crop_right 4 only);
round 1 missed the width crop because no probed SPS had a width that is
not a multiple of 16. Odd frame sizes are refused by the open driver
(never probed; the crop offsets would be fractional). vui_parameters_present_flag 1 with
a constant VUI: all presence flags 0 except bitstream_restriction_flag
1, motion_vectors_over_pic_boundaries_flag 1, max_bytes_per_pic_denom 0,
max_bits_per_mb_denom 0, log2_max_mv_length_horizontal 16,
log2_max_mv_length_vertical 16, max_num_reorder_frames 1,
max_dec_frame_buffering 2. Reference bytes (320x240 baseline):
`00 00 00 01 67 42 00 1f 8d 8d 40 a0 fd 00 f0 88 45 38`.
For profile_idc 100 the high-profile fields are inserted after sps_id:
chroma_format_idc 1, bit_depth_luma_minus8 0, bit_depth_chroma_minus8 0,
qpprime_y_zero_transform_bypass_flag 0, seq_scaling_matrix_present_flag
0 (sps_p16 run).

PPS: pps_id 0, sps_id 0, entropy_coding_mode_flag 0 (CAVLC) for
baseline and 1 (CABAC) for main/high, bottom_field_pic_order_in_frame_present_flag
0, num_slice_groups_minus1 0, num_ref_idx_l0_default_active_minus1 1,
num_ref_idx_l1_default_active_minus1 1, weighted_pred_flag 0,
weighted_bipred_idc 0, pic_init_qp_minus26 0, pic_init_qs_minus26 0,
chroma_qp_index_offset 0, deblocking_filter_control_present_flag 1,
constrained_intra_pred_flag 0, redundant_pic_cnt_present_flag 0.
For every non-baseline profile the driver also emits the
`more_rbsp_data()` branch of the PPS syntax (H.264 7.3.2.2) with
transform_8x8_mode_flag 1, pic_scaling_matrix_present_flag 0 and
second_chroma_qp_index_offset 0 — decoded bit by bit from the captured
bytes below; the baseline PPS stops after redundant_pic_cnt_present_flag.
Reference bytes: baseline `00 00 00 01 68 ca 43 c8`, main/high
`00 00 00 01 68 ea 43 cb`.  All field values above (SPS and PPS) were
re-verified by re-encoding the captured configurations (sps_base,
sps_q640, sps_q176, sps_p4, sps_p16, sps_240x320, sps_320x180, sps_l40,
and later sps_w200h180, sps_w200, sps_w1600) with the open writer of
src/venc_header.c and comparing bytes; tests/run.sh repeats the
comparison against the stock driver.

No emulation-prevention byte (0x03 after 00 00) appears in any captured
header and the open writer inserts none; whether the stock writer would
insert one for a configuration whose RBSP contains 00 00 00/01/02/03 is
unprobed — the largest grid point (1600x480, sps_w1600) needs none.

The SPS does not depend on fps, bitrate or intra period (sps_f15,
sps_b1000, sps_i15 identical to sps_base).

## 10. Round 2: the rate-control loop, as far as it is observable

The driver reads the produced size at 0x98 after every frame (4c) and
reports it as `u4BSSize`. That readback feeds exactly one thing in every
probed scenario: the driver-side rate control of 8.2a, which moves the
high byte of register 0x50 from frame index 16 on. Feeding the model
extreme and alternating sizes (EMU_VENC_BYTE_COUNT 100 / 1234 / 20000,
EMU_VENC_BYTE_SEQ alternating, up to 40 frames) **never changed the QP
written at 0xa4: it stayed 0x3f in every scenario** (runs base, big,
small, seq, long, qp20big, and all rc_* runs). `setParam(SET_INIT_QP=23)`
is rejected by the driver in this state (returns FAIL) and also leaves
0xa4 at 0x3f. The blob contains further software RC helpers named in 4c
(H264_DoANRPRefine, H264_SwGenNonRefP 0x37281), but no parameter
combination reachable through the public API in emulation made them
move a register. Whether they move anything on real hardware — where
the produced bitstream parses and the sizes are real — is **unknown**;
only a phone run settles it (open question 6). The open driver
implements the 8.2a loop exactly (it is fully determined by the
produced sizes, which the emulated kernel scripts), writes the same
constant 0x3f at 0xa4, and reads 0x98 for the result size, matching
every probed scenario.

## 11. Deliberate differences of the open driver

1. **Cache operations by handle, not flush-all.** The stock driver
   issues `ION_SYS_CACHE_SYNC` with `ION_CACHE_FLUSH_ALL` (type 8)
   once after the work-buffer allocation and once per frame before
   enabling the IRQ (trace lines `ION cache_sync type=8`). The open
   driver instead flushes the buffers the engine is about to read —
   input frame, work buffers, bitstream buffer — with
   `ION_CACHE_FLUSH_BY_RANGE` **by handle** before GO, and invalidates
   the bitstream buffer with `ION_CACHE_INVALID_BY_RANGE` **by handle**
   after WAITISR. Kernel evidence: the type enum
   (`drivers/staging/android/ion/mtk/ion_drv.h:33-43`: CLEAN/INVALID/
   FLUSH_BY_RANGE = 0/1/2, the `_USE_VA` variants 3-5, the `_ALL`
   variants 6-8) and `ion_sys_cache_sync`
   (`drivers/staging/android/ion/mtk/ion_drv.c:120-165`): types 0-2
   resolve the handle and walk the buffer's pages in kernel mappings;
   types 3-5 run cache maintenance on the user VA, which is what
   crashed this phone's kernel in the decoder stream. (The stream brief
   called the by-handle types "0/1"; the kernel enum numbers them
   FLUSH=2, INVALID=1 — the kernel source is authoritative here.)
   Reason for the difference: flush-all also flushes every other
   client's dirty data and hides which buffer actually needs the sync;
   the by-handle form is the one the kernel supports safely.
2. **NV12 input** is converted to YV12 in software (8.5); the stock
   driver rejects it outright.  The conversion happens in the Codec2
   component before the frame reaches the driver, so the driver itself
   only ever sees YV12.  Where the stock driver *accepts* format 6 at
   setParam and then aborts the encode after the 0x24 write, leaving
   the hardware lock held until deinit (run nv12: one LOCKHW, four
   register writes, UNLOCKHW only at deinit, the second encode a
   no-op), the open driver refuses format 6 at setParam already —
   replicating that abort path would mean reproducing a lock leak.
3. The open driver refuses parameter combinations outside the probed
   grid of section 8 rather than guessing register values (the words
   that stayed constant are reproduced as captured constants; a
   combination never probed has no evidence behind it) — this includes
   odd frame widths and heights, which no probe ever used and whose SPS
   crop offsets would be fractional (9).
4. **Stock branches behind unset feature flags are not implemented.**
   The alternate work-buffer size branches (handle+0x650 / handle+0xc4,
   8.4), the skip of the 0x12c write when handle+0x5dc is clear (8.2),
   the `0x600` branch of 0x12c and the 0x130 V-plane register for chip
   names other than 9, 13-16, 19-22 (8.2, 8.4) exist in the disassembly
   but no probed configuration ever took them; the open driver implements
   only the probed path and refuses configurations that would need the
   others (via the `chip.name` key and the parameter grid).
5. **`u4BufWidth`/`u4BufHeight` were never varied independently of
   `u4Width`/`u4Height`.** The probe harness always sets them equal, so
   the plane formula of 8.4 is proven only on that diagonal; a caller
   that passes a larger buffer geometry (stride padding) exercises
   unproven territory. The formula itself is read from the disassembly
   (0x38f14..0x38fae) and uses the buffer fields, which is why the open
   driver and the Codec2 component size input buffers by the buffer
   geometry, not the display size.
