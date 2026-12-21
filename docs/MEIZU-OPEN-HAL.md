# Meizu open-hal map — ReMeizu modules vs CT07 stock blobs vs mtk-oss components

Source surveyed: `device/meizu/common/open-hal/ (ReMeizu LineageOS 20 tree)` (ReMeizu
Open-Source Project, Apache-2.0, 129 Soong modules in `Android.bp`, flags in
`open-hal.mk`).  Read only.  Also surveyed: `device/meizu/m5c/ (ReMeizu)`
(hwcomposer, ril, power-fleet, thermal).

CT07 reference: stock Android 6 tree `the stock system tree` (same blobs ship on
the LineageOS 18.1 image per `proprietary-files.txt`), Android 11 device tree
`the Android 11 device tree`.

## How to read the verdicts

| Verdict | Meaning |
|---|---|
| **already covered** | An mtk-oss component replaces the same CT07 file(s), differentially tested |
| **candidate** | Covers a still-closed CT07 file; needs verification against the CT07 stock blob |
| **not for MT6737** | Targets different hardware (Meizu-only, different SoC, different kernel ABI) |
| **not wanted** | IMS/VoLTE/VoWiFi/fingerprint/Meizu-only hardware — excluded by project rules |
| **wrong for CT07** | Concrete incompatibility found; must not be ported |
| **replaced by AOSP** | Android 11 already builds an open module that does the job |

## Critical context: what the Meizu code was verified against

Every ABI header in open-hal states its constants were "verified against real LOS20
**pro7s** kernel headers" (MT6757CD) and "cross-checked against m5c/MT6737M" and other
Meizu boards.  The CT07 is **MT6737T** — same SoC family as the m5c (MT6737M) but a
different variant, and *not* the primary verification target.  The mtk-oss platform
`platform/mt6735-k3.18` serves MT6735/35M/37/37M/37T with constants cited from the CT07
kernel source (`the kernel source`).  Where the two agree, a module *may* be
portable; where they disagree, it is not.

## The map

### HALs and simple daemons

| Meizu module | CT07 stock file(s) | mtk-oss component | Verdict |
|---|---|---|---|
| `lights.meizu_open` | `lib/hw/lights.mt6737t.so` | `components/lights` | already covered |
| `memtrack.meizu_open` | `lib/hw/memtrack.mt6737t.so` | `components/graphics` | already covered |
| `gps.meizu_open` | `lib/hw/gps.mt6737t.so` | `components/gps` | already covered |
| `sensors.meizu_open` | `lib/hw/sensors.mt6737t.so` | `components/sensors` | already covered |
| `vibrator.meizu_open` | `lib/hw/vibrator.default.so` | none (AOSP default) | replaced by AOSP |
| `thermal.meizu_open` | `bin/thermal`, `bin/thermald`, `bin/thermal_manager` | `components/thermal` | already covered |
| `msensord.meizu_open` | `bin/msensord` (disabled — no magnetometer) | none | delete — disabled service, absent hardware |
| `akmd09912.meizu_open` | none (CT07 has akmd09911/8963/8975, all disabled) | none | not for MT6737 — different compass chip, absent hardware |
| `compass` (flag) | `bin/msensord`, `bin/akmd09912` | none | delete — all compass daemons disabled, no magnetometer |

### Connectivity (WMT/BT/WiFi)

| Meizu module | CT07 stock file(s) | mtk-oss component | Verdict |
|---|---|---|---|
| `libbt-vendor.meizu_open` | `lib/libbt-vendor.so` | `components/connectivity` | already covered |
| `wmt_init.meizu_open` | `bin/wmt_loader` | `components/connectivity` | already covered |
| `nvram_tool.meizu_open` | none on CT07 | none | not for MT6737 — no such CT07 file |
| `connectivity` (flag) | `bin/wmt_loader`, `bin/6620_launcher`, `lib/libbt-vendor.so` | `components/connectivity` | already covered |

### Audio

