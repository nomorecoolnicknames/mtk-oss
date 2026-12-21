# mmclean SPEC: who loads each closed multimedia blob, and what happens when the advertisement stops

This is the interface description the verdicts were written from.  Every
claim carries its evidence: a file and line in the Android 11 source, the
kernel source or the device tree, or a symbol/string inside the stock blob.
Claims that rest on the disassembly or on absence-of-evidence alone are
marked.  `AUDIT.md` maps every check of `tests/run.sh` to these lines;
`NOTES.md` says what is proven, what is only read, and what is unknown.

The trees this was read from:

- stock system tree: `$MTKOSS_SYSROOT/system` (the phone's LineageOS 16
  tree; the Android 6 stock tree has the same multimedia files);
- Android 11 source: `$MTKOSS_TREE`;
- kernel source of the running kernel: `$MTKOSS_KERNEL_SRC`
  (`arch/arm64/configs/ct07_go_defconfig`);
- the Android 11 device tree as built today: `$MTKOSS_DEVICE_TREE`.

"Loader" below means: a file with a `DT_NEEDED` entry for the blob (hard
edge — the dynamic linker requires the file at load time), a file containing
the blob's name as a `dlopen` string (soft edge — loaded only when a code
path requests it), the `mtk_omx_core.cfg` mapping (soft edge from
`libMtkOmxCore.so`), or an init rc service line (root edge).

## 1. The OMX loading chain, as the Android 11 image is built today

The image builds and runs the whole closed OMX stack.  The chain, each link
with its evidence:

1. `android.hardware.media.omx@1.0-service` is in every Android 11 build:
   `T/build/make/target/product/base_vendor.mk:44` lists it in
   `PRODUCT_PACKAGES`.  The device manifest declares the HAL
   (`device-a11-open/manifest.xml`, the `android.hardware.media.omx` entry
   with `IOmx`/`IOmxStore`), so clients wait for the service.
2. The framework enumerates codecs from XML.  Android 11 reads
   `media_codecs.xml` and `media_codecs_performance.xml`
   (`T/frameworks/av/media/libstagefright/xmlparser/MediaCodecsXmlParser.cpp:138-153`,
   `getDefaultXmlNames`) from `/product/etc`, `/odm/etc`, `/vendor/etc`,
   `/system/etc` (`MediaCodecsXmlParser.h:38-42`, `getSearchDirs`), and it
   honours `<Include href="...">` (`MediaCodecsXmlParser.cpp:211`,
   `mIncludeStack`; `:250`, `enterInclude`).  On this non-Treble device
   `/vendor` is `/system/vendor`, so the stock `/system/etc/media_codecs.xml`
   is read.
3. The stock `etc/media_codecs.xml` (shipped via
   `proprietary-files.txt:154`) contains no codec of its own but includes
   `media_codecs_mediatek_audio.xml`, `media_codecs_mediatek_video.xml`,
   `media_codecs_google_audio.xml`, `media_codecs_google_video_le.xml` — so
   every `OMX.MTK.*` component is advertised to the framework.
   (`OMX.dolby.ac3/ec3.decoder` are advertised too, but `mtk_omx_core.cfg`
   maps no library for them: they could not be created on stock either.)
4. When a client creates an `OMX.MTK.*` component, the OMX master dlopens
   the vendor plugin: `T/frameworks/av/media/libstagefright/omx/OMXMaster.cpp:62-63`
   (`addVendorPlugin` → `addPlugin("libstagefrighthw.so")`), gated by the
   property `vendor.media.omx` defaulting to 1 (`OMXMaster.cpp:71`).  The
   plugin lives in AOSP's own `libstagefright_omx` module
   (`T/frameworks/av/media/libstagefright/omx/Android.bp:2`), which is why
   the stock tree's `lib/libstagefright_omx.so` carries the
   `libstagefrighthw.so` string.
5. The stock `lib/libstagefrighthw.so` exports `android::MtkOMXPlugin`
   (`makeComponentInstance`, `enumerateComponents` — its dynamic symbols)
   and dlopens `libMtkOmxCore.so` (the string is in its `.rodata`).
