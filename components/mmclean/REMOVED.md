# REMOVED.md: the device-tree changes that drop each group

Everything below is a change to the Android 11 device tree
(`device-a11-open` here), not something this component builds.  `component.mk`
only marks the files in `MTKOSS_REPLACED_FILES` (so the vendor makefile
leaves them out) when the matching `MTKOSS_MMCLEAN_*` gate is set; the
changes listed here are the preconditions that make the removal safe.
`tests/run.sh` re-verifies every "nothing loads it" claim against the stock
tree after applying these removals to its loader graph.

## 1. The OMX stack (`MTKOSS_MMCLEAN_DROP_OMX=1`)

Files dropped (also listed in `component.mk`): `bin/MtkCodecService`,
`etc/media_codecs.xml`, `etc/media_codecs_mediatek_audio.xml`,
`etc/media_codecs_mediatek_video.xml`, `etc/media_codecs_performance.xml`,
`etc/mtk_omx_core.cfg`, `lib/libBnMtkCodec.so`, all `lib/libMtkOmx*.so`,
`lib/libstagefrighthw.so`, `lib/libHEVCdec_sa.ca7.android.so`,
`lib/libJpgDecPipe.so`, `lib/libmhalImageCodec.so`, `lib/libmmprofile.so`,
`lib/libSwJpgCodec.so`, `lib/libvp9dec_sa.ca7.so`, `lib/liblic_divx.so`,
`lib/liblic_s263.so`.

Required companion changes:

1. `manifest.xml`: remove the `android.hardware.media.omx` HAL entry.
   Otherwise clients wait for a service that has nothing to serve.
2. `system.prop`: add `vendor.media.omx=0`.  This is the load kill switch
   (`OMXMaster.cpp:71`): without it the still-running omx@1.0 service (it is
   force-included by `base_vendor.mk:44` and cannot be removed from a device
   makefile) dlopens `libstagefrighthw.so` at start and fails noisily.
3. `proprietary-files.txt`: remove the `etc/media_codecs*.xml` and
   `etc/mtk_omx_core.cfg` entries and the library entries listed above.
   AOSP's own `media_codecs_sw.xml` is installed as `/system/etc/media_codecs.xml`
   (`frameworks/av/media/libstagefright/data/Android.bp:3-4`) and declares
   the `c2.android.*` software codecs; keep the device's
   `media_codecs_google_audio.xml` / `media_codecs_google_video_le.xml`
   copies (`device.mk:157-158`) and add an include of
   `components/vdec/configs/media_codecs_mtkoss.xml` from the device's own
   `media_codecs.xml` if the open HW H.264 decoder should rank first.
4. `rootdir/init.mt6735.rc`: remove the `service MtkCodecService` block
   (line 1148).  Nothing else starts it and its only client
   (`libMtkOmxApeDec.so`) is gone.
5. `BoardConfig.mk`: remove the shim lines for `libMtkOmxVdecEx.so` and
   `libMtkOmxVenc.so` (lines 181-183 area); the files they shim are gone.
6. `device.mk`: the seccomp policy copy at lines 160-162 exists "for the
   stock MTK OMX components in mediacodec"; it can go with them.
7. Formats lost: SPEC.md section 4 (VC1, DivX/Xvid/S263, ADPCM, WMA, APE,
   ALAC, AC3/E-AC3 decode; Vorbis/ADPCM encode; secure AVC).  This is the
   owner's trade-off to confirm before enabling the gate.

## 2. Mobile TV (`MTKOSS_MMCLEAN_DROP_DAEMONS=1`, stub always built)

- `proprietary-files.txt`: remove `bin/matv`.  No rc starts it, the kernel
  has no MATV driver and `/dev/MATV` is never created (SPEC.md section 6).
- `lib/libmatv_cust.so` is replaced by the open stub this component builds
  (no gate needed; the soname stays for `libcamdrv.so`'s `DT_NEEDED`).
- Optional: drop the `#MATV` chmod/chown lines at `init.mt6735.rc:497-499`.

## 3. guiext (`MTKOSS_MMCLEAN_DROP_GUIEXT=1`)

Preconditions: `MTKOSS_MMCLEAN_DROP_OMX=1` **and** the open hwc enabled
(`CT07_OPEN_PARTS` includes `hwc`, or `MTKOSS_COMPONENTS` includes `hwc`),
because the stock `hwcomposer.mt6737t.so` is the last staying loader of
`libgui_ext.so` (SPEC.md section 5).

- `proprietary-files.txt`: remove `bin/guiext-server` and
  `lib/libgui_ext.so` (they leave together: the daemon links the library).
- `BoardConfig.mk`: remove the `libgui_ext.so` shim line.
- No rc starts `guiext-server` today; nothing else changes.

## 4. Dead daemons (`MTKOSS_MMCLEAN_DROP_DAEMONS=1`)

- `proprietary-files.txt`: remove `bin/mmp` (no rc starts it; it writes
  `/sys/kernel/debug/mmprofile/mmp` directly and links no mmprofile library).
- `bin/pq`: already covered by `components/stubs/REMOVED.md` (service
  disabled at `init.mt6735.rc:814`, no `start pq` trigger anywhere); remove
  it from `proprietary-files.txt` there.  The `libpq_*` libraries stay while
  the closed camera's `libdpframework.so` links them.

## 5. Widevine L3 (`MTKOSS_MMCLEAN_DROP_WVDRM=1`)

- `proprietary-files.txt`: remove `vendor/lib/libwvdrm_L3.so` and
  `vendor/lib/libWVStreamControlAPI_L3.so`.  Nothing loads them on Android
  11 (SPEC.md section 7).  Keep them closed instead if the owner wants
  Widevine L3; this project does not reverse DRM.
- Adjacent, not in this stream's list: `lib/libdrmmtkwhitelist.so` has no
  referencer either; decide it with the DRM stream.

## 6. What must stay (do not remove)

- `lib/libvcodecdrv.so`, `lib/libvcodec_utility.so`, `lib/libvcodec_oal.so`,
  `lib/libvcodec_cap.so`, `lib/libmtk_drvb.so` — hard-linked by the closed
  camera's `libdpframework.so` chain (SPEC.md section 5).
- `lib/libmp4enc_sa.ca7.so`, `lib/libvp8dec_sa.ca7.so`,
  `lib/libvc1dec_sa.ca7.so` — hard links of `libvcodecdrv.so`; inert but
  required at its load time.
- `lib/libh264enc_sa.ca7.so`, `lib/libh264enc_sb.ca7.so`,
  `lib/libhevce_sb.ca7.android.so`, `lib/libmp4enc_xa.ca7.so`,
  `lib/libvp8enc_sa.ca7.so` — soft-loaded by the staying `libvcodecdrv.so`.
- `lib/libdpframework.so`, `lib/libpq_cust.so`, `lib/libpq_prot.so`,
  `lib/libpqservice.so`, `lib/libmtkjpeg.so`, `lib/libJpgEncPipe.so`,
  `lib/libcam_mmp.so`, `lib/libmtk_mmutils.so` — the closed camera HAL's
  chain; they leave when the camera stream opens the HAL, not before.
- `lib/libgui_ext.so` until section 3's preconditions hold.