| Meizu module | CT07 stock file(s) | mtk-oss component | Verdict |
|---|---|---|---|
| `audio.primary.meizu_open` | `lib/hw/audio.primary.mt6737t.so` | `components/audio` | already covered |
| `audio-dsp` (`libblisrc`, `libcvsd_codec`, `libmsbc_codec`, `libbessound`) | `lib/libblisrc.so`, `libblisrc32.so`, `libcvsd_mtk.so`, `libmsbc_mtk.so`, `libbessound_hd_mtk.so`, `libbessurround_mtk.so` | `components/adsp` | already covered — adsp *removes* these; open audio HAL needs none |
| `audio-diag-trio` (`libaudiodcrflt`, `libmtkshifter`, `libmtklimiter`, `libaed`, `libmrdump`, `libmmprofile`) | `lib/libaudiodcrflt.so`, `libmtkshifter.so`, `libmtklimiter.so` (adsp removes); `lib/libaed.so`, `libmrdump.so` (stubs); `lib/libmmprofile.so` | `components/adsp`, `components/stubs`, `components/mmclean` | already covered — mmclean deletes libmmprofile with OMX |
| `media-audio-glue` (`libstagefrighthw`, `libmtk_audio_effects`, `libmtk_audiopolicy_ext`, `libmtk_jpeg_dec_open`) | `lib/libstagefrighthw.so` (CT07); others absent | `components/mmclean` | already covered — mmclean deletes libstagefrighthw with OMX gate |
| `perf-wifi-audiocust` (`power`, `libperfservicenative`, `libaudiocustparam_open`, `mtk_wifi_nvram_tool`) | `lib/libperfservicenative.so` (stubs); `lib/libaudiocustparam.so` (adsp removes); `power` HAL — CT07 uses AOSP power HAL; `mtk_wifi_nvram_tool` absent | `components/stubs`, `components/adsp` | already covered / replaced by AOSP |
| `vcodec-util-speech` (`libvcodec_utility`, `libvcodec_oal`, `libaudio_param_parser`, `libspeech_enh`) | `lib/libvcodec_utility.so` (vdec), `lib/libvcodec_oal.so` (mmclean OMX), `lib/libspeech_enh_lib.so` (adsp), `libaudio_param_parser` absent | `components/vdec`, `components/mmclean`, `components/adsp` | already covered |

### Graphics / display

| Meizu module | CT07 stock file(s) | mtk-oss component | Verdict |
|---|---|---|---|
| `gralloc.meizu_open` | `lib/hw/gralloc.mt6737t.so` | `components/graphics` | already covered |
| `hwcomposer.meizu_open` | `lib/hw/hwcomposer.mt6737t.so` | `components/hwc` | already covered |
| `ion-gralloc-extra` (`libion_mtk`, `libgralloc_extra`, `libgpu_aux`) | `lib/libion_mtk.so`, `libgralloc_extra.so`, `libgpu_aux.so` | `components/graphics` | already covered |
| `display-gpu` (`libged`, `libm4u`, `ged_srv`, `pq_aal`) | `lib/libged.so`, `lib/libm4u.so` (covered); `bin/ged_srv` (disabled service — **delete**); `lib/libpq_cust.so`, `libpq_prot.so`, `libpqservice.so` (still closed) | `components/graphics`, `components/media` for libged/libm4u; **nothing for ged_srv/pq libs** | partly covered — ged_srv is delete, see below |
| `display-pq-aal` (`libpq_prot`, `libpq_cust`, `libaal`, `libaal_cust`) | `lib/libpq_cust.so`, `libpq_prot.so`, `libpqservice.so`; **no libaal*.so on CT07** | none | **wrong for CT07** — see below |
| `mdp-fm-bwc` (`libdpframework`, `libfmjni`, `libbwc`, `libacf`) | `lib/libdpframework.so` (still closed), `lib/libfmjni.so` (fm), `lib/libbwc.so` (media); `libacf` absent | `components/fm`, `components/media`; **nothing for libdpframework** | partly covered — libdpframework is a candidate, see below |
| `mdp-m4u-cpp-shims` (`libdpframework_cpp`, `libm4u_cpp`) | none on CT07 (no _cpp variants) | none | not for MT6737 |
| `mmutils-custom-nvram` (`libvcodec_cap`, `libmtk_mmutils`, `libcustom_nvram`, `libnvramagentclient`) | `lib/libvcodec_cap.so` (mmclean OMX), `lib/libmtk_mmutils.so` (still closed), `lib/libcustom_nvram.so` + `libnvramagentclient.so` (nvram) | `components/mmclean`, `components/nvram`; **nothing for libmtk_mmutils** | partly covered — libmtk_mmutils is camera-bound (mmclean) |

### Camera

