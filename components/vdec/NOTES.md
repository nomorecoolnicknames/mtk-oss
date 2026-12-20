# vdec: state, what is proven, what is not

No phone is attached to this work.  Nothing here has been run on the CT07.
Everything below is either something the differential tests compared against the
stock libraries on this machine (`qemu-arm`, emulated `/dev/Vcodec`), something
read out of the disassembly or the kernel source, or marked as unknown.

## 1. State of each closed file on the H.264 decode path

| file | state | why |
|---|---|---|
| `libvcodecdrv.so`, H.264 decode | **replaced** | `src/drv/`: the nine `eVDecDrv*` entries, an H.264 parser (`h264_parse.c`), the picture order and reference bookkeeping, and the register program (`h264_pic.c`).  Linked into the Codec2 service as a static library, so the service decodes without loading the closed library.  `SPEC.md` section 7. |
| the same file, for the other codecs | **keep closed** | MPEG-4, DivX3, MPEG-2, H.263, VP8/VP9 and HEVC have their own drivers in that library, and the camera's `libdpframework` links it.  Nothing in this component replaces them, and the stock file stays on the device (`component.mk`). |
| `libvcodec_utility.so` | **replaced for H.264 decode, opt-in** | `src/hal/`: `eHalCmdProc`, `eHalInit`/`eHalDeInit`, `eHalGetMMAP`, `eValInit`/`eValDeInit`, the power, lock and interrupt calls, the bit reader (`eBuf*`) and the ION memory manager, from `SPEC.md` sections 1-6.  Nothing in the service links it: the open driver talks to `/dev/Vcodec` directly, and the pictures come from `src/drv/vdec_ion.c` (section 2.1). It is only installed with `MTKOSS_VDEC_REPLACE_VCODEC=1`, so the stock drivers of the other codecs keep the closed one. |
| the Codec2 framework parts | **not replaced** | the component is an ordinary `SimpleC2Component` service; the framework's `IComponentStore` plumbing, `media_codecs` parsing and the gralloc are used as they are. |
| `libion_mtk.so`, `libion.so` | **not replaced** | the open driver allocates through them; `libm4u.so` and `libbwc.so` come from this repository's `components/media`. |
| the read, cache and M4U paths of the utility | **not replaced** | `eVideoFlushCache`/`eVideoInvalidateCache` are no-ops here, and the M4U port configuration on allocate is left to `libm4u`.  The open driver does the same and relies on the M4U configuration the stock utility does; on the phone this is the main untested area (§6). |

Nothing was deleted: every file in the list does something on this phone.

## 2. How to build

In an Android 11 tree with this repository at `hardware/mtk-oss`:

    MTKOSS_PLATFORM := mt6737t
    MTKOSS_SYSROOT  := /path/to/a/copy/of/the/phone/root
    MTKOSS_COMPONENTS += vdec

and the ordinary `m` build.  `MTKOSS_VDEC_REPLACE_VCODEC=1` additionally installs
the drop-in `libvcodecdrv.so` and `libvcodec_utility.so` for a device that drops
the whole closed video stack.  Installed files are listed in `SPEC.md` section 9.

### 2.1 Every dependency, checked against the tree

The first build of this component in a real tree failed on one of these entries:
`libcodec2_soft_common` is a **shared** library there, not a static one, and it
re-exports `libsfplugin_ccodec_utils`, so that module has to be linked as well.
The whole list was then checked the same way.  The tree is a LineageOS 18.1 tree
(`frameworks/av/media/codec2` from Android 11); the line numbers are its.

