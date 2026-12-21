# mmclean NOTES: state of every blob of the oss-mm stream

No phone was attached.  Nothing here has been run on the CT07.  What was
done: the stock tree, the Android 11 source, the kernel source and the
device tree were read, and `tests/run.sh` re-checks every claim below
mechanically against those trees (232 checks, all passing at commit time).
What was only read in disassembly/strings or not settled at all is marked.

## 1. Verdict for each blob

The machine-readable form of this table is `tests/expected.tsv`; the test
fails if the computed loader graph ever disagrees with it.

### OMX stack — **delete** (gate `MTKOSS_MMCLEAN_DROP_OMX`, REMOVED.md section 1)

As built today the Android 11 image loads the whole stack (SPEC.md section 1:
manifest entry, `base_vendor.mk:44`, stock `media_codecs.xml` Include chain,
`OMXMaster.cpp:62-71`, `libstagefrighthw.so` → `libMtkOmxCore.so` →
`mtk_omx_core.cfg`, enabled `MtkCodecService` rc service, BoardConfig shims).
After the REMOVED.md changes nothing references these files:

| blob | verdict | note |
|---|---|---|
| `lib/libMtkOmxCore.so` | delete | the cfg-driven loader of all components |
| `lib/libMtkOmxVdecEx.so` | delete | HW H.264 decode is replaced by `components/vdec` (`c2.mtkoss.avc.decoder`); other formats by AOSP C2 (SPEC.md 4) |
| `lib/libMtkOmxVenc.so` | delete | encode via `c2.android.*` software encoders |
| `lib/libMtkOmxMp3Dec.so`, `FlacDec`, `G711Dec`, `GsmDec`, `RawDec` | delete | covered by `c2.android.mp3/flac/g711/gsm/raw.decoder` |
| `lib/libMtkOmxVorbisEnc.so`, `AdpcmDec.so`, `AdpcmEnc.so`, `AlacDec.so`, `ApeDec.so` | delete | formats lost (Vorbis/ADPCM encode, ADPCM/ALAC/APE decode) — SPEC.md 4, owner's call |
| `lib/libstagefrighthw.so` | delete | soft risk: AOSP `libstagefright_omx.so` still carries the dlopen string; neutralised by `vendor.media.omx=0` |
| `bin/MtkCodecService`, `lib/libBnMtkCodec.so` | delete | only client was `libMtkOmxApeDec.so` (APE) |
| `etc/media_codecs.xml`, `etc/media_codecs_mediatek_*.xml`, `etc/media_codecs_performance.xml`, `etc/mtk_omx_core.cfg` | delete | replaced by AOSP's `media_codecs_sw.xml` + the device's own list |

### Software video decoders — **replaced by AOSP** (VP8/VP9/HEVC) / **delete** (files)

All four are software, proven by their exported `*SwDec*` symbols, embedded
armcc build lines (VP8) and the absence of any `eHal*`/`eVal*` import — only
`libvcodecdrv.so` programs the VDEC registers (SPEC.md section 2):

| blob | verdict | note |
|---|---|---|
| `lib/libvp8dec_sa.ca7.so` | keep closed (inert) | hard link of the staying `libvcodecdrv.so`; function replaced by `c2.android.vp8.decoder` |
| `lib/libvc1dec_sa.ca7.so` | keep closed (inert) | hard link of `libvcodecdrv.so`; VC1 decode is lost (no AOSP decoder) |
| `lib/libvp9dec_sa.ca7.so` | delete (with OMX) | soft-loaded only by `libvcodecdrv.so`; risk documented |
| `lib/libHEVCdec_sa.ca7.android.so` | delete (with OMX) | soft-loaded only; replaced by `c2.android.hevc.decoder` |
| `lib/liblic_divx.so`, `lib/liblic_s263.so` | delete (with OMX) | DivX/S263 license checks, soft-loaded on a decode request nothing makes anymore; not reversed, just not shipped |

MT6737 has no hardware VP8/VP9/HEVC decode path in this stack: the kernel
driver is a generic ioctl pass-through and only `libvcodecdrv.so` holds a
register program (H.264/MP4 class, `components/vdec`).

### JPEG — **partly delete, partly still closed**

| blob | verdict | note |
|---|---|---|
| `lib/libmhalImageCodec.so` | delete (with OMX) | only loader was `libMtkOmxVdecEx.so` (thumbnails) |
| `lib/libJpgDecPipe.so` | delete (with OMX) | only loader was `libmhalImageCodec.so` |
| `lib/libSwJpgCodec.so` | delete (with OMX) | only loader was `libJpgDecPipe.so` |
| `lib/libmtkjpeg.so` | still closed | camera encode chain (`libJpgEncPipe.so`, `libcam3_hwnode.so`); drives `/dev/mtk_jpeg` (kernel v2 CMDQ driver, SPEC.md 3) |
| `lib/libJpgEncPipe.so` | still closed | linked by four closed camera libraries |