| Meizu module | CT07 stock file(s) | mtk-oss component | Verdict |
|---|---|---|---|
| `camera.meizu_open` (camera-charger flag) | `lib/hw/camera.mt6737t.so` | `components/camera` (oss-cam3 stream) | already covered — do not edit; see `docs/MEIZU-CAMERA.md` |
| `kpoc_charger.meizu_open` | none on CT07 | none | not for MT6737 — Meizu charging animation |
| `camera-isp-pipeline` (`libcam_halsensor_open`, `libcamdrv_isp_open`, `libcam_af_open`) | `lib/libcam.halsensor.so`, `lib/libcamdrv.so`, AF part of `lib3a.so` | `components/camera` (oss-cam3) | already covered — see `docs/MEIZU-CAMERA.md` |
| `cam-3a-tuning` (`libcam_ae_open`, `libcam_awb_open`, `libcam_af_tuning_open`, `libcam_isp_tuning_open`) | `lib/lib3a.so`, `lib/libcam.hal3a.v3.so` | `components/camera` (oss-cam3) | already covered — see `docs/MEIZU-CAMERA.md` |
| `camera-3a-jpeg` (`libcam_3a_open`, `libcam_cal_open`, `libmhal_jpeg_open`) | `lib/lib3a.so`, `lib/libcam_cal.so` (absent on CT07), `lib/libmhalImageCodec.so` | `components/camera`, `components/jpeg` | already covered — see `docs/MEIZU-CAMERA.md` |
| `cam-custom-ipa` (`libcameracustom_open`, `libcamalgo_open`, `libcam_common_meizu_open`, `libmtk_cam_metadata_open`) | `lib/libcameracustom.so`, `lib/libcamalgo.so`, `lib/libcam.metadata.so` | `components/camera` (oss-cam3) | already covered — see `docs/MEIZU-CAMERA.md` |
| `cam-metadata-params` (`libcam_metadata_open`, `libcam_paramsmgr_open`) | `lib/libcam.metadata.so`, `lib/libcam.paramsmgr.so` | `components/camera` (oss-cam3) | already covered — see `docs/MEIZU-CAMERA.md` |
| `cam-feature-algo` (`libcam_hdr_mfnr_open`, `libcam_eis_fd_open`, `libcam_iopipe_open`, `libcam_sensorprovider_open`) | `lib/libcam.iopipe.so`, `libfeatureio.so`, `libfeatureiodrv.so` | `components/camera` (oss-cam3) | already covered — see `docs/MEIZU-CAMERA.md` |
| `pro7s-dualcam` (`libpro7s_dualcam`) | none on CT07 | none | not for MT6737 — Meizu Pro 7s dual camera |

### NVRAM

| Meizu module | CT07 stock file(s) | mtk-oss component | Verdict |
|---|---|---|---|
| `libnvram.meizu_open` | `lib/libnvram.so` | `components/nvram` | already covered |
| `libfile_op.meizu_open` | `lib/libfile_op.so` | `components/nvram` (installed as prebuilt from sysroot — **no open source yet**) | **wrong for CT07** — see below |
| `nvram_daemon.meizu_open` | `bin/nvram_daemon` | `components/nvram` | already covered |
| `libcustom_nvram.meizu_open` | `lib/libcustom_nvram.so` | `components/nvram` | already covered |
| `libnvramagentclient.meizu_open` | `lib/libnvramagentclient.so` | `components/nvram` | already covered |

### Modem / RIL / CCCI

| Meizu module | CT07 stock file(s) | mtk-oss component | Verdict |
|---|---|---|---|
| `ccci_mdinit.meizu_open` | `bin/ccci_mdinit` | `components/ccci` | already covered |
| `ccci_fsd.meizu_open` | `bin/ccci_fsd` | `components/ccci` | already covered |
| `libril-mtk.meizu_open` | `lib/mtk-ril.so`, `lib/librilmtk.so` | `components/ril` | already covered |
| `modem-ril` (flag) | `bin/ccci_mdinit`, `bin/ccci_fsd`, `lib/mtk-ril.so` | `components/ccci`, `components/ril` | already covered |
| `gsm0710muxd.meizu_open` | `bin/gsm0710muxd` | `components/ccci` | already covered |
| `muxreport_open.meizu_open` | `bin/muxreport` | `components/ccci` | already covered |
| `em_meta_stub.meizu_open` | none on CT07 | none | not for MT6737 — no such CT07 file |

### AGPS / GNSS

| Meizu module | CT07 stock file(s) | mtk-oss component | Verdict |
|---|---|---|---|
| `mnld.meizu_open` | `xbin/mnld` | `components/gnss` | already covered |
| `mped_fusion.meizu_open` | none on CT07 | none | not for MT6737 |
| `gnss-motion` (flag) | `xbin/mnld`, `mped_fusion` | `components/gnss` | already covered / not for MT6737 |
| `mtk_agpsd.meizu_open` | `bin/mtk_agpsd` | none (misc: conditional delete) | **wrong for CT07** — see below |
| `wlan_assistant.meizu_open` | none on CT07 | none | not for MT6737 — no such CT07 file |
| `modem-agps-daemons` (flag) | `bin/gsm0710muxd`, `bin/mtk_agpsd`, `wlan_assistant`, `em_meta_stub` | `components/ccci` (gsm0710muxd); misc (mtk_agpsd conditional delete) | mixed — see below |