6. `lib/libMtkOmxCore.so` reads `/system/etc/mtk_omx_core.cfg` (the path
   string is in the blob) and dlopens the library each component maps to:
   `OMX.MTK.VIDEO.DECODER.*` → `libMtkOmxVdecEx.so`, `OMX.MTK.VIDEO.ENCODER.*`
   → `libMtkOmxVenc.so`, `OMX.MTK.AUDIO.DECODER.MP3` → `libMtkOmxMp3Dec.so`,
   and so on for every audio component.
7. `bin/MtkCodecService` starts at boot (`device-a11-open/rootdir/init.mt6735.rc:1148`,
   `class main`, not disabled), links `libBnMtkCodec.so` (`DT_NEEDED`) and
   registers the binder service `BnMtkCodec::instantiate` (its strings).  The
   only client found in the tree is `libMtkOmxApeDec.so`, which carries the
   string "MtkCodecService not run": APE decoding is delegated to that
   daemon.
8. The device tree expects all of this to load on Android 11:
   `device-a11-open/BoardConfig.mk:181-183` shims `libMtkOmxVdecEx.so`,
   `libMtkOmxVenc.so` (and `libmtk_mmutils.so`, `libgui_ext.so`) with
   `libshim_ct07.so`/`libmtkshim_gui.so`, and `device.mk:160-162` installs a
   seccomp policy "the stock MTK OMX components need in mediacodec".

So the answer to "does Android 11 in this build load any OMX plugin" is
**yes, all of them**, as built today.  The open target state (AOSP Codec2
software codecs plus the open H.264 decoder of `components/vdec`) needs the
device-tree changes in `REMOVED.md` section 1; after them, nothing in the
image references the files of the chain (section 8 below proves it
mechanically).

The kill switch that stops the *load* even if the service still runs is
`vendor.media.omx=0` (`OMXMaster.cpp:71`): with it, `addPlugin` returns
before the `dlopen`.  `REMOVED.md` makes it mandatory, because removing the
manifest entry alone leaves the service constructing `OMXMaster` at start.

## 2. The video codec libraries: four software decoders and one hardware driver

`mtk_omx_core.cfg` maps every video decoder component to
`libMtkOmxVdecEx.so`, which links `libvcodecdrv.so`, `libvcodec_utility.so`,
`libdpframework.so`, `libgui_ext.so`, `libmhalImageCodec.so` (`DT_NEEDED`).
`libvcodecdrv.so` is the dispatcher that reaches the per-codec libraries:

- **hard links** (`DT_NEEDED` of `libvcodecdrv.so`): `libmp4enc_sa.ca7.so`,
  `libvp8dec_sa.ca7.so`, `libvc1dec_sa.ca7.so`, `libmtk_drvb.so`;
- **dlopen strings** in `libvcodecdrv.so`: `/system/lib/libvp8dec_sa.ca7.so`,
  `/system/lib/libvp9dec_sa.ca7.so`, `/system/lib/libHEVCdec_sa.ca7.android.so`,
  `/system/lib/libvc1dec_sa.ca7.so`, `/system/lib/libh264enc_sa.ca7.so`,
  `/system/lib/libh264enc_sb.ca7.so`, `/system/lib/libhevce_sb.ca7.android.so`,
  `/system/lib/libmp4enc_sa.ca7.so`, `/system/lib/libmp4enc_xa.ca7.so`,
  `/system/lib/libvp8enc_sa.ca7.so`, `liblic_divx.so`, `liblic_s263.so`,
  each next to a log line of the form "@@ first use vp9 dec, so dlopen
  libvp9dec_sa.ca7.so".

**The four decoders of the stream list are software.**  Evidence, per
library (re-checked by `tests/run.sh` group SWDEC):

| library | evidence that it is software |
|---|---|
| `libvp8dec_sa.ca7.so` | exports `VP8SwDec*`; embeds its own armcc command lines (`VP8SwDecApi.c`, `vpx_decoder.c`, `-DMT6572_VP8_SERIES`, `--cpu=Cortex-A9`): a libvpx build; imports no `eHal*`/`eVal*` symbol |
| `libvp9dec_sa.ca7.so` | exports `VP9SwDec*` (`VP9SwDecDecode`, `VP9SwDecInitYUVSetting`); no `eHal*`/`eVal*` import |
| `libHEVCdec_sa.ca7.android.so` | exports `HEVCDecoder*Adapt`; no `eHal*`/`eVal*` import; no `/dev/` or `/proc/` string at all |
| `libvc1dec_sa.ca7.so` | exports `VC1SwDec*` (`VC1SwDecDecode`…); no `eHal*`/`eVal*` import |

