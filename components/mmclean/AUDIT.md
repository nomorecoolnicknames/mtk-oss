# mmclean AUDIT: what each test check verifies, and against which line

These tests emulate **no kernel** — there is no `LD_PRELOAD` kernel model
here, so there is no emulated answer that could drift from the real kernel.
Instead every kernel-related claim is checked directly against the kernel
source of the running kernel (`$MTKOSS_KERNEL_SRC`, defconfig
`ct07_go_defconfig`), and every framework claim against the Android 11
source.  The table maps each check group of `tests/run.sh`
(`tests/mmclean_test.py`) to the evidence it re-verifies.  SPEC.md carries
the full citations; this file is the checklist.

| check group | what it proves | verified against |
|---|---|---|
| `omx.manifest` | the device manifest declares `android.hardware.media.omx` | `device-a11-open/manifest.xml` (the `android.hardware.media.omx` HAL entry) |
| `omx.base_vendor` | the omx@1.0 service is in every A11 build | `T/build/make/target/product/base_vendor.mk:44` |
| `omx.master` | `OMXMaster` dlopens `libstagefrighthw.so`, gated by `vendor.media.omx` (default 1) | `T/frameworks/av/media/libstagefright/omx/OMXMaster.cpp:62-63`, `:71` |
| `omx.xml` | the stock `media_codecs.xml` includes the mediatek lists | stock `etc/media_codecs.xml` `<Include>` elements; parser support at `T/.../xmlparser/MediaCodecsXmlParser.cpp:138-153` (names), `:211`/`:250` (Include), `MediaCodecsXmlParser.h:38-42` (search dirs) |
| `omx.core`, `omx.sfhw` | `libMtkOmxCore.so` reads `/system/etc/mtk_omx_core.cfg`; `libstagefrighthw.so` dlopens `libMtkOmxCore.so` | literal strings in the two stock blobs (`.rodata`) |
| `omx.rc` | `MtkCodecService` is an enabled service and links `libBnMtkCodec.so` | `device-a11-open/rootdir/init.mt6735.rc:1148`; `readelf -d bin/MtkCodecService` |
| `omx.shim` | the device tree expects the MTK OMX video stack to load on A11 | `device-a11-open/BoardConfig.mk:181-183` shim lines |
| `swdec.*` | the four `_sa` decoders import no `eHal*`/`eVal*` and carry software evidence; `libvcodecdrv.so` is the only `eHalInit`/`eHalCmdProc` importer | `readelf --dyn-syms` + `strings` of the five stock blobs; kernel context `drivers/misc/mediatek/videocodec/include/val_types_public.h:122-146`, `ct07_go_defconfig:186` |
| `c2.coverage` | the lost-format set is exactly the documented one; `c2.android.vp8/vp9/hevc/mpeg2.decoder` exist; only the dolby pair is advertised-but-unmapped | stock `etc/media_codecs_mediatek_{video,audio}.xml`, `etc/mtk_omx_core.cfg`; `T/frameworks/av/media/libstagefright/data/media_codecs_google_c2*.xml`, `media_codecs_sw.xml` (installed as `media_codecs.xml` per `data/Android.bp:3-4`), `media_codecs_google_{audio,video_le}.xml` |
| `matv.*` | no ELF imports any `libmatv_cust.so` export; `libcamdrv.so` needs the soname but no symbol/version; no MATV config, driver or rc service; `/dev/MATV` has no driver | `readelf --dyn-syms/-V` over all 1420 stock ELFs; `ct07_go_defconfig` (no MATV); `drivers/misc/mediatek/{Makefile,Kconfig}`; `find drivers -iname '*matv*'`; device-tree rc files |
| `wvdrm.*` | `/vendor/lib/mediadrm` holds only ClearKey; `libwvdrm_L3.so` sits outside it; the drm@1.0 default service scans only that directory; the device builds the service; no other ELF references the pair | stock `vendor/lib/mediadrm/` listing; `T/hardware/interfaces/drm/1.0/default/LegacyPluginPath.cpp:33-37`; `device-a11-open/device.mk:128-129`; `readelf -d` + `strings` over the tree |
| `daemon.*` | `pq` is disabled and never started; `mmp`, `guiext-server`, `matv` have no service; `bin/pq` links the pq libraries | device-tree rc files + stock `etc/init/*.rc` parsed for service/disabled/start; `readelf -d bin/pq` |
| `openhwc` | the open hwc and graphics sources reference no dpframework/DpBlitStream/libpq | grep over `components/hwc/src`, `components/graphics` (tests and docs excluded) |
| `graph.*` | every verdict in `tests/expected.tsv` matches the computed loader graph after the REMOVED.md removals: delete rows have no hard loader outside the drop set and only documented soft risks; keep rows keep exactly their documented loaders | the graph built from `readelf -d` (hard edges), literal dlopen name strings (soft edges), `etc/mtk_omx_core.cfg` (cfg edges) and rc service roots over the stock tree |
| `stub.differential` | executed under `qemu-arm` against a symlink-forest copy of the tree: without `libmatv_cust.so`, `dlopen("libcamdrv.so")` fails (`library "libmatv_cust.so" not found`); with the open stub in its place it loads; with the stock file restored it loads (control) | the stock tree itself, `components/mmclean/src/matv_cust.c` built with `armcc --so`; skip only with `MMCLEAN_SKIP_DLTEST=1` |

## Deliberate limits of the audit

- The graph sees **literal** name strings only; a `dlopen` name constructed
  at runtime would be invisible.  This is listed as an unknown in SPEC.md
  section 9 and NOTES.md section 2, not papered over.
- The stock tree is the phone's LineageOS 16 system tree; the Android 6
  stock tree was spot-checked for the same multimedia files but the graph
  was built from the LOS16 tree.  The Android 11 image's own file list is
  `device-a11-open/proprietary-files.txt`, which the checks cross-reference
  for the daemons and the DRM files.
- "No rc starts X" covers the device tree's `rootdir/*.rc` and the stock
  tree's `etc/init/*.rc`.  The stock Android 6 ramdisk `init.rc` was not
  available; the device trees of both Android generations carry the
  stock-derived `init.mt6735.rc`, which is where `pq` and `MtkCodecService`
  appear.
- Nothing was executed on a phone; no stock binary was run.  The proof is
  static (graph + source lines), which is what a no-phone verdict of
  "delete" can be.