### Power / thermal / sensors daemons

| Meizu module | CT07 stock file(s) | mtk-oss component | Verdict |
|---|---|---|---|
| `fuelgauged.meizu_open` | `bin/fuelgauged` | `components/fgauge` | already covered — fgauge replaces with no-op (kernel has no CONFIG_MTK_HAFG_20) |
| `thermal_manager.meizu_open` | `bin/thermal_manager` | `components/thermal` | already covered |
| `sysenv_tool.meizu_open` | none on CT07 | none | not for MT6737 |
| `power-system` (flag) | `bin/fuelgauged`, `bin/thermal_manager`, `sysenv_tool` | `components/fgauge`, `components/thermal` | already covered / not for MT6737 |
| `thermal-stack` (`libmtcloader`, `thermalloadalgod`, `thermal_manager_v2`, `thermald`) | `bin/thermald` (thermal); others absent on CT07 | `components/thermal` | already covered / not for MT6737 |
| `power.meizu_open` | CT07 uses AOSP power HAL | none | replaced by AOSP |

### Security (keymaster / gatekeeper / fingerprint / DRM)

| Meizu module | CT07 stock file(s) | mtk-oss component | Verdict |
|---|---|---|---|
| `android.hardware.keymaster@4.0-impl.meizu_open` | CT07 A11 uses **AOSP** `android.hardware.keymaster@3.0-impl` (device.mk:114) | none needed | **replaced by AOSP** — wrong version (4.0 vs 3.0), wrong hardware (Meizu TEE/RPMB) |
| `android.hardware.gatekeeper@1.0-impl.meizu_open` | CT07 A11 has **no gatekeeper** in manifest/device.mk/proprietary-files | none needed | **replaced by AOSP** — AOSP software gatekeeper exists; CT07 doesn't declare one |
| `gatekeeper.meizu_open` (security-fp flag) | none on A11 | none | not wanted — fingerprint group |
| `fingerprint.meizu_open` | none on CT07 | none | **not wanted** — project rules exclude fingerprint |
| `teei_daemon.meizu_open` | none on CT07 | none | not for MT6737 — Trustonic TEE, Meizu-only |
| `libdrm_clearkey_meizu_open.meizu_open` | CT07 uses AOSP clearkey | none | replaced by AOSP |
| `libmtk_rpmb_open.meizu_open` | none on CT07 (no RPMB device) | none | not for MT6737 |
| `security-keymaster-drm` (flag) | keymaster@4.0, gatekeeper@1.0, clearkey, rpmb | none | **replaced by AOSP** — see detailed analysis below |
| `security-fp` (flag) | fingerprint, gatekeeper, teei_daemon | none | **not wanted** — fingerprint excluded by rules |

### Video codecs (OMX / vcodec)

| Meizu module | CT07 stock file(s) | mtk-oss component | Verdict |
|---|---|---|---|
| `libMtkOmxCore.meizu_open` | `lib/libMtkOmxCore.so` | `components/mmclean` | already covered — mmclean deletes with OMX gate |
| `libvcodecdrv.meizu_open` | `lib/libvcodecdrv.so` | `components/vdec` | already covered |
| `omx-vcodec` (flag) | `lib/libMtkOmxCore.so`, `lib/libvcodecdrv.so` | `components/mmclean`, `components/vdec` | already covered |
| `omx-vdec-venc-open` (`libMtkOmxVdecEx`, `libMtkOmxVenc`) | `lib/libMtkOmxVdecEx.so`, `lib/libMtkOmxVenc.so` | `components/mmclean`, `components/venc` | already covered |
| `vcodec-hw-open` (`libMtkOmxVdecEx_open`, `libMtkOmxVenc_open`, `libMtkOmxAdec_open`, `libmtk_vcodec_drv_open`) | same OMX/vcodec files | `components/mmclean`, `components/vdec`, `components/venc` | already covered |
| `libMtkOmxAdec_open.meizu_open` | `lib/libMtkOmx*Dec.so` family | `components/mmclean` | already covered — OMX delete |

### IMS / VoLTE / VoWiFi / ViLTE — **OFF LIMITS**