The only library that imports the hardware HAL symbols `eHalInit`,
`eHalCmdProc`, `eHalGetMMAP`, `eValInit`… is `libvcodecdrv.so` itself — the
H.264/MP4 register programmer that `components/vdec` documents and replaces
for H.264.  The kernel side matches: the videocodec driver
(`CONFIG_MTK_VIDEOCODEC_DRIVER=y`, `ct07_go_defconfig:186`) is a generic
ioctl pass-through whose driver-type enum
(`drivers/misc/mediatek/videocodec/include/val_types_public.h:122-146`,
`VAL_DRIVER_TYPE_T`) lists every format, but which formats have a register
program is decided in these userspace libraries, and only
`libvcodecdrv.so` has one.

**Verdict consequence.**  VP8, VP9 and HEVC decode are replaced by AOSP
software Codec2 components (`c2.android.vp8.decoder`, `c2.android.vp9.decoder`,
`c2.android.hevc.decoder` — section 4), so the `_sa` libraries are redundant.
But the files cannot all be deleted: `libvp8dec_sa.ca7.so`,
`libvc1dec_sa.ca7.so` and `libmp4enc_sa.ca7.so` are *hard* links of
`libvcodecdrv.so`, which stays (section 5), so those files must stay as inert
payload.  `libvp9dec_sa.ca7.so` and `libHEVCdec_sa.ca7.android.so` are
soft-loaded only, by `libvcodecdrv.so` on a decode request; after the OMX
drop no remaining caller makes such a request (section 8), so they can go —
with the documented risk that `libvcodecdrv.so` would fail the `dlopen` if a
staying caller ever asked it for VP9/HEVC decode (none was found; see
NOTES.md unknowns).

`liblic_divx.so` and `liblic_s263.so` are the DivX/Sorenson-license check
libraries, soft-loaded by `libvcodecdrv.so` on a DivX/S263 decode request;
the same reasoning applies.  They contain no identity data and are not DRM
in the Widevine sense; they are deleted with the OMX stack, not reversed.

## 3. The JPEG chain

Loaders, from the graph (`tests/expected.tsv`):

- `libmhalImageCodec.so` — loaded only by `libMtkOmxVdecEx.so` (hard):
  thumbnail extraction inside the OMX video decoder.  Dies with OMX.
- `libJpgDecPipe.so` — loaded only by `libmhalImageCodec.so` (hard).
  Dies with OMX.
- `libSwJpgCodec.so` — loaded only by `libJpgDecPipe.so` (hard); it links
  `libmtkjpeg.so`.  Dies with OMX.
- `libmtkjpeg.so` — loaded by `libJpgEncPipe.so`, `libSwJpgCodec.so` and
  `lib/libcam3_hwnode.so` (hard).  The camera users stay: **keep closed**.
- `libJpgEncPipe.so` — loaded by `libcam.camadapter.so`, `libcam.client.so`,
  `libcam.iopipe.so`, `libfeatureio.so` (hard): the camera JPEG *encode*
  path.  **Keep closed** while the camera HAL is closed.

The kernel has the hardware JPEG codec: `CONFIG_MTK_JPEG=y`
(`ct07_go_defconfig:190`), and for `CONFIG_MTK_PLATFORM="mt6735"` the
v2 (CMDQ) driver is built (`drivers/misc/mediatek/jpeg/Makefile:3-6`),
registering `/dev/mtk_jpeg` and `/proc/mtk_jpeg`
(`drivers/misc/mediatek/jpeg/v2/jpeg_drv.c:100`, `:1357`).  The stock
`libmtkjpeg.so` is the user-space driver for it.  An open replacement with
the stock interface is only useful once the camera stream opens the HAL that
calls it; this round specifies the chain (above) and leaves the libraries
closed — see NOTES.md.

## 4. What AOSP covers, and what would be lost

