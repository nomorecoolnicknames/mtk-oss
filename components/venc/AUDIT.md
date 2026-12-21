# AUDIT: what the emulated kernel answers, checked against the kernel source

Every answer `tests/probe/venc_emu.c` gives the driver under test is listed
below, with the kernel source line that justifies it — or an explicit mark
that it is a **model choice** the real kernel/hardware would not necessarily
make. No phone was attached; "settle by" entries say what would settle the
open ones.

Kernel tree: `$MTKOSS_KERNEL_SRC` (the running kernel's source). Path
abbreviations, all relative to the kernel tree root:

| abbr | file |
|---|---|
| D1 | `drivers/misc/mediatek/videocodec/mt6735/videocodec_kernel_driver_D1.c` |
| D2 | `drivers/misc/mediatek/videocodec/mt6735/videocodec_kernel_driver_D2.c` |
| KH | `drivers/misc/mediatek/videocodec/mt6735/videocodec_kernel_driver.h` |
| VT | `drivers/misc/mediatek/videocodec/include/val_types_public.h` |
| IH | `drivers/staging/android/ion/mtk/ion_drv.h` |
| IC | `drivers/staging/android/ion/mtk/ion_drv.c` |
| MP | `drivers/misc/mediatek/m4u/mt6735/mt6735/m4u_port.h` |
| MPR | `drivers/misc/mediatek/m4u/mt6735/m4u_priv.h` |

## 1. Answers justified by the kernel source

| emulated answer | kernel evidence |
|---|---|
| `/dev/Vcodec` ioctl numbers: WAITISR 0x40044d0b, LOCKHW 0x40044d0d, UNLOCKHW 0x40044d33, MB 0x40044d34, INC/DEC_PWR_USER 0x40044d27/0x28, INC/DEC_ENC_EMI_USER 0x40044d15/0x16, INC/DEC_DEC_EMI_USER 0x40044d17/0x18, INITHWLOCK/DEINITHWLOCK 0x40044d20/0x21 | KH:4 (`MFV_IOC_MAGIC 'M'`); KH:18, 19, 41, 42, 35-36, 24-27, 28-29 — all `_IOW('M', nr, unsigned int)`, size 4, so 0x40044d00 \| nr. All match the traced numbers |
| a successful ioctl returns 0xFF | D1:1630 — `return 0xFF;` after the switch; error paths return -EFAULT / -ERESTARTSYS earlier (D1:1286-1289, 1246-1247, 1275-1276) |
| an unknown ioctl is logged and still returns 0xFF | D1:1624-1630 (default case logs, then the common return) |
| VCODEC_MB does nothing but a memory barrier | D1:1619-1621 — `mb();` |
| INITHWLOCK / DEINITHWLOCK only log | D1:1525-1534 — `[EMPTY]` log lines, no state change |
| LOCKHW takes the hardware lock only for the listed decoder types (D1:836-842) and the encoder types H264_ENC / HEVC_ENC / JPEG_ENC (D1:951-953); any other type is accepted and changes nothing | D1:836-842, 951-953; type numbers per VT:122-157 (H264_ENC=5 at VT:128, H264_DEC=6 at VT:129, JPEG_ENC=27 at VT:151, HEVC_ENC=28 at VT:152). Every venc test passes type 5 |
| encoder UNLOCKHW by a non-owner fails | D1:1174-1205 — the "Not current owner" else branch returns -EFAULT (D1:1193-1202) |
| WAITISR must come from the lock holder, else -EFAULT | decoder D1:1236-1247, encoder D1:1262-1276 |
| WAITISR waits on `EncIsrEvent` and copies `gu4HwVencIrqStatus` back into `u4IrqStatus[0]` when `u4IrqStatusNum > 0` | D1:1280-1295 (wait 1283-1289, copyback 1291-1292); `gu4HwVencIrqStatus` is read by the ISR from the IRQ status register for H264_ENC (D1:623-624); `VENC_IRQ_STATUS_addr = VENC_BASE + 0x5C` (D1:334) |
| IRQ status bits SPS=1, PPS=2, FRM=4, DRAM=8, PAUSE=0x10, SWITCH=0x20 | D2:284-289 |
| the EMI user counters are kept by the kernel, incremented/decremented and copied back | D1:1349-1362 (INC_DEC_EMI_USER), 1420-1432 (DEC_ENC_EMI_USER copyback) |
| mmap of pa 0x17002000 len 0x1000 accepted, mapping non-cached; other regions rejected with -EAGAIN | D1:2227-2260 — region check at 2237-2241, `pgprot_noncached` at 2259; `VENC_BASE 0x17002000`, `VENC_REGION 0x1000` at D1:319-321 and D2:251-253 |
| 32-bit userspace reaches the driver through the compat layouts | D1:1633 (`#if IS_ENABLED(CONFIG_COMPAT)`), `COMPAT_VAL_HW_LOCK_T` at D1:1649-1662, then `COMPAT_VAL_POWER_T`, `COMPAT_VAL_ISR`. This is the path that runs on the phone (64-bit kernel, 32-bit userspace) |
| ION command numbering: SYSTEM=0 / MULTIMEDIA=1; MM sub-command CONFIG_BUFFER=0; SYS sub-commands CACHE_SYNC=0, GET_PHYS=1 | IH:11-14, 16-22, 24-31 |
| ION cache-sync types: CLEAN_BY_RANGE=0, INVALID_BY_RANGE=1, FLUSH_BY_RANGE=2 (all by handle), then the `_USE_VA` variants 3-5 and the `_ALL` variants 6-8 | IH:33-43 (INVALID_BY_RANGE at IH:35, FLUSH_BY_RANGE at IH:36). By-range ops resolve the handle and walk the buffer's sg_table (IC:120-165, `ion_drv_get_handle` at IC:131); the `_ALL` types flush the whole data cache (IC:253-272) |
| M4U port IDs 35-39 = VENC_RCPU/REC/BSDMA/SV_COMV/RD_COMV and 44-47 = VENC_CUR_LUMA/CUR_CHROMA/REF_LUMA/REF_CHROMA — the nine ports in the traced `config_port_array` | MP:47-51 and 56-59, counting the enum from `M4U_PORT_DISP_OVL0 = 0` at MP:9 |
| M4U ioctl numbers (CONFIG_PORT, CONFIG_PORT_ARRAY, ...) | MPR:325-334 |
| `/proc/chip/*` files print hex "%04X"; the function code comes from dev_info index 47 bits [31:25] | `chip/mt_chip_common.c:38-41` (`hex2str`); `chip/mt6735/mt_chip.c:92-96` (`__chip_func_code`) |

## 2. Model choices (NOT kernel facts)

| model answer | status / what would settle it |
|---|---|
| `/proc/chip/hw_code` content `"6737"`, `sw_ver` `"0000"` | format justified above; the *values* are choices (EMU_hw_code / EMU_sw_ver). Settle by reading the files on the device |
| dev_info record: 48 u32 entries, entry 20 = hardware code, entry 47 = function code, values from EMU_DEVINFO_HW / EMU_DEVINFO_FUNC | record layout modeled after the ccci component's shim (`components/ccci/tests/ccci_mdinit/shim.c`) plus mt_chip.c:92-96 for entry 47; the real eFuse values are unknown. Entry 47 changes the advertised capability (SPEC.md 2) |
| the register window is plain memory: reads echo the last write | **model only.** Real status registers would not echo writes. The stock driver's reset poll on 0xa8 (`W 0, W 0, R, W 1, R`) passes under the model only because of the echo; its real semantics are unknown. The status words the emu seeds at map time (VDEC_SYS+0, VDEC_MISC+0x104, VDEC_VLD+0xe8) belong to the decoder windows inherited from the shared emu origin; no venc test reads them |
| WAITISR injects status FRM (0x4), or EMU_VENC_IRQ_STATUS | **model only.** The kernel relays whatever the hardware ISR recorded (D1:624, 1292); on real hardware the engine sets the bit when the frame finishes |
| reads of VENC_BASE+0x98 and +0x680 answer the produced size (EMU_VENC_BYTE_COUNT, or the EMU_VENC_BYTE_SEQ list) | **model only, and the weakest link.** The kernel names `VENC_BYTE_COUNT` at +0x680 only inside an `#if 0` block (D2:270-281, define at D2:276) and marks `KVA_VENC_BYTE_COUNT_ADDR` "hybrid" (D2:324). That the H.264 path reads the produced size at +0x98 is blob evidence (SPEC.md 4c, 8.2), not kernel evidence. The rate-control tests prove the driver's *reaction* to a scripted size, not real hardware behaviour |
| ION model: fake handles (1000+), share fds (3000+), bump-allocated MVAs, mmap = anonymous memory | arbitrary choices; only their opacity matters — the driver programs `PA>>4` into registers and never interprets the values |
| ION module id 39 = "VENC" in `mm_config` | blob log evidence only (`[M4U] VENC_MODULEID(39)` from libvcodec_utility); no matching enum was found in this kernel tree's ion driver. Not verified |
| `property_get` values (`ro.hardware`="mt6737t", `ro.product.board`, `mtk.vcodec.1080p`, `ro.config.low_ram`, any key containing dump/debug/log/prof → "0") | choices; that the stock blob reads these properties is blob evidence (SPEC.md 3). Real values unknown |
| lock owner identified by a hash of the handle pointer | the kernel keys the owner on `pmem_user_v2p_video(pvHandle)` — the handle's *physical* address (D1:1149, 1179, 1240, 1265). Equivalent for the single-instance tests here; contention is not modelled (the kernel blocks until the other instance releases, D1:850-960) |
| `/dev/ion` open returns ENOENT | the tests use `mt_ion_open` like the blobs do; this models the userspace library interface, not a kernel answer |
| ioctls return immediately | the kernel waits on events with the requested timeout (D1:1280-1289); no test depends on timing |

## 3. Imperfections found by this audit (fixed in 3dc888a)

- `include/vcodec_abi.h` listed `VAL_DRIVER_TYPE_T` off by one from VP8_ENC
  on (it omitted VP8_ENC=24, shifting VC1_ADV_DEC..HEVC_DEC down by one
  against VT:122-157), and the emu's `is_dec_type`/`is_enc_type` inherited
  the same shift. Both now match the kernel header exactly. Only types 0
  and 5 are ever passed by the driver or the tests, so no test result
  changed — the full suite was re-run after the fix (53/53 identical).
- The same off-by-one exists in the peer component's copies
  (`components/vdec/include/vcodec_abi.h:64-76`,
  `components/vdec/tests/emu.c:442`). Another stream's component: flagged
  in NOTES.md, not modified here.
- Some inline comments in `venc_emu.c` quoted approximate line numbers;
  this file is the authoritative citation list.

## 4. What the tests prove, and what they cannot

`tests/run.sh` compares, per case, between the stock libraries and the open
driver on identical inputs:

1. exit codes;
2. the kernel trace **minus all `ION cache_sync` lines** — every ioctl with
   its argument fields, every register read/write (address, value, program
   order), the M4U port array;
3. the harness's semantic output — return codes, result fields
   (msg/key/bsSize), the SPS/PPS bytes, buffer sizes and physical addresses;
4. a hash of every engine-readable ION buffer taken at each WAITISR — this
   is what proves the RCPU image the open driver loaded at run time is
   byte-identical to the one the stock driver copies out of its own
   .rodata.

Limits, stated plainly:

- **The cache-op difference is whitelisted, not proven equivalent.** The
  stock driver issues `ION_CACHE_FLUSH_ALL` (type 8); the open driver issues
  by-handle `FLUSH_BY_RANGE` / `INVALID_BY_RANGE` (types 2 / 1), as the
  project brief requires (the `_USE_VA` variants crashed the phone kernel
  in the decoder stream). All cache-sync lines are excluded from the diff
  (SPEC.md 11.1).
- **The emulator never executes the RCPU image.** No bitstream is produced
  in either run; the produced-size register is answered by the model
  (section 2). The tests prove the driver's *action sequence* is identical,
  not that the hardware encodes correctly. Bitstream production is only
  testable on the phone — `tools/ct07_venctest`, see NOTES.md.
- Register semantics beyond the traced program (what the 0xa8 reset poll
  really waits for, what the engine does with each word) are unknown; the
  model's echo makes the stock driver's polls pass, which proves nothing
  about hardware.
- The register trace is captured by interposing `H264_ReadHW` /
  `H264_WriteHW` through `dlsym(RTLD_NEXT)`, which only works when the
  driver under test is a shared library; `run.sh` therefore always links
  the open driver as `libmtkoss_venc.so`. A statically linked driver would
  bypass the interposition silently.