An open JPEG library with the stock interface becomes useful when the camera
stream opens the HAL; this round specifies the chain (SPEC.md section 3) and
leaves the two camera-side libraries closed.  That is the missing piece.

### Display / picture quality — **delete the dead daemons, keep the camera chain closed**

| blob | verdict | note |
|---|---|---|
| `bin/pq` | delete | service disabled (`init.mt6735.rc:814`), no `start pq` anywhere; also in `components/stubs/REMOVED.md` |
| `lib/libpq_cust.so`, `libpq_prot.so`, `libpqservice.so` | still closed | hard/soft loaders of the staying `libdpframework.so` |
| `lib/libdpframework.so` | still closed | users are the closed camera libraries, dead `bin/pq`, stock hwc and stock `libgpu_aux`; the **open** hwc and graphics components reference it nowhere (test group OPENHWC).  A partial open replacement exists in the re-media peer stream; not ported here |
| `lib/libgui_ext.so` | delete, conditional | gate `MTKOSS_MMCLEAN_DROP_GUIEXT`: needs the OMX drop **and** the open hwc (stock hwc is its last staying loader) |
| `bin/guiext-server` | delete, conditional | same gate; no rc starts it; links `libgui_ext.so` |
| `lib/libmmprofile.so` | delete (with OMX) | only loader was `libvp9dec_sa.ca7.so` |
| `bin/mmp` | delete | no rc starts it; links no mmprofile library (debugfs direct) |
| `lib/libcam_mmp.so` | still closed | linked by eight closed camera libraries |
| `lib/libmtk_mmutils.so` | still closed | linked by `libcam3_app.so`, `libcam_utils.so` |

### Mobile TV — **replaced (stub) / delete**

| blob | verdict | note |
|---|---|---|
| `lib/libmatv_cust.so` | **replaced** | open empty stub built by this component; zero importers of its 43 exports tree-wide, no symbol versions needed, no MATV driver in the kernel (SPEC.md 6) |
| `bin/matv` | delete | no rc starts it; no tuner hardware or driver |

### License libraries — **delete** (with OMX)

`lib/liblic_divx.so`, `lib/liblic_s263.so`: see above.  No identity data, no
DRM reversal; they are simply not shipped once nothing requests DivX/S263
decode.

### Widevine — **delete** (gate `MTKOSS_MMCLEAN_DROP_WVDRM`) or keep closed

`vendor/lib/libwvdrm_L3.so`, `vendor/lib/libWVStreamControlAPI_L3.so`:
nothing loads them on Android 11 — the drm@1.0 service scans only
`/vendor/lib/mediadrm` (`LegacyPluginPath.cpp:33-37`), which holds only
ClearKey, and no other file references them (SPEC.md section 7).  Not
reversed.  Keep them closed if the owner wants Widevine L3; that is the only
alternative verdict this stream allows for them.

### Context (not in the stream list, decided here because the graph needed them)

`libvcodecdrv.so`, `libvcodec_utility.so`, `libvcodec_oal.so`,
`libvcodec_cap.so`, `libmtk_drvb.so`, `libmp4enc_sa.ca7.so`,
`libh264enc_sa.ca7.so`, `libh264enc_sb.ca7.so`, `libhevce_sb.ca7.android.so`,
`libmp4enc_xa.ca7.so`, `libvp8enc_sa.ca7.so`: **still closed** — the closed
camera's `libdpframework.so` chain hard- or soft-loads them (SPEC.md 5).
`libvcodec_cap.so` specifically: no referencer found anywhere; keep-unknown.

## 2. What was compared, what was only read, what is unknown

- **Compared mechanically** (tests/run.sh, 236 checks): the loader graph of
  all 1420 ELFs of the stock tree (every `DT_NEEDED`, every literal dlopen
  name string, the `mtk_omx_core.cfg` mapping, the rc service roots); the
  OMX chain links in the Android 11 source; the software-decoder proof; the
  AOSP C2 coverage set against the MTK-advertised set; the MATV symbol
  import scan; the Widevine loader path; the dead-daemon rc claims; the open
  hwc/graphics independence from dpframework.
- **Executed differentially** (tests/run.sh group STUB, under `qemu-arm`
  against a symlink-forest copy of the stock tree): `dlopen("libcamdrv.so")`
  fails without `libmatv_cust.so` (`library "libmatv_cust.so" not found`),
  loads with the open stub in its place, and loads with the stock file
  restored (control).  This is the one blob of the stream whose replacement
  was run against the stock behaviour, not only argued from the graph.