| Meizu module | CT07 stock file(s) | Verdict |
|---|---|---|
| `volte_imcb.meizu_open` | `bin/volte_imcb` | **not wanted** — project rules |
| `volte_ua.meizu_open` | none on CT07 | **not wanted** — project rules |
| `epdg_wfca.meizu_open` | `bin/epdg_wod` | **not wanted** — project rules |
| `volte-ims` (flag) | `bin/volte_imcb`, `volte_ua`, `epdg_wfca` | **not wanted** — project rules |
| `volte-ims-media` (`libimsma_open`, `mtkmal_open`) | `lib/libmal.so` family | **not wanted** — project rules |
| `telephony-ims-stack` (`libmtk_ril_at_open`, `libmtk_sim_usim_open`, `volte_stack_open`, `muxreport_open`) | `lib/libmal*.so`, `libmtk_vt_*.so` | **not wanted** — project rules; muxreport already covered by ccci |
| `libmtk_ril_at_open.meizu_open` | RIL AT channel | **not wanted** — IMS-adjacent |
| `libmtk_sim_usim_open.meizu_open` | SIM/USIM | **not wanted** — IMS-adjacent |
| `volte_stack_open.meizu_open` | VoLTE stack | **not wanted** — project rules |

### Meizu-only hardware

| Meizu module | Verdict |
|---|---|
| `libpro7s_hifi_smartpa.meizu_open` | not for MT6737 — Pro 7s smart PA |
| `pro7s_hwctl.meizu_open` | not for MT6737 — Pro 7s hardware control |
| `pro7s-hw` (flag) | not for MT6737 |
| `libpro7s_dualcam.meizu_open` | not for MT6737 — Pro 7s dual camera |
| `pro7s-dualcam` (flag) | not for MT6737 |
| `libremeizu_a15_drm_open.meizu_open` | not for MT6737 — A15 AIDL bridge |
| `libremeizu_a15_iio_open.meizu_open` | not for MT6737 — A15 AIDL bridge |
| `libremeizu_a15_thermal_open.meizu_open` | not for MT6737 — A15 AIDL bridge |
| `libremeizu_a15_vib_lights_open.meizu_open` | not for MT6737 — A15 AIDL bridge |
| `a15-aidl-bridge` (flag) | not for MT6737 |
| `libacf.meizu_open` | not for MT6737 — no libacf.so on CT07 |
| `kpoc_charger.meizu_open` | not for MT6737 — Meizu charging animation |

---

## Detailed candidate analysis

### 1. display-pq-aal — **WRONG for CT07** (struct layout mismatch)

The Meizu `mtk_display_pq_aal_abi.h` defines `mtk_disp_pq_param_t` with an extra
`u4ColorLUT` field (60 bytes total), which its own comment attributes to
"pro7s/MT6757".  The CT07 MT6737T kernel's `DISP_PQ_PARAM`
(`kernel: drivers/misc/mediatek/video/mt6735/dispsys/ddp_drv.h:75-85`)
has **no** `u4ColorLUT` field — it is 56 bytes:

```
CT07 kernel:  u4SHPGain, u4SatGain, u4PartialY, u4HueAdj[4], u4SatAdj[4],
              u4Contrast, u4Brightness, u4Ccorr                    = 56 bytes
Meizu header: same + u4ColorLUT                                     = 60 bytes
```

Because `_IOW(magic, nr, type)` encodes `sizeof(type)` in the ioctl number, the
Meizu code would compute **different ioctl numbers** for `DISP_IOCTL_SET_PQPARAM`
(nr 60) and `DISP_IOCTL_GET_PQPARAM` (nr 61) than the CT07 kernel expects.  The
AAL structs (`DISP_AAL_HIST`, `DISP_AAL_PARAM`, `DISP_AAL_INITREG`) and gamma/ccorr
structs do match (AAL_HIST_BIN=33, AAL_DRE_POINT_NUM=29, GAMMA_LUT_SIZE=512 verified
against CT07 kernel `ddp_aal.h` and `ddp_gamma.h`), but the PQ param struct does not.

Additionally, CT07 has **no** `libaal.so` / `libaal_cust.so` — the AAL userspace
library doesn't exist on this phone.  The CT07 PQ files are `libpq_cust.so`,
`libpq_prot.so`, `libpqservice.so`, all loaded by the still-closed
`libdpframework.so` and the disabled `bin/pq` (mmclean verdict: delete bin/pq,
keep pq libs closed while the camera chain stays closed).

**Verdict: wrong for CT07. Do not port.**  The PQ param struct would need the
`u4ColorLUT` field removed and every ioctl number re-verified against the CT07
kernel before any part could be used.