| entry in `Android.mk` | the tree's definition | kind | vendor | why the module needs it |
|---|---|---|---|---|
| `libcodec2_soft_common` | `frameworks/av/media/codec2/components/base/Android.bp:4` | `cc_library_shared` | `vendor_available: true` | `SimpleC2Component`, `SimpleInterface` (`C2MtkossAvcDec.cpp`) |
| `libsfplugin_ccodec_utils` | `frameworks/av/media/codec2/sfplugin/utils/Android.bp:2` | `cc_library_shared` | `vendor_available: true` | its headers are re-exported by `libcodec2_soft_common` (`export_shared_lib_headers`), and they must be linked, not only included |
| `libcodec2` | `frameworks/av/media/codec2/core/Android.bp:9` | `cc_library_shared` | `vendor_available: true`, vndk, `min_sdk_version: "29"` | `C2Component.h`, `C2Config.h`, `C2Param.h` |
| `libcodec2_vndk` | `frameworks/av/media/codec2/vndk/Android.bp:17` | `cc_library_shared` | `vendor_available: true`, `min_sdk_version: "29"` | `C2PlatformSupport.h`, `util/C2InterfaceHelper.h` |
| `libcodec2_hidl@1.1` | `frameworks/av/media/codec2/hidl/1.1/utils/Android.bp:53` | `cc_library` (shared) | `vendor_available: true`, `min_sdk_version: "29"` | `codec2/hidl/1.1/ComponentStore.h` |
| `libcodec2_hidl@1.0` | `frameworks/av/media/codec2/hidl/1.0/utils/Android.bp:49` | `cc_library` (shared) | `vendor_available: true`, `min_sdk_version: "29"` | the 1.1 store is built on the 1.0 one; the tree's own defaults list both |
| `android.hardware.media.c2@1.1` | `hardware/interfaces/media/c2/1.1/Android.bp:3` | `hidl_interface` (shared + headers) | vndk enabled | the `IComponentStore` definitions `ComponentStore.h` includes |
| `android.hardware.media.c2@1.0` | `hardware/interfaces/media/c2/1.0/Android.bp` | `hidl_interface` | vndk enabled | the version its 1.1 definitions inherit from |
| `libbase` | `system/core/base/Android.bp:114` | `cc_library` | `vendor_available: true`, vndk, `min_sdk_version: "29"` | `android-base/logging.h` |
| `libbinder` | `frameworks/native/libs/binder/Android.bp:58` | `cc_library` | `vendor_available: true`, vndk | `binder/ProcessState.h` |
| `libhidlbase` | `system/libhidl/Android.bp:65` | `cc_library` | `vendor_available: true`, vndk, `min_sdk_version: "29"` | `hidl/HidlTransportSupport.h` |
| `libstagefright_foundation` | `frameworks/av/media/libstagefright/foundation/Android.bp:103`, defaults at `:11` | `cc_library` | `vendor_available: true` (through its defaults) | `media/stagefright/foundation/MediaDefs.h`, and `AHandler.h`/`Mutexed.h` through `SimpleC2Component.h` |
| `libutils` | `system/core/libutils/Android.bp:128`, defaults at `:56-57` | `cc_library` | `vendor_available: true`, vndk | `utils/RefBase.h` and friends through the Codec2 headers |
| `libcutils` | `system/core/libcutils/Android.bp:135` | `cc_library` | `vendor_available: true`, vndk, `min_sdk_version: "29"` | `C2Buffer.h` includes `cutils/native_handle.h` (`codec2/core/include/android-C2Buffer.h:20`) |
| `liblog` | `system/core/liblog/Android.bp:66`, stubs at `:105`, `ndk_library` at `:148` | `cc_library` | **not** `vendor_available`: vendor and NDK code link its stubs (`first_version: "9"`) | `log/log.h` (`MtkossIonPool.cpp`) |
| `libavservices_minijail` | `frameworks/av/services/minijail/Android.bp:18` | `cc_library_shared` | `vendor_available: true`, `min_sdk_version: "29"` | `SetUpMinijail` in `service.cpp` (the `_vendor` module at `:30` is the same library for vendor modules; a platform module uses this one) |
| `libion` | `system/memory/libion/Android.bp:2` | `cc_library` | `vendor_available: true`, vndk, `min_sdk_version: "29"` | `ion_share`, `ion_free`, `ion_mmap`, `ion_munmap` from the open driver (`ion_share`/`ion_free` only exist here, not in `libion_mtk`) |
| `libion_mtk` | **not in the tree**: this repository, `components/graphics/Android.mk` | `BUILD_SHARED_LIBRARY`, 32-bit, `/system/lib` | `LOCAL_VENDOR_MODULE` unset, so a `/system` module | `ion_alloc_mm`, `ion_share_close`, `ion_custom_ioctl`, `mt_ion_open`: MTK's allocator, replaced by this repository |
| `libvcodecdrv_h264` (static) | this component | `BUILD_STATIC_LIBRARY` | — | the open driver itself, `src/drv` |
| `libvcodec_utility` | this component, opt-in | `BUILD_SHARED_LIBRARY` | — | **no longer linked by the service**: the component allocates its pictures through `src/drv/vdec_ion.c` (`SPEC.md` 6.1, section 4 below), so the closed `libvcodec_utility.so` never becomes the allocator of a phone that keeps it |

