# Meizu open-hal camera modules — findings for the oss-cam3 stream

Read-only survey of `device/meizu/common/open-hal/ (ReMeizu LineageOS 20 tree)` camera
modules, mapped against the CT07 stock camera blobs and the current state of
`components/camera`.  This stream (oss-meizu) does not edit `components/camera`;
these notes are for the oss-cam3 stream to use or ignore.

## Modules and their CT07 targets

| Meizu module (directory) | Files | CT07 stock target | Current mtk-oss state |
|---|---|---|---|
| `camera-isp-pipeline` | `cam_halsensor_open.c` (1503 ln), `cam_isp_af_open.c` (1871 ln), `mtk_camera_isp_abi.h` (2140 ln) | `lib/libcam.halsensor.so`, `lib/libcamdrv.so`, AF part of `lib3a.so` | `components/camera` has open sensor control (`src/isp.c`, `src/pipe.c`) and TG register extraction; `libcam.halsensor.so` "partly replaced" |
| `cam-3a-tuning` | `cam_ae_open.c` (507 ln), `cam_awb_open.c` (415 ln), `cam_af_open.c` (507 ln), `cam_isp_tuning_open.c` (500 ln) | `lib/lib3a.so`, `lib/libcam.hal3a.v3.so` | `components/camera` has open 3A (`src/threea.c`: gray-world AWB, mean-luma AE) |
| `camera-3a-jpeg` | `cam_3a_open.c` (1494 ln), `cam_cal_open.c` (653 ln), `cam_jpeg_open.c` (1166 ln) | `lib/lib3a.so`, `lib/libmhalImageCodec.so`, JPEG encode chain | `components/jpeg` has open encoder (`libmtkoss_jpeg`, differential vs `libJpgEncPipe.so`) |
| `cam-custom-ipa` | `cam_custom_open.c` (968 ln), `cam_algo_ipa_open.c` (737 ln), `cam_common_meizu_open.c` (737 ln), `cam_metadata_open.c` (719 ln) | `lib/libcameracustom.so` (5.1 MB, mostly tuning data), `lib/libcamalgo.so` (6.7 MB), `lib/libcam.metadata.so` | camera NOTES: `libcameracustom.so` "keep closed — almost entirely data"; `libcamalgo.so` "partly replaced" |
| `cam-metadata-params` | `cam_metadata_open.c` (1227 ln), `cam_paramsmgr_open.c` (1442 ln), `mtk_cam_meta_params_abi.h` (1457 ln) | `lib/libcam.metadata.so`, `lib/libcam.paramsmgr.so` | Part of the closed `libcam.*` family; delete candidates once open HAL is installed |
| `cam-feature-algo` | `libcam_hdr_mfnr_open`, `libcam_eis_fd_open`, `libcam_iopipe_open`, `libcam_sensorprovider_open` | `lib/libcam.iopipe.so`, `libfeatureio.so`, `libfeatureiodrv.so` | All in the closed `libcam.*` family |

## Quality assessment

The Meizu camera code is clean-room C11 with algorithmic implementations
(gray-world AWB with Planckian locus CCT estimation, 16x16 luma-weighted AE with
anti-banding, etc.).  It is **not** a binary-compatible replacement for the stock
blobs — it exports different symbols (`libcam_3a_open.meizu_open.so` etc.) and
implements different algorithms.  It targets Meizu sensor configurations
(e.g. "Dual-sensor (PRO 7 IMX386 RGB + IMX386 Mono) exposure synchronization").

The mtk-oss `components/camera` already has its own open 3A (`src/threea.c`) with
the same algorithmic approach (gray-world AWB, mean-luma AE) but driving the
CT07-specific sensor ioctls (feature ioctls 3004/3006, SPEC.md §12), differentially
tested against the emulated kernel.

**Nothing here is a drop-in replacement.**  The Meizu camera modules would need:
1. Retargeting to CT07 sensor hardware (the CT07 uses different sensors than any
   Meizu board — check `devices/ctyon-ct07/` for the sensor config).
2. Binary-compatible interface matching against the specific CT07 stock blobs
   (the stock `lib3a.so` exports C++ interfaces, not the Meizu C ABI).
3. Differential tests against the CT07 stock blobs under `run32`.

## What might be worth harvesting

- The **AE anti-banding** logic (50/60 Hz flicker quantization with residual gain
  transfer) in `cam_ae_open.c` — the mtk-oss open 3A may not have this yet.
- The **Planckian locus CCT estimator** in `cam_awb_open.c` — more sophisticated
  than plain gray-world.
- The **ISP tuning parameter structures** in `mtk_camera_isp_abi.h` — if the
  ioctl numbers and struct layouts match the CT07 kernel
  (`kernel: drivers/misc/mediatek/camera/`), they could save
  reverse-engineering time.  **Not verified against CT07 kernel.**

All of the above is unverified against CT07 hardware and stock blobs.
