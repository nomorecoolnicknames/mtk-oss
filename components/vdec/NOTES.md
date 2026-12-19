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

Thirty cases, all identical as of this commit:

* `queue`, `mem`, `bits-*` (7) — `libvcodec_utility.so`: a full register program
  through `eHalCmdProc` with every command type, the address translation, the
  poll loop and the ioctls; the memory calls; and the bit reader on five inputs.
  `queue` compares stdout, the emulated kernel's log and every register window;
  the others compare stdout only, because the stock library keeps its context in
  an ION buffer and does cache maintenance through M4U, which the replacement
  does not do (`SPEC.md` 6.3, `AUDIT.md` section 4).
* `drv-*` (11) — `libvcodecdrv.so` on eleven generated streams (CAVLC I/P, QPs
  18-36, 64x64 to 640x480, 2- and 3-slice pictures, picture order 0/2/4/6, a
  deblocking PPS).  Each case runs `tests/drv_t.c` once against the stock library
  and once against the open one and compares stdout, the ioctl log, **every
  register window at the hardware lock, at every `WAIT_ISR` and at the unlock**,
  and **a hash of every ION buffer the hardware would have read**.
* `core-*` (11) — the component's own decode engine (`MtkossAvcCore`) over the
  same eleven streams, once on the stock driver and once on the open one.  It
  compares the driver conversation (call sequence, sequence info, output pictures
  with their physical addresses and timestamps) and checks that the open driver
  programmed the slice.  The engine allocates its pictures through the
  component's own pool (`MtkossIonPool`), so these cases also run the picture
  allocator on every stream.
* `pool` (1) — `tests/pool_t.cpp` allocates a 1920x1088 and a 640x480 picture
  twice: once through `MtkossIonPool`, once through `eVideoMemAlloc`, and
  compares stdout and the whole emulated ION conversation.  It ties the
  component's picture memory to the entry point the stock component uses, which
  `mem` has already compared with the stock library.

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
  the same result on all eleven streams.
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

Only read in the disassembly or the kernel, not compared:

* the `+0x800` special case of `eHalGetMMAP` (no H.264 command uses it);
* the property `mtk.vdec.regdump` (a debug dump, not implemented);
* `eBufInitBS` and the bypass read mode of the bit reader (not reached by H.264);
* the other codecs' use of `libvcodec_utility.so` (out of scope, §1);
* `eVDecDrvQueryCapability`/`GetParam`/`SetParam`, which the component does not
  call and the open driver refuses.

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
* **It does not program the decoder when it is driven one access unit at a
  time.**  In the `core-*` cases the closed driver returns pictures without ever
  calling its slice-header parser, so there is no stock register program to
  compare; those cases compare the driver conversation and check that the open
  driver did program the slice.  Driven one VCL NAL per call (`drv-*`), it does
  program, and that is where the register programs are compared.
* **It is not deterministic.**  Roughly one run in three it aborts inside
  `libvcodecdrv.so` (`std::bad_alloc` on a garbage allocation size, or a
  `SIGSEGV` in its parser on some streams), and its first call — the
  configuration-data decode — reports failure in some runs.  `run.sh` retries
  the stock run, compares the first complete one, and skips a case it cannot get
  a complete stock run for, with that reason.
* **It asks ION for one handle the emulator never allocated**, right before it
  starts a picture (handle 1812 in one run).  The emulator answers like ION
  would for an unknown handle, an error the driver ignores, and the line is
  marked `model:` so that it is not compared: our driver never makes that call.
* **The `u4TimeoutMs` the composition of the lock request carries** (1000 ms) and
  the uninitialised `eDriverType` in its power-down request are copied or
  tolerated as observed; the kernel only uses them for the encoder types
  (`AUDIT.md` sections 1-2).

## 6. Unknowns

* **The picture layout the hardware writes.**  The driver interface says where
  the picture buffer is, not how the pixels are arranged.  The component copies
  a planar luma plane at the driver's pitch and de-interleaves the chroma as
  CbCr into YV12.  If pictures come out with wrong or swapped colour,
  `fillOutput()` in `src/c2/C2MtkossAvcDec.cpp` is the only place to change.
  What would settle it: decode a known frame on the phone and compare with the
  software decoder's output.  **No pixels are compared by any test here.**
* **M4U and cache.**  The open driver does no `libm4u` port configuration and no
  cache maintenance; it relies on what the stock utility and `libm4u` do around
  it.  On the phone the decoder reads the work buffer through M4U, so a wrong
  port or a stale cache would show up as corrupted input or a bus fault.  What
  would settle it: a run with the cache operations restored, or a decode of a
  large stream on the phone with `dmesg` watched for M4U faults.
* **The pictures are cached memory without a sync.**  ION is asked for
  `ION_FLAG_CACHED | ION_FLAG_CACHED_NEEDS_SYNC` (section 4), which means the
  CPU side of the buffer is the caller's responsibility.  The stock component
  syncs through M4U or `libion_mtk`; this component neither syncs nor invalidates
  before it copies a picture out, because nothing here can tell whether the
  mapping needs it on this SoC.  Symptom if it does: smeared or stale frames in
  `fillOutput()`, not a crash.  What would settle it: an `ION_SYS_CACHE_SYNC`
  (`ION_CMD_SYSTEM`, `ION_CACHE_INVALID_BY_RANGE`, `drivers/staging/android/ion/
  mtk/ion_drv.h:31-47`) after the hardware finishes a picture, added when a phone
  run shows it is needed.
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