Two things changed with the check, and one of them was a real link error:
`libhidltransport` is gone (nothing in the component uses it; `libhidlbase`
carries `joinRpcThreadpool`), and the component no longer calls
`eVideoMemAlloc`, which nothing it links provides — `libvcodec_utility` is a
separate, opt-in module, and linking it would have put the closed utility back
on the decode path of every phone that keeps the stock one.

### 2.2 Is the service a vendor module?

It is not, and that is a decision, not an oversight.  Every module the tree
provides above is `vendor_available` (the first column's `vendor` entries), so a
vendor variant of this service *could* be linked — the round-1 note that
`libcodec2_soft_common` is platform-only was wrong.  What decides it is
`libion_mtk`, which is not in the tree at all: this repository builds it in
`components/graphics/Android.mk` as a single-variant `Android.mk` module for
`/system/lib`, because the stock `libion_mtk.so` is a `/system` blob that
gralloc, the camera's `libdpframework` and the stock video stack link
(`devices/ctyon-ct07` `proprietary-files.txt` has it under `lib/`).  An
`Android.mk` module has no `vendor_available` (only Soong's `cc_library` does),
and the running phone has one system image: `/vendor` is a symlink to
`/system/vendor`, so a vendor copy of the allocator would be a second copy of the
same blob, not a different library.

So the service installs next to the blobs it replaces, in `/system/bin`, and the
init script is a `/system/etc/init` one.  What does *not* follow the service is
the VINTF fragment: that goes to `/vendor/etc/vintf/manifest`, where the device
manifest is assembled from (`system/libvintf/VintfObject.cpp:255`, the directory
at `:609-617`), because
the framework finds the stores through
`IComponentStore`'s manifest instances
(`system/hwservicemanager/Vintf.cpp:87-104`).  A device that moves the whole
video stack to `/vendor` would have to build `libion_mtk` for vendor as well
(moving that module to a `cc_library` with `vendor_available: true`), and then
this service can be a `vendor: true` module with everything it links.

### 2.3 What was compiled, and with what

Every source in `components/vdec` was compiled with the tree's own clang
(`prebuilts/clang/host/linux-x86/clang-r383902b`), `--target=armv7a-linux-androideabi29`,
the tree's bionic and libc++ headers, the platform's flag set in full
(`build/soong/cc/config/global.go`: `-Wall -Wno-unused -fno-exceptions
-D_FORTIFY_SOURCE=2 -fstack-protector-strong -Wstrict-aliasing=2
-Werror=return-type -Werror=non-virtual-dtor ...`, and `clang.go`:
`-Werror=int-conversion`, `-Werror=address-of-temporary`, `-Wno-sign-compare`,
`-Wimplicit-fallthrough` for C++) plus the module's own
`-std=c17 -Wall -Wextra -Werror` (C) and `-std=c++17 -Wall -Wextra -Werror`
(C++).  The order matters: the local flags come last, so `-Wall -Wextra`
re-enables `-Wsign-compare`, `-Wunused-variable` and the rest that Soong's
`-Wno-*` switches off, and `-Werror` turns them into errors.  All of `src/hal`, `src/drv` (including `vdec_ion.c`), `src/c2/MtkossAvcCore.cpp`,
`src/c2/MtkossIonPool.cpp`, `src/c2/MtkossStore.cpp` and
`src/c2/C2MtkossAvcDec.cpp` compile with **no warning**.  Round 2 shipped
`-Wno-unused-parameter -Wno-unused-variable` on the C++ module; both are gone, and
nothing needed them.

`src/c2/service.cpp` is the exception: it includes
`codec2/hidl/1.1/ComponentStore.h`, which needs the headers `hidl-gen` generates
for `android.hardware.media.c2@1.0/1.1` and `android.hardware.media.bufferpool@2.0`.
This tree has neither a built `hidl-gen` nor the `out/soong/.intermediates` those
headers live in, so that one file is **read, not compiled**: it is a copy of the
shape of the tree's own `frameworks/av/media/codec2/hidl/services/vendor.cpp`,
with the store and the seccomp paths replaced.  What would settle it: a build of
this module in a tree that has been built once (`m hidl-gen` is enough to make
the headers appear).

## 3. How to run the tests

    export MTKOSS_TREE=<an Android 11 tree with bionic's crt objects built>
    export MTKOSS_SYSROOT=<the phone root>
    export MTKOSS_PLATFORM=mt6737t
    source tools/emu/env.sh
    components/vdec/tests/run.sh /tmp/vdec-tests

Fifty-four cases with the reference clips, all identical as of this commit:

* `queue`, `mem`, `bits-*` (7) — `libvcodec_utility.so`: a full register program
  through `eHalCmdProc` with every command type, the address translation, the
  poll loop and the ioctls; the memory calls; and the bit reader on five inputs.
  `queue` compares stdout, the emulated kernel's log and every register window;
  the others compare stdout only, because the stock library keeps its context in
  an ION buffer and does cache maintenance through M4U, which the replacement
  does not do (`SPEC.md` 6.3, `AUDIT.md` section 4).
* `drv-*` (12) — `libvcodecdrv.so` on twelve generated streams (CAVLC I/P, QPs
  18-36, 64x64 to 640x480, 2- and 3-slice pictures, picture order 0/2/4/6, a
  deblocking PPS).  Each case runs `tests/drv_t.c` once against the stock library
  and once against the open one and compares stdout, the ioctl log, **every
  register window at the hardware lock, at every `WAIT_ISR` and at the unlock**,
  and **a hash of every ION buffer the hardware would have read**.
* `order-*` (15) — `drv_t --order` on the same streams plus the three `ref-*`
  clips: the stream ends with the NULL ring buffer and the display order and
  buffer returns of `GetParam` are printed and compared, with the hardware
  program (`SPEC.md` 7.10).
* `core-*` (12) — the component's own decode engine (`MtkossAvcCore`) over the
  same twelve streams, once on the stock driver and once on the open one.  It
  compares the driver conversation (call sequence, sequence info, the pictures
  in the order they came out, with their tags and sizes) and checks that the
  open driver programmed the slice.  The engine allocates its pictures through the
  component's own pool (`MtkossIonPool`), so these cases also run the picture
  allocator on every stream.
* `pool` (1) — `tests/pool_t.cpp` allocates a 1920x1088 and a 640x480 picture
  twice: once through `MtkossIonPool`, once through `eVideoMemAlloc`, and
  compares stdout and the whole emulated ION conversation.  It ties the
  component's picture memory to the entry point the stock component uses, which
  `mem` has already compared with the stock library.

* `detile` (1) — `tests/detile_t.c`: the MM21 conversion against a per-sample
  model.
* `drv-ref-*`, `pic-*` (3 + 3) — three clips encoded with libx264 at test time
  (`tests/make_ref.py`; skipped without ffmpeg unless `VCODEC_REF_DIR` names
  pregenerated ones): the driver cases, and the engine's pictures against
  ffmpeg's decode in display order, all three planes, over both drivers.

`VCODEC_REAL_STREAMS=<colon-separated MP4/Annex B files>` adds the driver cases
for real streams; `tests/mp4_to_annexb.py` demuxes the MP4s, so no stock artifact
is committed and an input is never a blob.

## 4. What is proven, and against what

Proven by comparing with the stock libraries on this machine:

* **The register program.**  For every `drv-*` stream, the stock library and the
  open driver write the same values to the same registers of the same windows
  for every picture: 16 writes of the reset sequence, the barrel shifter, the
  reference tables, the sequence/slice words, the output addressing and the two
  start writes.  This is not a register-*count* comparison: the dumps contain
  every non-zero word of every mapped window.
* **The hardware program, access by access.**  Since the first phone run
  (no interrupt after the first lock, `VCODEC_WAITISR` -2) both drivers'
  register accesses are traced in program order (`EMU_TRACE`): every write,
  every read and poll, every ioctl, the ION cache flush and the M4U port
  setting.  `tests/trace_cmp.py` compares them for every picture of every
  `drv-*` stream, buffer addresses normalised and read values ignored
  (`SPEC.md` 7.7.1 lists what was missing before and what is skipped).  The
  register dumps below could not see these differences: a dump shows the final
  value of a word, not that the stock driver read the slice header through the
  hardware, waited on a status bit or configured M4U.
* **What the hardware would read.**  The hash of every ION buffer at every
  picture is identical, so the work buffer holds the same VCL bytes plus the
  access unit delimiter, and the reference-buffer tables hold the same MVAs.
* **The conversation with the device.**  The same opens, mmaps, ioctls and ioctl
  arguments, in the same order (`log.txt`).
* **The pictures the caller sees.**  The same sequence info, the same frame
  buffer fields, the same physical addresses and timestamps.
* **The expected-register files** (`tests/expected/*.json`) are our own derived
  data and lock the register program against future changes even if the stock
  library were to move with it.  They were regenerated for this round; the only
  difference from the set the re-vcodec stream left is the emulated
  `VDEC_MISC+0x104` idle-status word, an artefact of this harness's emulator,
  which no driver writes.
* **The engine.**  `MtkossAvcCore` drives the stock driver and the open one to
  the same calls, results and pictures in the same order on every stream.
* **Display order and buffer return** (`order-*`, `SPEC.md` 7.10).  Every stream
  is also run to its end the way a player ends it, with the NULL ring buffer,
  reading `GetParam(DISP_FRAME_BUFFER)` and `GetParam(FREE_FRAME_BUFFER)` after
  every call: the stock and open drivers show the same pictures in the same
  order, return every buffer exactly once and none early, and their hardware
  programs, including the last picture's started by the flush, are identical.
  The `ref-*` streams cover main profile with CABAC, B pictures with and
  without B references, an IDR in the middle, a 320x240 picture (256 rows of
  tiles) and a 200x120 picture cropped from 208x128.
* **The pictures the engine hands out** (`pic-*`).  The emulator writes ffmpeg's
  decode of each `ref-*` stream into the output buffers in the MM21 layout, one
  picture per decoder interrupt in decode order; the engine's output, converted
  by `mtkoss_mm21_to_planar`, equals ffmpeg's display-order output in all three
  planes for 40, 24 and 20 pictures, over the open driver and over the stock
  driver alike.  `detile` checks the conversion itself against a per-sample model
  for ten sizes and the planar, NV12 and NV21 destinations.
* **The utility replacement**, as in round 1: the command engine, the ioctls and
  their argument bytes, the window mapping and the bit reader.
* **The picture memory.**  `pool` compares the component's allocator with
  `eVideoMemAlloc` line by line in the emulated ION log: the same
  `mt_ion_open("val_public")`, `ion_alloc_mm(len, align 64, flags 3)`,
  `ion_share`, `ion_mmap`, `ION_MM_CONFIG_BUFFER` with module 7 and
  `ION_SYS_GET_PHYS` for a 1920x1088 and a 640x480 picture, and the same release
  sequence.  Flags 3 is `ION_FLAG_CACHED | ION_FLAG_CACHED_NEEDS_SYNC`
  (`drivers/staging/android/uapi/ion.h:59-63` in the kernel tree), not "non
  cached" as `SPEC.md` 7.2 used to say.
* **Real streams.**  `VCODEC_REAL_STREAMS` also ran the driver cases over three
  real AVC streams from the Android trees on this machine, demuxed by
  `tests/mp4_to_annexb.py`:

  | stream | profile, entropy | pictures | result |
  |---|---|---|---|
  | `video_480x360_mp4_h264_1350kbps_30fps_aac_stereo_192kbps_44100hz.mp4` (Android TV sample inputs) | Baseline, CAVLC, 480x384 coded | 241 | identical |
  | `setup_welcome_video.mp4` (LatinIME) | Main, CAVLC, 368x320 cropped to 356x306 | 263 | identical |
  | `H264_MP_960x720_25fps_800kbps_..._s_1_17.mp4` (AOSP media test contents) | Main, CAVLC, **B slices and B reference pictures**, 960x720 | 1939 | identical |

  Identical here means stdout, the ioctl log, every register window at the lock,
  at every `WAIT_ISR` and at the unlock, and every ION buffer hash.  Two things
  came out of this run: the open driver had to accept a stream whose VUI is
  nonsense (`SPEC.md` 7.4), and the test driver's fixed NAL/picture arrays were
  too small for real streams (`tests/drv_t.c`).  On a loaded host the 960x720
  stream needs `MTKOSS_VDEC_TIMEOUT=2400`; the other cases run in seconds.

The comparison is not vacuous.  Moving the slice-type field of the
`AVCVLD+0x98` word one bit up in `h264_pic.c` (`<< 13` written as `<< 12`) makes
`drv-ip320x240` fail at the first picture — `0x0000e000` becomes `0x00007000` in
the dump — while stdout stays byte-identical, which is also why the driver cases
compare the registers and the buffers and not just the returned values.
Likewise, dropping the VLD idle check before the bit reader start
(`vld_wait_idle` in `write_barrel_shifter`, a read only) leaves stdout, the log,
the register dumps and the buffer hashes of `drv-ip240x320` identical; only
`tests/trace_cmp.py` fails, at the first picture's 33rd access.

Only read in the disassembly or the kernel, not compared:

* the `+0x800` special case of `eHalGetMMAP` (no H.264 command uses it);
* the property `mtk.vdec.regdump` (a debug dump, not implemented);
* `eBufInitBS` and the bypass read mode of the bit reader (not reached by H.264);
* the other codecs' use of `libvcodec_utility.so` (out of scope, §1);
* `eVDecDrvQueryCapability`/`SetParam` and the `GetParam` types other than 2,
  3, 15 and 22, which the component does not call and the open driver refuses;
* the stock driver's rule for *when* a picture is shown (`SPEC.md` 7.10): only
  its results were probed, and the open driver uses the standard's rule.

## 5. What the closed driver does only under the emulator

These are properties of the harness, not of the phone, and they are why some
comparisons are what they are:

* **It needs its bit reader fed.**  On the phone the H.264 parser of the closed
  library reads the slice header through the decoder's own bit reader; nothing
  runs the decoder here, so `tests/emu.c` answers those reads from the access
  unit the driver was just given, walking the reference-list and
  weighted-prediction syntax in step with the library (`AUDIT.md` section 5).
  The three internal functions it calls into are reached at fixed offsets that
  belong to this firmware's `libvcodecdrv.so`; a different library makes the
  stock run crash instead of silently passing.
* **It decodes nothing until it has had the parameter sets through `Decode`.**
  The `core-*` cases used to show the closed driver returning pictures without
  ever calling its slice-header parser; the difference from `drv_t` was the
  extra `Decode` of the SPS/PPS that `drv_t` makes after `Init`.  The engine now
  makes it too, and the closed driver programs the decoder in the engine's runs
  (the `pic-*` cases over the stock driver depend on it).  The register programs
  are still compared in the `drv-*` and `order-*` cases: in the engine's runs
  the two drivers return buffers at different calls, so the same picture lands
  in a different buffer (up to that point the traces are identical).
* **It is not deterministic.**  Roughly one run in three it aborts inside
  `libvcodecdrv.so` (`std::bad_alloc` on a garbage allocation size, or a
  `SIGSEGV` in its parser on some streams; `core_t` once printed a blanked
  line it had built before the stock teardown, so it lists its results before
  releasing the driver), and its first call — the
  configuration-data decode — reports failure in some runs.  `run.sh` retries
  the stock run, compares the first complete one, and skips a case it cannot get
  a complete stock run for, with that reason.
* **The ION call right before a picture is a cache flush, not a lookup.**  It
  was described here as "one handle the emulator never allocated" and excluded
  from the comparison; it is `ION_SYS_CACHE_SYNC` with `ION_CACHE_FLUSH_ALL`
  (`SPEC.md` 6.3), whose payload has no handle at the place GET_PHYS keeps
  one.  The emulator now decodes it, both drivers make it, and it is compared.
* **Its M4U port configuration was hidden.**  The libm4u shims log `model:`
  lines, so the port setting the stock driver makes after every lock was never
  compared, and the open driver did not make it.  Both are now logged as an
  ordinary line and compared (`SPEC.md` 6.4).
* **The register model answers both drivers.**  The open driver's accessors go
  through the emulator when built with `MTKOSS_VDEC_EMU` (the tests only), so
  the status words it polls and the bit reader it reads the slice header
  through come from the same model as the stock driver's
  (`AUDIT.md` section 5).  The start-code search (AVCVLD+0x2d8) is modelled as
  finished; before that the stock driver spun 2^20 reads on it per picture and
  went on as if the search had timed out.
* **The `u4TimeoutMs` the composition of the lock request carries** (1000 ms) and
  the uninitialised `eDriverType` in its power-down request are copied or
  tolerated as observed; the kernel only uses them for the encoder types
  (`AUDIT.md` sections 1-2).

## 6. Unknowns

* **The chroma layout.**  The luma of the first phone run, converted from 16x32
  tiles, is bit-exact with `c2.android.avc.decoder` for 240x320 and 640x480
  baseline streams.  The chroma follows the documented MM21 layout (16x16 tiles
  of CbCr, `SPEC.md` 8.4) at the base the program gives it, but no phone run has
  compared it yet.  Symptom if it is wrong: right shapes, wrong or striped
  colour.  What would settle it: per-frame Cb and Cr dumps against the software
  decoder.
* **The first phone run: no interrupt.**  The open driver now does what the
  stock driver does around the program (`SPEC.md` 7.7.1): M4U ports 7..13
  virtual after each lock, an ION FLUSH_ALL, the idle and fetch-ok waits with
  five retries, the start-code search and the slice header read through the
  hardware reader, the sub-parser polls, and the post-interrupt and unlock
  handshakes, also on a timeout.  Which of these the hardware needed is not
  known: the M4U ports and the reader position are the likeliest, since
  without the first the decoder fetches MVAs as physical addresses and without
  the second it starts decoding at the start code.  Proven here: the open and
  stock programs are identical under the emulator.  Not proven: anything about
  real silicon.  What would settle it, on the phone: the decode itself; if it
  still times out, `dmesg` for "DEC ISR, VDEC active" or "Decode done status is
  not 0x1" (`videocodec_kernel_driver_D1.c:528-570`) and for M4U translation
  faults, logcat for `mtkoss-vdec` (the hardware reader disagreeing with our
  parse), and `avc` denials for `/proc/m4u` in the service's domain (the stock
  `mediacodec` process opens the same node through libm4u).
* **`/proc/m4u` access.**  If the service's domain may not open it, the port
  configuration is silently skipped (the stock driver also only logs that) and
  the decode behaves as before this change.
* **The cache invalidate before the copy.**  The pictures are cached ION memory
  (`ION_FLAG_CACHED | ION_FLAG_CACHED_NEEDS_SYNC`, section 4).  The engine now
  invalidates each picture by handle (`ION_CACHE_INVALID_BY_RANGE`) before the
  copy (`SPEC.md` 8.4); the user-address variant crashed the phone kernel; the first phone run showed exact luma without it, so it
  guards against stale lines rather than fixing a seen fault.  If the kernel
  refuses it, logcat shows "cache invalidate failed" and the copy goes on.
* **Display timing.**  The open driver shows a picture as soon as the stream's
  reorder bound allows, earlier than the stock driver (`SPEC.md` 7.10); the
  order is the same.  A stream whose VUI understates its reordering would come
  out with pictures out of order where the stock driver might not.
* **The picture-slot allocator** is an empirical model of the stock driver's
  `AllocateFBuf` (lowest free slot, else the oldest non-reference picture).  It
  reproduces the stock choice on every stream tested; a different reordering or
  DPB configuration is unknown.
* **Syntax the driver parses but does not act on**: MMCO operations 2, 3, 4 and
  6, long-term references with a non-zero index or POC, explicit weighted
  prediction tables, reference-list reordering commands, field/MBAFF pictures,
  SP/SI slices, scaling matrices, and the macroblock layer (CABAC or CAVLC
  payload), which the hardware reads.  A stream using them decodes with the
  hardware's default lists or not at all (`SPEC.md` 7.9).
* **Picture order count type 1** is implemented and no stream in the tests uses
  it.
* **The idle-status value in the emulated MISC window** (`0x11`, `AUDIT.md`
  section 5) is what the stock driver's own poll expects, not a datasheet value.
* **Lock contention** is not modelled: the tests run one instance, and the
  kernel blocks a second one (`AUDIT.md` section 1).
* **Whether the instance name passes VINTF.**  The store registers as
  `IComponentStore/mtkoss`.  The compatibility matrix's `android.hardware.media.c2`
  entry only allows the instance patterns `default[0-9]*` and
  `vendor[0-9]*_software`
  (`hardware/interfaces/compatibility_matrices/compatibility_matrix.5.xml:305-311`),
  and `check_vintf` reports manifest instances that match no pattern — but only
  when the device's matrix is at level R or above
  (`system/libvintf/check_vintf.cpp:421-422`), which a device built from a
  pre-R matrix is not.  A required HAL is not affected either way: the entry is
  `optional="true"`.  What would settle it: `check_vintf` on the phone, or a
  rename to `default1` in `configs/manifest_media_c2_mtkoss.xml` and
  `src/c2/service.cpp` together.
* **The SELinux domain.**  The service runs as `mediacodec` from
  `/system/etc/init`, and this repository ships no `.te` file: a domain for it
  (`init_daemon_domain`) belongs to the device tree's sepolicy.  Without one,
  init refuses the exec and logcat shows the denial; nothing else is affected.
  What would settle it: `ls -Z` and `dmesg | grep avc` after the first boot.
* **The seccomp policy.**  The service enters a copy of the tree's own Codec2
  service policy.  The tree calls that file an example, and this service does
  more with file descriptors than the reference one (ION, `/dev/Vcodec`).  If it
  is too tight the process dies at start with a seccomp kill in `dmesg`.  What
  would settle it: the first boot with `dmesg | grep seccomp`; the workaround is
  an entry in the extended policy file or removing the `SetUpMinijail` call.

## 7. Risks on the first boot

1. The service now carries its own H.264 driver, so an H.264 decode no longer
   goes through the stock `libvcodecdrv.so`.  If the open driver's register
   program or its ION/M4U setup is wrong on real silicon, the failure is a
   corrupted picture, a hung decode (the `WAIT_ISR` timeout is 200 ms) or an M4U
   fault in `dmesg`.  The software decoder is untouched and still works, so a
   broken hardware decode can be worked around by removing the component.
2. The component allocates six picture buffers of 1920x1088x1.5 bytes from ION at
   init, plus the driver's ~7 MB of scratch buffers, on a phone with 512 MB of
   RAM.  If ION cannot serve them the component fails at the first access unit
   (`C2_NO_INIT`), which is visible in logcat but not fatal.
3. The service needs `media_codecs_mtkoss.xml` in `/system/etc`, included from
   the device's `media_codecs.xml` (Android 11 reads no other file name), and the
   VINTF fragment in `/vendor/etc/vintf/manifest`, or the framework does not see
   the store at all (§2.2).  Without the include the log says
   `component 'c2.mtkoss.avc.decoder' not found in xml`.
4. The service is a `class hal` process as `mediacodec`: it needs a usable
   SELinux domain and a seccomp policy that lets it through (§6).  A denial
   leaves the rest of the system untouched — the store simply never registers.
5. A wrong picture layout gives wrong colours, not a crash; a missing cache sync
   gives stale frames (§6).
6. Nothing here reads or writes identity data (IMEI, MAC, serial), and nothing
   dials or sends messages.

## 8. How to go back

The component replaces nothing stock, so removing it is enough:

    adb root; adb remount
    adb shell rm /system/bin/android.hardware.media.c2@1.1-service.mtkoss \
                  /system/etc/media_codecs_mtkoss.xml \
                  /system/etc/init/init.mtkoss.c2.rc \
                  /system/etc/seccomp_policy/android.hardware.media.c2@1.1-mtkoss-seccomp-policy \
                  /system/vendor/etc/vintf/manifest/manifest_media_c2_mtkoss.xml
    adb reboot

The framework then falls back to the codecs in its own `media_codecs_*.xml`, so
H.264 decode keeps working through the software decoder.  If the device was also
built with `MTKOSS_VDEC_REPLACE_VCODEC=1`, put the stock
`/system/lib/libvcodecdrv.so` and `/system/lib/libvcodec_utility.so` back as well
(`root:root`, 0644, `restorecon`) or build without that flag.  Leave the flag off
and the other codecs and the camera keep the closed libraries they link against.