### Compilation evidence (armcc + gcc, this stream)

The struct size mismatch was verified by compilation, not just reading:

```
$ gcc struct_check.c && ./struct_check
CT07   DISP_PQ_PARAM size: 56
Meizu  mtk_disp_pq_param_t size: 60
CT07   SET_PQPARAM ioctl: 0x4038783c
Meizu  SET_PQPARAM ioctl: 0x403c783c
Match: NO — DIFFERENT IOCTL NUMBERS
```

The Meizu `pq_open.c` was also compiled with `armcc -DMTK_BUILD_PQ_PROT` (it
builds cleanly for 32-bit ARM).  Its exported symbols were compared against the
CT07 stock `libpq_prot.so`:

| | Meizu `pq_open` (armcc) | CT07 stock `libpq_prot.so` |
|---|---|---|
| Interface | C: `mtk_pq_prot_open`, `mtk_pq_prot_apply_*`, ... | C++: `CPQDCFW::*`, `CPQDSFW::*`, `CPQDCHistogram::*` (`_ZN7CPQDCFW...`) |
| Symbol overlap | **zero** | **zero** |

The Meizu replacement exports a completely different C API.  The CT07 closed
camera and dpframework libraries import the C++ symbols; the Meizu library
cannot satisfy a single one of those imports.

### 2. nvram-daemon libfile_op — **WRONG for CT07** (signature and export mismatches)

The Meizu `libnvram_open.c` compiled with `-DMTK_BUILD_FILE_OP` exports a
`libfile_op` implementation, but:

| Function | CT07 stock signature (nvram SPEC.md) | Meizu signature | Match? |
|---|---|---|---|
| `FileOp_BackupToBinRegion_All_Ex` | `(void)` | `(int reserved)` | **NO** |
| `FileOp_GetCleanBootFlag` | `(void)` returns bool | `(unsigned int *pCleanBootFlag)` | **NO** |
| `FileOp_CheckBackUpResult` | `(bool checkCleanBoot)` | `(void)` | **NO** |
| `FileOp_RestoreFromBinRegion_ToFile` | `(void)` | **missing** | **NO** |
| `FileOp_RestoreFromBinRegionForDM` | `(void)` | **missing** | **NO** |
| `FileOp_BackupToBinRegionForDM` | `(void)` | **missing** | **NO** |
| `FileOp_BackupDataToFiles` | `(void)` | **missing** | **NO** |
| `FileOp_RestoreFromFiles` | `(void)` | **missing** | **NO** |
| `FileOp_RestoreData_All` | `(void)` | **missing** | **NO** |
| `FileOp_BackupData_Special` | `(void)` | **missing** | **NO** |
| `FileOp_CheckFileExist` | `(void)` | **missing** | **NO** |
| `Fileop_SetBackupFileNum` | `(int num)` | **missing** | **NO** |
| `FileOp_GetBadBlockBitMap` | `(void)` | **missing** | **NO** |
| `FileOp_CreateBinRegionBadBlockBitMap` | `(void)` | **missing** | **NO** |
| `change_md_nvram_attr` | `(void)` (2-byte `bx lr` no-op at 0x3810) | **missing** | **NO** |

The Meizu header cites "pro7s libfile_op.so FileOp_SetCleanBootFlag (0x2a6c)" —
the CT07 stock address is 0x22e8 (nvram SPEC.md).  The Meizu implementation was
verified against the MT6757 Pro 7s blob, not the MT6737T CT07 blob.  The NVRAM
geometry, LID mapping and backup-file list are SoC-specific.

The CT07 libfile_op also handles identity-bearing records (`BT_Addr`, `WIFI` MACs)
in its clean-boot restore path — the project rules put IMEI/MAC/serial writes
off-limits, and the mtk-oss nvram NOTES state the clean-boot branch "is not safe
to reimplement yet."

**Verdict: wrong for CT07. Do not port.**  The mtk-oss nvram component already
covers every other file in the NVRAM stack with differential tests; libfile_op
remains closed for the reasons documented in `components/nvram/NOTES.md` and
`components/misc/NOTES.md`.

### 3. security-keymaster-drm — **REPLACED BY AOSP** on CT07 Android 11

The CT07 Android 11 device tree (`device tree: device.mk:114-115`)
installs:

```
android.hardware.keymaster@3.0-impl   # AOSP software implementation
android.hardware.keymaster@3.0-service
```

These build from `hardware/interfaces/keymaster/3.0/default/` in the Android 11
tree — the AOSP software keymaster (keystore-backed, no TEE).  The manifest
declares `android.hardware.keymaster` version **3.0** (hwbinder).