`tests/run.sh` group C2 parses the stock `media_codecs_mediatek_video.xml` /
`media_codecs_mediatek_audio.xml` and the Android 11
`frameworks/av/media/libstagefright/data/media_codecs_google_c2*.xml`,
`media_codecs_sw.xml`, `media_codecs_google_audio.xml`,
`media_codecs_google_video_le.xml`, and compares decoder and encoder cover
age per MIME type.  AOSP's own `media_codecs_sw.xml` is installed as
`/system/etc/media_codecs.xml` (`data/Android.bp:3-4`), so once the stock
file is out of `proprietary-files.txt`, the AOSP list is what the framework
sees (plus the device's own include for `c2.mtkoss.avc.decoder`,
`components/vdec/configs/media_codecs_mtkoss.xml`).

Covered by AOSP Codec2 software (or the open HW H.264 decoder): MPEG2,
HEVC, MPEG4, H.263, AVC decode; VP8, VP9 decode; MPEG4/H.263/AVC encode;
MP3, GSM, RAW, G711 ALAW/MLAW, FLAC, Vorbis decode; AAC/AMR/Opus (not
advertised by MTK here anyway).

**Lost when the OMX stack goes** (the test asserts this set exactly):

| direction | component | MIME type |
|---|---|---|
| decode | `OMX.MTK.VIDEO.DECODER.VC1` | `video/x-ms-wmv` |
| decode | `OMX.MTK.VIDEO.DECODER.DIVX` / `DIVX3` / `XVID` | `video/divx`, `video/divx3`, `video/xvid` |
| decode | `OMX.MTK.VIDEO.DECODER.S263` | `video/flv1` |
| decode | `OMX.MTK.AUDIO.DECODER.ADPCM.MS` / `.DVI` | `audio/x-adpcm-ms`, `audio/x-adpcm-dvi-ima` |
| decode | `OMX.MTK.AUDIO.DECODER.WMA` / `WMAPRO` | `audio/x-ms-wma`, `audio/x-ms-wmapro` |
| decode | `OMX.MTK.AUDIO.DECODER.APE` | `audio/ape` |
| decode | `OMX.MTK.AUDIO.DECODER.ALAC` | `audio/alac` |
| decode | `OMX.dolby.ac3.decoder` / `ec3.decoder` | `audio/ac3`, `audio/eac3` (already unloadable on stock: no library mapping) |
| encode | `OMX.MTK.AUDIO.ENCODER.VORBIS` | `audio/vorbis` |
| encode | `OMX.MTK.AUDIO.ENCODER.ADPCM.MS` / `.DVI` | `audio/x-adpcm-ms`, `audio/x-adpcm-dvi-ima` |

Also lost in practice: `OMX.MTK.VIDEO.DECODER.AVC.secure` (secure/DRM video
path — no open equivalent; this phone's Widevine is L3, which does not use
it) and `OMX.MTK.VIDEO.DECODER.RV` (in `mtk_omx_core.cfg` but not advertised
in the video XML, so already unavailable).  WMA/WMAPRO/RA (Cook) decode was
already broken on stock: `libMtkOmxWmaDec.so`, `libMtkOmxWmaProDec.so`,
`libMtkOmxCookDec.so` are mapped in `mtk_omx_core.cfg` and advertised in the
audio XML but **do not exist in the tree**.

Software encode/decode costs CPU on a 512 MB, 240x320 phone; that is the
owner's trade-off, not a correctness issue.

## 5. What stays, and why: the vcodec family and the camera chain

`libvcodecdrv.so` stays because the closed camera's `libdpframework.so`
links it (hard), and `libdpframework.so` stays because eight closed camera
libraries link it (`libcam.camadapter.so`, `libcam.camnode.so`,
`libcam.client.so`, `libcam.hal3a.v3.so`, `libcam.iopipe.so`,
`libfeatureio.so`, `libimageio_plat_drv.so`, `libpq_cust.so`) plus the stock
`hwcomposer.mt6737t.so` and the stock `libgpu_aux.so`.  The **open** hwc
(`components/hwc/src`) and the **open** graphics libraries
(`components/graphics`) contain no `dpframework`/`DpBlitStream`/`libpq`
reference at all (test group OPENHWC) — the answer to "who uses it in our
open hwc and gralloc" is nobody; the users are the closed camera HAL, the
dead `bin/pq`, and the stock hwc/gpu_aux that the open components replace.