- **Only read** (not executed): everything inside the closed libraries
  themselves — what `libdpframework.so` requests from `libvcodecdrv.so`, what
  `libmtkjpeg.so` programs into the JPEG engine, the PQ algorithms, the
  Widevine internals (not touched, per the stream rules).
- **Unknown** (and what would settle it): SPEC.md section 9 — the
  `libdpframework.so` → `libvcodecdrv.so` request mix (strace on phone), the
  `libvcodec_cap.so` loader (strace on phone), which `media_codecs.xml` copy
  wins today's build (build log), runtime-constructed dlopen names (strace),
  the stock Android 6 ramdisk rc (unpack the stock boot image).

## 3. How to build

Inside an Android 11 tree with this repository at `hardware/mtk-oss`:

```make
# device.mk
MTKOSS_PLATFORM   := mt6737t
MTKOSS_COMPONENTS += mmclean
MTKOSS_MMCLEAN_DROP_OMX     := 1   # after confirming the SPEC.md 4 losses
MTKOSS_MMCLEAN_DROP_DAEMONS := 1
MTKOSS_MMCLEAN_DROP_WVDRM   := 1   # owner's call
# MTKOSS_MMCLEAN_DROP_GUIEXT := 1  # only with the open hwc enabled
include hardware/mtk-oss/mtk-oss.mk
```

The only module built is `libmatv_cust` (32-bit vendor shared library,
`components/mmclean/Android.mk`); the rest of the component is verdicts,
device-tree changes (`REMOVED.md`) and the test.  Apply the `REMOVED.md`
changes of every enabled gate in the same commit as the gate.

## 4. How to run the tests

```sh
components/mmclean/tests/run.sh /tmp/mmclean-test
# other trees: MMCLEAN_SYSROOT=... MMCLEAN_A11=... MMCLEAN_KERNEL=... \
#              MMCLEAN_DEVICE=... MMCLEAN_MTKOSS=... (see README)
```

Exits non-zero on any failed check; `AUDIT.md` maps each check to the source
line it verifies.  `tests/mmclean_test.py --emit <outdir>` reprints the
computed verdict table (used to write `tests/expected.tsv`).

## 5. Risks on the first boot

- **Formats lost with the OMX drop** (SPEC.md section 4): VC1, DivX/Xvid/
  S263 video; ADPCM, WMA, APE, ALAC, AC3/E-AC3 audio decode; Vorbis/ADPCM
  audio encode; secure AVC.  Confirm with the owner before enabling
  `MTKOSS_MMCLEAN_DROP_OMX`.
- **Software codec CPU cost**: everything except H.264 decode runs on the
  Cortex-A53 in software now; 240x320 is small, but battery and thermals
  change.  Not measured here (no phone).
- **`vendor.media.omx=0` must ship with the OMX drop**: without it the
  still-running omx service dlopens the deleted `libstagefrighthw.so` at
  start (failure is logged, not fatal, but noisy and pointless).
- **The five documented soft risks** (SPEC.md section 8): if the closed
  camera's `libdpframework.so` ever asks the staying `libvcodecdrv.so` for
  VP9/HEVC/DivX decode, the deleted soft-loaded libraries would fail their
  `dlopen` and that request would fail.  No such caller was found; settle
  with a strace before deleting those four files if the camera records
  video.
- **`libmatv_cust.so` stub**: exact by construction (no importer, no version
  need), but if some out-of-tree binary dlopens it and calls `matv_init`,
  it now gets a linker error instead of a working TV — there is no TV.
- **Widevine deletion** removes any chance of Widevine L3 playback; apps
  that require it will report no DRM scheme.  ClearKey remains.
- The JPEG/dpframework/PQ/camera libraries stay closed, so the camera keeps
  its stock behaviour; nothing in this component changes the camera path
  except the inert `libmatv_cust.so` swap.

## 6. How to go back to the blobs

1. Unset the `MTKOSS_MMCLEAN_*` gates and remove `mmclean` from
   `MTKOSS_COMPONENTS`; revert the `REMOVED.md` device-tree edits (manifest
   entry, `vendor.media.omx`, proprietary-files.txt entries, rc service
   block, shim lines) — they are all listed file-and-line in `REMOVED.md`.
2. Re-extract the stock files with the device tree's `extract-files.sh`
   (they are unchanged in the vendor tree) or restore them from a backup of
   `/system` made before flashing; keep owner/mode (`root:root`, 0644) and
   `restorecon` the paths.
3. Reboot.  No identity data (IMEI, MAC, serial) is read or written by
   anything in this component; the Widevine files were never executed here.