The Meizu module targets keymaster@**4.0** with RPMB and a TEE — a different
HAL version and different hardware.  CT07 has no RPMB device and no TEE.

Gatekeeper: the CT07 Android 11 tree has **no** gatekeeper entry in device.mk,
manifest.xml, or proprietary-files.txt.  The stock Android 6 `bin/gatekeeperd`
and `lib/libgatekeeper.so` do not ship on the A11 image.  AOSP provides a
software gatekeeper at `hardware/interfaces/gatekeeper/1.0/software/` if one is
ever needed.

**Verdict: replaced by AOSP.**  Nothing to port.

### 4. modem-agps-daemons mtk_agpsd — **WRONG for CT07** (protocol incompatibility)

The stock CT07 `bin/mtk_agpsd` is a full **SUPL** (Secure User Plane Location)
client: `NEEDED` includes `libssl.so`, `libcrypto.so`, `libicuuc.so`,
`libnetd_client.so`; strings include `SUPL_PROTO_ERR_*`, `AUTH_SUPL_INIT_FAILURE`.
It talks the OMA SUPL protocol over TCP to a SUPL Location Platform (SLP) server.

The Meizu `mtk_agpsd_open.c` explicitly "eliminates all proprietary SUPL
certificates, legacy SSLv3_client_method / libicuuc55/56 shims" and instead
implements a **custom CRC-32 authenticated binary protocol** over local
`AF_UNIX SOCK_DGRAM` sockets (`agps_mnl`/`mnl_agps`).  This is a different
protocol on different sockets — it cannot interoperate with the stock `mnld`
or the stock AGPS infrastructure.

The mtk-oss `components/misc/NOTES.md` already verdicts `bin/mtk_agpsd`,
`bin/slpd`, `bin/wifi2agps` as **conditional delete**: the open `mnld`
(`components/gnss`) accepts the AGPS message ids 0x7D-0x89 and logs them without
applying; the owner reports the phone fixes without AGPS.  No replacement code
sends positions anywhere.

**Verdict: wrong for CT07. Do not port.**  The correct path is the conditional
delete already documented in `components/misc/NOTES.md`.

### 5. display-gpu ged_srv — **DELETE** (disabled service, incompatible replacement)

`bin/ged_srv` ships in the CT07 A11 image (`proprietary-files.txt:127`) but is a
**disabled** service (`init.mt6735.rc:788-792`: `service ged_srv /system/bin/ged_srv`
with `class core`, `user system`, `group system`, `disabled`).  Nothing starts it.

The device tree's own open libged stub (`open/gfx/src/stubs/ged.c`) already
documents the situation: the DVFS policy engine is deliberately not reproduced,
`bin/ged_srv` is the only caller of the DVFS entry points (`ged_dvfs_probe`,
`ged_dvfs_set_vsync_offset`), and those are no-ops returning 0 in the open stub —
"with no policy in userspace the kernel's own devfreq governor stays in charge."