Hard-linked below `libvcodecdrv.so` and therefore staying as inert files:
`libvcodec_utility.so`, `libvcodec_oal.so`, `libmp4enc_sa.ca7.so`,
`libvp8dec_sa.ca7.so`, `libvc1dec_sa.ca7.so`, `libmtk_drvb.so` (the last also
linked by a dozen audio libraries and two log daemons).  Soft-loaded by the
staying `libvcodecdrv.so` on encode requests: `libh264enc_sa.ca7.so`,
`libh264enc_sb.ca7.so`, `libhevce_sb.ca7.android.so`, `libmp4enc_xa.ca7.so`,
`libvp8enc_sa.ca7.so` — they stay while any staying caller can request
encode through `libvcodecdrv.so` (the closed camera's `DpVEncStream` is the
candidate; not verified, see NOTES.md).

`libvcodec_cap.so` has **no referencer anywhere in the tree** (no
`DT_NEEDED`, no name string outside itself); it links `libvcodecdrv.so` and
`libvcodec_utility.so`, but nothing links it.  How the stock stack loads
it, if at all, is unknown (possibly a runtime-constructed name); verdict
keep-unknown, and what would settle it is an `strace` of a stock video
session on the phone.

The PQ chain: `bin/pq` links `libdpframework.so`, `libpq_cust.so`,
`libpqservice.so`; `libdpframework.so` links `libpq_prot.so` and
`libpqservice.so` and dlopens `libpq_cust.so`.  The `pq` service is
**disabled and never started** (`init.mt6735.rc:814` plus no `start pq`
trigger in any rc — test group DAEMONS), so `bin/pq` is dead weight
(already listed in `components/stubs/REMOVED.md`); the libraries stay while
`libdpframework.so` stays, because the linker requires them at
`libdpframework.so` load time.

`libgui_ext.so` is linked by `bin/guiext-server` (never started by any rc),
the stock `hwcomposer.mt6737t.so` and `libMtkOmxVdecEx.so`.  After the OMX
drop its only staying loader is the stock hwc; with the open hwc enabled it
has no loader and can go (`MTKOSS_MMCLEAN_DROP_GUIEXT`).

`libcam_mmp.so` (eight closed camera libraries link it) and
`libmtk_mmutils.so` (`libcam3_app.so`, `libcam_utils.so`) stay with the
closed camera.  `libmmprofile.so` is linked only by
`libvp9dec_sa.ca7.so`, so it dies with the OMX drop; `bin/mmp` links no
mmprofile library (it writes the kernel debugfs
`/sys/kernel/debug/mmprofile/mmp` directly; `CONFIG_MMPROFILE=y`,
`ct07_go_defconfig:211-212`) and no rc starts it.

## 6. `libmatv_cust.so`: the interface and why an empty stub is exact

The stock library exports 43 functions — `matv_init`, `matv_chscan`,
`matv_get_chtable`, `matv_set_country`, `matv_adjust`, `matv_ata_*`,
`matv_audio_*`, `matv_get_chipdep`, `matvdrv_exist`, and FM hooks
`fm_powerup`, `fm_powerdown`, `fm_scan`, `fm_getrssi` (its dynamic symbol
table).  Evidence that nothing uses them:

- no ELF in the tree imports any of the 43 symbols, versioned or not
  (test group MATV recomputes this over all 1420 ELFs);
- the only `DT_NEEDED` reference is `libcamdrv.so`, which imports no symbol
  and needs no symbol version from it (`readelf -V`: its version needs are
  `libc.so` LIBC/LIBC_PRIVATE and `libdl.so` LIBC only); the stock
  library's only version definition is its own BASE node;