The Meizu `ged_srv.meizu_open` (built from `display-gpu/ged_m4u_open.c` with
`-DMTK_BUILD_GED_SRV`) is a **command-line tool** ("Standalone GED DVFS Service
CLI", accepts `--boost`/`--target-fps`/`--board` arguments, has a DRY-RUN mode)
with "Strictly DT_NEEDED = [libc.so, libm.so] (zero binder/libcutils/C++ deps)".
The stock CT07 `bin/ged_srv` is a **C++ binder service** ("GED DVFS Service",
`NEEDED` libbinder.so, libui.so, libgui.so, libutils.so, registers with
`defaultServiceManager()`).  These are completely different programs — the
Meizu replacement does not implement the binder interface at all.

**Verdict: delete.**  The service is disabled, the open libged stub already
no-ops its only calls, and the Meizu replacement is an incompatible CLI tool.
Do not port.  The file can be dropped from the image by removing the disabled
rc block — same pattern as `bin/pq` (mmclean verdict: delete).

### 6. libdpframework (mdp-fm-bwc) — **candidate, blocked on camera**

`lib/libdpframework.so` is still closed on CT07.  The mmclean NOTES say: "users
are the closed camera libraries, dead `bin/pq`, stock hwc and stock `libgpu_aux`;
the **open** hwc and graphics components reference it nowhere."  The camera
component NOTES say: "A command-queue client (`/proc/mtk_cmdq`), not an MDP
driver; this kernel has no MDP device."

The Meizu `libdpframework.meizu_open` is a candidate in principle.  The CMDQ
kernel ABI basics match: both use `/proc/mtk_cmdq`, CMDQ v2 driver, and the
engine count matches (CT07 kernel `mt6735/cmdq_engine.h` has 51 engines +
`CMDQ_MAX_ENGINE_COUNT`; Meizu header says `CMDQ_MAX_ENGINE_COUNT = 51`).
However:

- The Meizu code was verified against pro7s (MT6757) CMDQ driver, not the CT07
  MT6737T CMDQ.  The engine *set* differs (MT6757 has different display/MDP
  engines than MT6735), so individual engine IDs and ioctl structures would
  need verification.
- Its only live users on CT07 are the closed camera libraries — replacing it
  has no effect until the camera stack is open (oss-cam3 stream).
- The re-media peer stream (`an unpublished libdpframework study`)
  already has a partial open replacement in progress (SPEC.md + 980 lines of
  src, no NOTES.md yet — early stage).

**Verdict: candidate, blocked. Not ported this round.**  The re-media peer
stream's effort takes precedence; the Meizu module would need its CMDQ ABI
re-verified against the CT07 kernel before any code could be harvested.

### 7. Camera modules — **deferred to oss-cam3**

All camera modules (`camera-isp-pipeline`, `cam-3a-tuning`, `camera-3a-jpeg`,
`cam-custom-ipa`, `cam-metadata-params`, `cam-feature-algo`) map to CT07 files
that the oss-cam3 stream owns in `components/camera`.  Per the stream rules,
this stream does not edit that component.  Findings are in
`docs/MEIZU-CAMERA.md`.

---

## Summary statistics

| Verdict | Count (of 129 modules) |
|---|---|
| already covered | ~55 |
| replaced by AOSP | ~6 |
| not for MT6737 (Meizu-only hardware / absent files) | ~25 |
| not wanted (IMS/VoLTE/fingerprint) | ~12 |
| wrong for CT07 (concrete incompatibility) | 4 modules (display-pq-aal, libfile_op, mtk_agpsd, ged_srv) |
| delete (disabled service / absent hardware) | ged_srv, all sensor daemons (msensord, akmd*, etc.) |
| candidate (needs verification) | 1 (libdpframework, blocked on camera) |
| deferred to oss-cam3 (camera) | ~26 |

## Additional finding: sensor daemons are all disabled

The CT07 A11 rc (`init.mt6735.rc:960-1040`) declares every sensor daemon as
`disabled`, with the comment "No magnetometer on this phone":

```
service msensord /system/bin/msensord       disabled  (oneshot)
service s62xd /system/bin/s62xd             disabled
service ami304d /system/bin/ami304d         disabled
service memsicd /system/bin/memsicd         disabled
service memsicd3416x /system/bin/memsicd3416x  disabled
service akmd8975 /system/bin/akmd8975       disabled
service akmd8963 /system/bin/akmd8963       disabled
service akmd09911 /system/bin/akmd09911     disabled
service bmm050d /system/bin/bmm050d         disabled
service bmm056d /system/bin/bmm056d         disabled
service qmc5983d /system/bin/qmc5983d       disabled
service orientationd /system/bin/orientationd  disabled
service AcdApiDaemon /system/bin/AcdApiDaemon  disabled
service geomagneticd /system/bin/geomagneticd  disabled
```

The CT07 has no magnetometer/compass hardware.  These daemons are **delete**
candidates (drop the disabled rc blocks and the files), not replacement
candidates.  The Meizu `msensord.meizu_open` and `akmd09912.meizu_open` target
hardware the CT07 does not have.

## What would settle the open questions

1. **libdpframework**: check the CT07 kernel CMDQ driver engine set
   (`kernel: drivers/misc/mediatek/cmdq/v2/mt6735/cmdq_engine.h`)
   against the Meizu ABI header engine-by-engine, then differential-test against
   the stock `libdpframework.so`.  Blocked until the camera stack opens (oss-cam3)
   since all live users are closed camera libraries.  The re-media peer stream
   has a partial replacement in progress.
2. **display-pq-aal**: if the PQ struct is fixed (drop `u4ColorLUT`), the AAL
   and gamma/ccorr parts may become portable — but CT07 has no libaal.so user,
   so there is nothing to replace.  The PQ libs (libpq_cust/prot/pqservice) stay
   closed while libdpframework stays closed (mmclean verdict).
3. **Sensor daemons**: all disabled in the A11 rc ("No magnetometer on this
   phone").  Delete candidate: drop the disabled rc blocks and the files.  No
   replacement code needed.