- the kernel has no MATV driver: no `MATV` in `ct07_go_defconfig`, no
  `matv` in `drivers/misc/mediatek/{Makefile,Kconfig}`, no `*matv*` file
  under `drivers/` — so `/dev/MATV` (chmod'd at `init.mt6735.rc:497-499`)
  is never created and the functions could not do anything;
- no init rc starts `bin/matv` (a 13 KB binder daemon that registers a
  service and references no tuner library).

The open stub therefore exports nothing: it exists so the `DT_NEEDED` entry
of the closed `libcamdrv.so` keeps resolving.  This is exact, not a
behavioural approximation — there is no behaviour to approximate.  It is
also executed, not just argued: `tests/run.sh` group STUB builds a
symlink-forest copy of the tree with the stock `libmatv_cust.so` removed and
runs `dlopen("libcamdrv.so")` under `qemu-arm` three times — without the
file it fails with `library "libmatv_cust.so" not found` (the `DT_NEEDED` is
mandatory), with the open stub in its place it succeeds, and with the stock
file restored it succeeds as a control.

## 7. Widevine L3: who would load it

`vendor/lib/libwvdrm_L3.so` links `libWVStreamControlAPI_L3.so`; nothing
else in the tree references either file (no `DT_NEEDED`, no name string —
test group WVDRM).  The Android 11 DRM service the device builds
(`device.mk:128-129`, `android.hardware.drm@1.0-impl` +
`android.hardware.drm@1.0-service`; declared in the manifest) loads legacy
plugins **only from `/vendor/lib/mediadrm`**
(`T/hardware/interfaces/drm/1.0/default/LegacyPluginPath.cpp:33-37`,
`getDrmPluginPath`), and that directory holds only
`libdrmclearkeyplugin.so`.  The Widevine files sit one level up, in
`/vendor/lib/`, so nothing loads them on this image.  Verdict: delete
(`MTKOSS_MMCLEAN_DROP_WVDRM`), or keep closed if the owner wants Widevine L3
— no open replacement exists and this project does not reverse DRM.
Whether the stock Android 6 image loaded them (its `drmserver` scanned more
broadly) was not checked; it does not matter for the Android 11 image.

Adjacent, not in this stream's list: `lib/libdrmmtkwhitelist.so` also has no
referencer in the tree; left for the owner/DRM decision.

## 8. The proof

`tests/run.sh` rebuilds the graph over all 1420 ELFs of the stock tree,
applies the removals of `REMOVED.md` (the OMX roots
`lib/libstagefrighthw.so` + `bin/MtkCodecService`, the rc service line, the
XML/cfg files, and every file whose verdict is a delete), and checks
`tests/expected.tsv` row by row:

- every delete verdict has no hard loader outside the drop set, and every
  soft loader outside the drop set is one of the five documented risks
  (`lib/libvcodecdrv.so` for `libvp9dec_sa.ca7.so`,
  `libHEVCdec_sa.ca7.android.so`, `liblic_divx.so`, `liblic_s263.so`;
  `lib/libstagefright_omx.so` for `libstagefrighthw.so`, neutralised by
  `vendor.media.omx=0` per section 1);
- every keep verdict still has its documented loaders, exactly;
- the static claims of sections 1-7 (OMX chain links, software-decoder
  proof, C2 coverage set, MATV absence, Widevine loader path, dead daemons,
  open hwc/gralloc independence);
- the executed differential load test of the stub (section 6).

It exits non-zero on any difference.  The five soft risks are the honest
remainder: they are loads a *staying* file could still request on a code
path no remaining caller takes.  NOTES.md lists what would settle each.

## 9. Unknowns

- Whether `libdpframework.so` (staying, closed camera) ever requests
  VP9/HEVC/DivX decode or H.264 encode through `libvcodecdrv.so`; if it does,
  the soft-loaded libraries of section 2/5 must stay.  Settle with an
  `strace -e openat` of a stock camera video session on the phone.
- How `libvcodec_cap.so` is loaded (no referencer found).
- Which of the two `PRODUCT_COPY_FILES` for `/system/etc/media_codecs.xml`
  (AOSP `media_codecs_sw.xml` vs the stock file) wins in today's build;
  either way `REMOVED.md` section 1 removes the stock entry.  Settle with a
  build log or by reading the file from a booted image.
- Whether any app dlopens library names constructed at runtime (the graph
  sees only literal strings).
- The stock Android 6 ramdisk `init.rc` was not available; the rc evidence
  covers the device trees of both Android generations, which carry the
  stock-derived `init.mt6735.rc`.
