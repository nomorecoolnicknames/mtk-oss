# camera — state, unknowns and what a phone run must show

No phone is attached. Everything below was established by reading the kernel sources and the phone's
own binaries, and by running the replacement against an emulated kernel. Nothing here has run on
hardware, and no claim says otherwise.

## State of each blob

| Blob (phone's `system/lib`) | Size | State | Why |
|---|---|---|---|
| `libcameracustom.so` | 5.1 MB | **keep closed** | Almost entirely data: per-sensor ISP/3A/shading defaults (the SP0A09 ISP block alone is 0x28000 bytes), the tuning policy hooks (`refine_OB*, refine_CFA`, ...) and 3.3 MB of tables. Its *interface* is specified; its contents are measurements nobody can make without the part. |
| `libcamdrv.so` | 213 KB | **keep closed; its kernel-facing half is now replaced** | Two different things live in it. The device layer - open, reference count, resets, register windows, the pass-1 ring, the interrupt - is kernel ABI and is now open (`src/isp.c`, `src/pipe.c`). The rest is the command-queue machinery and the virtual register image: `IspDrv::mIspCQModuleInfo` (134 records of `{module, offset, dwords}`) plus `cqAddModule`/`cqRingBuf`. The descriptor table is data and extractable; the *values* are not here. |
| `libimageio_plat_drv.so` | 358 KB | **keep closed** | The pipe state machine (`CamPath_B`, `CamPathPass1`, `ISP_TOP_CTRL`, `IspDrv_B::cam_isp_*_cfg`) that turns an `IspTuningPackage` into register writes. It opens `/dev/camera-isp` exactly once, to send `ISP_SET_USER_PID` (`isp_trigger_signal` 0x322dc); everything else is arithmetic on a staged register image. |
| `libimageio.so` | 125 KB | **keep closed** | Pure C++ glue: it opens no device at all. |
| `libcam.iopipe.so` | 220 KB | **keep closed** | The `NSCam::NSIoPipe` wrappers around the same machinery (`NormalPipe`, `HalPipeWrapper`), plus the module and port descriptor tables. |
| `libcam.halsensor.so` | 219 KB | **partly replaced** | Its sensor half is what `libmtkoss_camera.so` now does openly: `ImgSensorDrv` sends the imgsensor ioctls, `SeninfDrvImp` programs the TG. Its TG register set is now *extracted* from it at test time (`tools/camera-extract.py`), so the replacement's TG writes are compared against the blob's own. A drop-in ABI replacement is still not attempted: the SENINF and MIPI-receiver register fields it programs are undocumented in this kernel. |
| `lib3a.so`, `libcam.hal3a.v3.so`, `libcamalgo.so` | 450 KB / 780 KB / 6.7 MB | **partly replaced** | The sensor-facing half of 3A is now open: `src/threea.c` computes exposure (mean-luma AE) and white balance (gray-world AWB) over the pass-1 frame and writes them through the same feature ioctls the stock path uses (3004/3006) with the same ranges (SPEC.md §12), tested against the emulated kernel, and the open HAL runs it per frame. What is not replaced: the libraries themselves — the stock HAL still links them, no tuning table is copied, and the stock 3A's per-scene decisions are unknown. |
| `libJpgEncPipe.so`, `libJpgDecPipe.so`, `libSwJpgCodec.so` | 30/55/22 KB | **partly replaced (encoder), see `components/jpeg`** | The hardware JPEG encoder over `/proc/mtk_jpeg` is open in `components/jpeg` (`libmtkoss_jpeg`, differentially tested against `libJpgEncPipe.so`); the decoder and the software codec are still closed there. |
| `libdpframework.so` | 415 KB | **keep closed, not needed** | A command-queue client (`/proc/mtk_cmdq`), not an MDP driver; this kernel has no MDP device. |
| `hw/camera.mt6737t.so` (HAL 1.0 module) | 43 KB | **partly replaced** | The open HAL exists (`src/hal.c`, SPEC.md §13): a legacy HAL1 module on the open sensor library, pipe, 3A and JPEG, tested end to end in emulation. It is built but **not installed** (not in `MTKOSS_camera_PACKAGES`): its DMA buffer source is still the test-only malloc one, and a ROM build refuses to start preview rather than DMA to placeholder addresses. What is missing before it can replace the stock module: the device buffer source (ION + `/proc/m4u`, `src/hal_bufsrc.h`), the captured register program (the phone session above), and a phone run. |

Nothing is deleted this round. What is finished: the sensor control library, the ISP device layer, the
pass-1 preview pipe, the open 3A (`src/threea.c`, SPEC.md §12), the open camera HAL (`src/hal.c`,
SPEC.md §13, built but not installed), and the tools that capture the register program the pipe needs
from the phone (`tools/isp-dump.c`, `tools/dump2program.py`, `tools/phone-capture.sh`).

## Verdicts for the rest of the camera blob set

The table above names the blobs on the preview path. The image carries more camera-named files; this
section gives every one of them a verdict, with the check behind it. The check is mechanical: for each
blob, a string scan of every ELF in `system/lib`, `system/lib/hw`, `system/vendor/lib` and `system/bin`
(and of the APKs in `app/`/`priv-app/`) for its filename — which catches both `DT_NEEDED` entries and
`dlopen` strings — lists who loads it. `bin/linker` matches everything and is ignored as a false
positive. The scan says *who references the name*, not who successfully loads it; a phone run stays
the final word.

| Group | Blobs | Verdict | Evidence |
|---|---|---|---|
| AOSP framework camera libraries | `libcamera_client.so`, `libcameraservice.so`, `libcamera2ndk.so`, `libcamera_metadata.so`, `android.hardware.camera.*.so`, `vendor/lib/camera.device@*-impl.so`, `libjpeg.so`, `vendor.lineage.camera.motor@1.0.so` | **replaced by AOSP** | All build from the Android 11 tree's open source (frameworks/av, hardware/interfaces/camera, external/libjpeg-turbo, LineageOS); the ROM compiles them, the phone's copies are stock builds. Whether the MTK-patched stock `libcamera_client.so` carries extra symbols only the vendor blobs use is unverified — and moot once those blobs are gone (next row). |
| The stock HAL module | `lib/hw/camera.mt6737t.so` | **partly replaced** | The open module exists and is tested in emulation (§13); not installed yet — the DMA buffer source is missing (above). The scan shows nothing else in the image references it by name: it is found by `hw_get_module` constructing `camera.<variant>.so` at run time. |
| The vendor camera pipeline family | `libcam.camadapter/client/camnode/camshot/device1/device3/exif/exif.v3/iopipe/metadata/metadataprovider/paramsmgr/sdkclient/utils/utils.cpuctrl/utils.sensorlistener.so`, `libcam1_utils.so`, `libcam3_app/hwnode/hwpipeline/pipeline/utils.so`, `libcam_hwutils.so`, `libcam_mmp.so`, `libcam_platform.so`, `libcam_utils.so`, `libcamalgo.so`, `lib3a.so`, `lib3a_sample.so`, `libcam.hal3a.v3.so`, `libcam.hal3a.v3.dng.so`, `libn3d3a.so`, `libacdk.so`, `libfeatureio.so`, `libfeatureiodrv.so`, `libcameracustom.so`, `libmtkcamera_client.so`, `libmmsdkservice.so`, `libmmsdkservice.feature.so` | **still closed today; delete candidates the day the open HAL is installed** | The scan shows their only users are each other and `camera.mt6737t.so` — the stock HAL module is the single root of the whole family (`libacdk.so` is referenced by nothing at all; `libmmsdkservice.so` only by the stock module). No APK references any of them. Once the open module takes the slot, nothing in the image loads this family, and deleting it is the better result. Two caveats: `libcameracustom.so` is still read at *test* time by `tools/camera-extract.py` (from the sysroot, not the phone), so keep a copy outside the image; and the scan covers this system tree — a vendor app installed later could re-introduce a user, which the same scan would catch. |
| JPEG family | `libJpgEncPipe.so`, `libJpgDecPipe.so`, `libSwJpgCodec.so`, `libmtkjpeg.so`, `libmhalImageCodec.so` | see `components/jpeg/NOTES.md` | Encoder partly replaced (open `libmtkoss_jpeg`, differential test passes); decoder, software codec and `libmhalImageCodec` still closed; `libmtkjpeg.so` replaced by AOSP libjpeg but not drop-in. The scan adds: `libmhalImageCodec.so` is also referenced by `libMtkOmxVdecEx.so` (video decoder, the media stream's blob), so its deletion is that stream's call, not this one's. |
| Command-queue client | `libdpframework.so` | **keep closed, not needed** | Existing row above: this kernel has no MDP device; the open path does not use it. |

## What was compared against the blob, and what was only read

Compared, mechanically, in `tests/run.sh`:

- the sensor table of `libcameracustom.so` (chip ids, driver names) against the device configuration;
- every sensor and ISP ioctl constant the replacement sends, against the constants found in the
  phone's libraries (16 words in `libcam.halsensor.so`, 65 in `libcamdrv.so`, 1 in
  `libimageio_plat_drv.so`; the pass-1 reset only appears after the extractor learned the 32-bit `MOV`
  form - `IspDrvImp::reset` 0xb498 loads `0x6b00` that way);
- the TG register offsets the pipe programs (0x4410, 0x4414, 0x4418, 0x441c) against the offsets the
  stock `SeninfDrvImp` functions address (0x4028, 0x4410, 0x4414, 0x4418, 0x441c, 0x4420, decoded from
  `setTg1Cfg` 0x18588, `setTg1ViewFinderMode` 0x1902c and `setTg1GrabRange` 0x18ec4);
- the structure sizes and field offsets of the ioctl arguments (84-byte `ISP_WAIT_IRQ_STRUCT`,
  152-byte dequeue answer, 136-byte buffer description, 20-byte buffer control) against the kernel
  headers through the platform header's own numbers;
- the register capture tool: that it opens `/dev/camera-isp` read only (the static binary's own
  `openat` is in qemu's syscall trace), that it asks for nothing but `ISP_READ_REGISTER`, that every
  value it reports sits at the offset it reports it for (the emulated kernel answers with a value
  that carries its offset, so a wrong base is a mismatch and not a plausible number), that the MIPI
  analog window is mapped with `PROT_READ` alone, and that a capture converted to a program lands the
  value read at 0x4004 back at 0x4004 in the register window `cam_pipe_start` would use;
- the open 3A: the AWB gains against hand-computed gray-world results (neutral, warm, clamped, and
  the same scene under all four CFA arrangements), and the AE sensor writes against the hand-computed
  control law — the emulated kernel's trace is checked for feature ids 3004/3006 carrying exactly the
  shutter and gain values the law produces, including the clamp cases (minimum shutter, maximum gain,
  all-black frame). This compares the replacement against the *kernel contract*, not against
  `lib3a.so`: the stock 3A's decisions are unknown (SPEC.md §12);
- the open HAL, driven through its public interface exactly like the camera service drives it
  (dlopen + `HAL_MODULE_INFO_SYM`), with a fake preview window and a fake gralloc module preloaded
  in place of the phone's: the module facts and open error paths; the parameter round trips including
  the refused values; preview frames converted to a **hand-computed** uniform grey (the emulated
  kernel fills every frame with a fixed RGGB pattern, so the gray-world gains are exactly 2.0/1.0/2.0
  and every converted pixel is 128 — the test also checks the converter did not write into the
  buffer padding); the 3A's sensor writes appearing in the emulated kernel's trace while the HAL
  streams; the register program file being found and passed to the pipe; and a still JPEG that
  arrives through the HAL1 callbacks and **decodes back to exactly the same grey** (640x480,
  r=g=b=128). The JPEG byte size in `tests/expected/hal_picture.out` is a regression anchor for the
  host's libjpeg, not a hand-computed value; every pixel value in these tests is.

Only read in the disassembly, not compared by a running program:

- the order the stock pipe issues its commands in (reference count, key, TG, port activation, ring,
  viewfinder). `src/pipe.c` follows it, but the stock code path cannot be executed here;
- the virtual register image and the command-queue mechanism: the descriptor table's record layout was
  decoded from `getIspCQModuleInfo` 0x79c9 and `cqAddModule` 0xcc79 and cross-checked against two
  register offsets the kernel names, but no record was ever applied to hardware;
- the SENINF, PLL and MIPI-receiver programming, which is why the pipe maps those windows and writes
  nothing into them;
- the ION flags and M4U port set the stock layer uses, and everything about `libcameracustom.so`.

The stock side of the comparison is still SKIP on this host: `libcam.halsensor.so` loads and its
constructor runs, but `ImgSensorDrv::getInstance()` faults at address 0x4 in the static-guard path.
What would settle it: a host that provides the vendor graphics shim the phone uses, or `gdb` on an ARM
target.

## Reading the registers back: which way, and why

`SPEC.md` §9 has the evidence; this is the decision it leads to. The capture tool opens
`/dev/camera-isp` **read only** and takes every register through `ISP_READ_REGISTER`, and it maps the
one window it cannot reach that way (`-x`, the MIPI analog block at 0x10215000) with `PROT_READ`.

- A second open while the stock HAL streams is safe: `ISP_open` only resets the device for its first
  user and otherwise counts the user and takes one more clock reference (`camera_isp_D1.c:10976-10984`,
  `:11105`), and `ISP_release` with users left goes straight to its exit, clearing no viewfinder bit
  and freeing no buffer (`:11141-11146`), while its clock disable is the matching decrement (`:11218`).
- `-x` reads the two MIPI analog registers the driver itself reads in its own error dump while a
  stream is running (`:2583-2590`), so it asks nothing more of that block than the vendor's diagnostics
  already do. It is off by default because it maps a window outside the ISP aperture, and a wrong
  address in an analog block is not a register the driver would ever have read.
- The ioctl is preferred over a mapping of the whole IMGSYS window because it addresses the aperture
  the loader numbers (offset `n` is window offset `0x4000 + n`), it needs no `mmap`, and it cannot be
  used to *write*: the tool never calls `ISP_WRITE_REGISTER`, and a mapping of the same block would be
  writable.
- `ISP_DUMP_REG` is not used even though it sounds right: it writes registers before dumping them
  (`:2552-2560`).
- Nothing in the tool resets, enqueues, dequeues, waits for an interrupt or registers an irq key.
- The interrupt status registers are **not** read: the driver reads each one exactly once per interrupt
  into a software copy and never writes any of them back, which is what a read-to-clear status register
  looks like (`SPEC.md` §9.4). Reading one during a preview could eat that preview's interrupt, so the
  capture says "# not read" in its place, and `-I` is the flag that takes that risk on purpose. This is
  the one place where the tool's default is narrower than "every register the driver defines".

The one thing the tool cannot make safe on paper is *which addresses exist*: a read of an address the
ISP does not decode is a bus error, and on this SoC a bus error inside a register read is a kernel
oops with a preview running underneath. So the default reads only ranges the vendor's own dumps read
(`SPEC.md` §9.3), and skips the status registers inside them (§9.4): 0x4000-0x8000 (the ISP block,
which includes the pass-1 DMA block at 0x7300), the SENINF window up to 0x8c00, and sixteen registers
of the MIPI receiver config window; the whole
aperture is behind `-a` with that risk written next to it. If the maintainer's first dump returns
without a bus error, `-a` gives the complete picture and that becomes the default in a later round.

## The phone session

No phone is attached to this work; the maintainer runs the tools there. One session, one capture
directory, and `tools/phone-capture.sh` collects all of it:

    adb push components/camera/out/isp-dump components/camera/tools/phone-capture.sh /data/local/tmp/
    # start the stock camera app, get a preview
    adb shell su -c 'sh /data/local/tmp/phone-capture.sh -o /data/local/tmp/capture'
    adb pull /data/local/tmp/capture

| Output | Answers |
|---|---|
| `env.txt` | which build and kernel the capture belongs to, the tool's hash, the traced pid |
| `strace-camera.txt` | which register windows the stock stack maps and on which descriptor (the "mapped twice" row below); the mode it opens `/dev/camera-isp` with; every ioctl number and argument byte it sends, which is the sequence `src/pipe.c` is compared against |
| `isp-frame.01.txt`..`05` | the pass-1 module register values for the mode the preview runs (the lines that do not change between frames), which registers change per frame, whether the ISP's frame counter needs a userspace write, and whether `image.xsize`/`stride` in the enqueue descriptor are bytes or words - the DMA registers read back what the hardware used |
| `isp-analog.txt` | the MIPI receiver analog settings the stock stack left behind (DPHY/clock), the part of the SENINF/MIPI row a read can settle |
| `dmesg.txt` | whether the sensor probed and which id it answered, DMA or interrupt errors, and - if a read hit undecoded space - the bus error, which would be the reason to keep `-a` off |
| `interrupts.txt` | which interrupt line carries pass-1 done on this board, and the real frame rate; the safe way to see the interrupts, since no register is read for it |
| `logcat.txt` | which HAL and which sensor mode the stock stack selected, i.e. which mode the captured registers belong to |
| `commands.txt` | the exact commands, for a second session that has to reproduce the first |

After the capture, `tools/dump2program.py --stable capture/isp-frame.0*.txt -o preview.prog` turns
the configuration into a program for `cam_pipe_start` (`tests/fixtures/program.txt` says what such a
file looks like, and what it is not). Nothing in the session writes a register or starts a stream.

For the open HAL (§13) the program then goes to the first path the HAL looks for:

    adb root && adb remount   # or build it into the image
    adb push preview.prog /vendor/etc/mtkoss/camera_program.txt

(`/system/etc/mtkoss/camera_program.txt` and `/data/misc/mtkoss/camera_program.txt` are the
fallbacks; `MTKOSS_CAMERA_PROGRAM` overrides all of them for bring-up.) The HAL logs which file it
took — `camera-hal: start: ISP register program ...` — or that it found none. Without the file the
pipe still runs, but the ISP modules are unconfigured and the picture on the phone is not usable;
the capture above is the step that produces the file.

The script itself is checked here only as a dry run (`-n`), plus `sh -n`: it cannot be run without a
phone. The trace it takes may be refused by SELinux on a production build - `strace -p` needs ptrace
on the camera server - and the script says so when strace is missing; whether it is allowed is one of
the things the session reports.

## Unknowns

The `phone-capture.sh` column says which file from the session in the section above closes the row.

| Question | What would settle it | Phone file |
|---|---|---|
| The pass-1 module register values for 640x480 on this sensor | a register capture of a working stock preview: the mapped block dumped while the stock HAL streams, or the stock's stores recorded through an interposed `mmap`. `src/program.c` applies exactly such a file. | `isp-frame.*` |
| Whether the stock really maps the ISP block twice, and on which descriptor | `strace -e trace=mmap,open` of the stock HAL on the phone. `kd_camera_hw` has no `mmap` at all (`kd_sensorlist.c:2986-2994`), so the mapping must come through `/dev/camera-isp`; which object opens it is what the trace would show. | `strace-camera.txt` |
| The SENINF and MIPI-receiver register fields (lane count, settle, muxing) | the phone's `seninf_reg.h` from the matching vendor drop, or a capture. The kernel only maps those windows. | `strace-camera.txt` (which windows are mapped), `isp-analog.txt` (the values), and still a vendor header for the field layout |
| What `.mipi_data_lp2hs_settle_dc = 85` means in nanoseconds | a MIPI capture or the sensor's datasheet; the driver does not convert the unit. | - |
| Whether `image.xsize`/`stride` in the enqueue descriptor are bytes or words for RAW10 | reading the DMA registers back after one frame on the phone (`ISP_READ_REGISTER` of 0x7300..0x7320 while streaming) - the kernel never looks at the fields. | `isp-frame.*`, lines 0x7300-0x7320 |
| Whether the ISP needs the frame counter (`FBC`) written by userspace as well | a frame trace on the phone: the kernel pulses `RCNT_INC` at SOF (`camera_isp_D1.c:9353-9366`), which should be enough, but no dump confirms it for this sensor. | `isp-frame.*`, lines 0x40f0/0x40f4 across frames |
| Whether the CAMSV path would take this sensor's MIPI RAW into memory with fewer registers | the `CAMSV_FMT_SEL` (0x9004) field layout, then one frame. It would still be Bayer, not YUV. | `isp-frame.*`, line 0x9004 (why `-a` exists) |
| Which `CAMERA_DATA_TYPE_ENUM` index is which NVRAM structure | the ALPS `nvram_camera_*.h` of the matching vendor drop. | - |
| The real interrupt latency and the safe ring depth on this phone | a phone run: how many buffers the ring holds before pass-1 done arrives. The model has no timing. | `interrupts.txt` (frame rate), and a run of the open pipe itself |
| Which addresses of the aperture the ISP decodes | the phone: a read that faults is a bus error in `dmesg.txt`, one that returns is a register. That is what `-a` is for. | `dmesg.txt` after `-a` |
| The camera orientation the stock HAL reports (the open HAL ships a placeholder 0) | `dumpsys media.camera` or the stock HAL's `get_camera_info` on the phone; the panel is portrait and the sensor landscape, so 0 is almost certainly wrong. | `logcat.txt` / a `dumpsys` line added to `phone-capture.sh` |
| The parameter set the stock HAL accepts (the open HAL implements four keys and stores the rest) | `camera.get_parameters` dump from the stock HAL on the phone. | `logcat.txt` |
| Whether M4U-mapped malloc/ION memory needs explicit cache maintenance around each frame on this CPU | a phone run of the open pipe with the device buffer source: garbage or tearing in the frame means a missing cache sync (`MEDIA_M4U_T_CACHE_SYNC`, `media_m4u.h`). | a run of the open HAL itself |

## The open camera HAL: what exists and what is missing

The sketch below was round 1's plan; **Path A is now implemented** (`src/hal.c`, SPEC.md §13) and
tested end to end in emulation. Path B (HAL3) remains the better long-term target and is not started.

What the implemented HAL does: one camera (main sensor), preview at 240x320 YV12 through the open
pipe with the open 3A running per frame, still capture at 640x480 encoded by `libmtkoss_jpeg` and
delivered through the HAL1 callbacks, parameters (`preview-size`, `picture-size`, `jpeg-quality`,
`preview-format`), and the ISP register program loaded from a file (the phone session above says how
to produce it and where to put it).

What is missing before it can replace `hw/camera.mt6737t.so`, in order:

1. **The DMA buffer source.** The pipe needs buffers with an MVA the ISP can write to. The HAL
   currently uses the test-only malloc source (`src/hal_bufsrc.h`); a ROM build without
   `CAM_HAL_ALLOW_MALLOC_BUFS` refuses to start preview rather than DMA to placeholder addresses.
   The device source allocates with ION (components/graphics, `graphics_ion_client.h`) and turns the
   buffer into an MVA for the camera's IMGO port through `/proc/m4u` — the kernel API takes a
   userspace VA range and pins it (`m4u.c:595-617` `m4u_alloc_mva`; port `M4U_PORT_IMGO`,
   `drivers/misc/mediatek/m4u/mt6735/m4u_port.h`; ioctl numbers in
   `platform/mt6735-k3.18/media_m4u.h`), so it may not need libm4u at all. What would settle it: a
   phone run of the open pipe with such buffers, watching `dmesg` for DMA faults.
2. **The register program** (Unknowns row 1): without it the ISP modules are unconfigured and no
   HAL code fixes that. The capture session above produces it.
3. **A phone run** of the whole path, and then the install: add `camera.$(TARGET_BOARD_PLATFORM)` to
   `MTKOSS_camera_PACKAGES` and `lib/hw/camera.$(TARGET_BOARD_PLATFORM).so` to
   `MTKOSS_camera_REPLACES` (component.mk), with the jpeg component enabled too
   (`MTKOSS_camera_REQUIRES` does not list it yet because the HAL is not installed).

Smaller gaps, all stated in the code: the reported camera orientation is a placeholder constant
(Unknowns, new row below); recording, auto focus, preview callbacks and EXIF are not implemented;
the sub sensor is not wired into the open pipe; `take_picture` needs a running preview.

## How to build

In a LineageOS 18.1 tree, as with every mtk-oss component:

    # device.mk
    MTKOSS_PLATFORM   := mt6737t
    MTKOSS_COMPONENTS := camera
    include hardware/mtk-oss/mtk-oss.mk

    # BoardConfig.mk
    MTKOSS_BUILD_COMPONENTS := camera

The result is `libmtkoss_camera.so` in `/system/lib` (32-bit): sensor control, the ISP device layer,
the pass-1 pipe, the register-program loader, the open 3A and the frame converter. It needs nothing
from the phone at build time.

The same `Android.mk` also defines the open HAL module `camera.$(TARGET_BOARD_PLATFORM).so` (into
`/system/lib/hw`), but the component does not install it (component.mk explains why: the DMA buffer
source is still test-only, and the module refuses to start preview in a ROM build). Building it
requires the jpeg component enabled as well, for `libmtkoss_jpeg`.

The same `Android.mk` builds `isp-dump` into `/system/xbin` as a static binary with no libc, no dynamic
linker and no crt objects (`LOCAL_NO_CRT`, `-Wl,-e,_start`): it is the only file of this component that
is meant to be run by hand, and it runs whatever state `/system` is in. Outside a ROM tree, the same
binary builds with the harness toolchain, which is the path the tests use:

    source tools/emu/env.sh                      # MTKOSS_TREE, MTKOSS_PLATFORM set
    cd components/camera
    tools/build.sh out ../../platform/mt6735-k3.18
    # -> out/isp-dump       static, no libc, for the phone   (clang -static -nostdlib -Wl,-e,_start)
    # -> out/isp-dump-test  the same source linked against libc, for the emulated kernel

`out/isp-dump` is 11 KB and `readelf -d` says it has no dynamic section at all. Confirming the two
properties on a built file:

    $MTKOSS_RUN32 out/isp-dump -h            # prints its usage under qemu-arm
    readelf -l out/isp-dump | grep INTERP    # nothing: there is no interpreter

## How to run the tests

    export MTKOSS_TREE=~/los18 MTKOSS_SYSROOT=~/ct07-root MTKOSS_PLATFORM=mt6737t
    export ARMCC=~/…/tools/emu/armcc RUN32=~/…/tools/emu/run32
    source tools/emu/env.sh
    components/camera/tests/run.sh /tmp/camera

The run builds the library, the emulated kernel, the HAL module with its fake gralloc, seven drivers
and the two tool binaries; checks the ABI
against the platform headers, the kernel's register offsets and the stock constants; replays the sensor
scenarios, the preview pipe, a timeout, a register program and a programmed preview; runs the 3A
scenarios (AWB against hand-computed gains, AE against the hand-computed control law with the sensor
writes checked in the emulated kernel's trace); drives the HAL through its public interface with a fake
preview window and fake gralloc (module facts, parameters, preview frames against the hand-computed
grey, the program file, a still JPEG decoded back to the same grey); checks the call
order; runs `isp-dump` against the emulated kernel and checks what it asked for and what came back;
converts a synthetic capture with `tools/dump2program.py` and compares it with the expected program;
round-trips a whole dump through `cam_pipe_start`; dry-runs `phone-capture.sh`; and ends with the
stock-library comparison (SKIP where the host cannot load it). It exits non-zero on any difference.
The HAL scenarios need the jpeg component's test build (`components/jpeg/tests/build.sh`, invoked by
the camera build script) and take a minute or two under qemu: the converter runs in software on an
emulated CPU.

Two of those checks are worth naming, because they are the ones that would catch a silent lie:

- the emulated kernel answers every register with a value that carries its own offset, so the dump is
  compared offset by offset - a tool that read the wrong base, or a converter that renumbered anything,
  produces a mismatch rather than a plausible number;
- the static binary is run under `qemu -strace`, where its own `openat("/dev/camera-isp", O_RDONLY)`
  and its `exit_group(2)` appear with no libc in between. That is the artifact the phone gets.

## Risks on the first boot

The library is installed beside the stock ones and nothing calls it yet:

- `component.mk` replaces no file, so the stock HAL and libraries are untouched;
- nothing runs at boot; a device is opened only when a caller asks;
- no property, no sysfs write, no file is written anywhere.

`isp-dump` is installed but inert: nothing calls it, and it does nothing until someone runs it with
arguments. Its own risks are on the phone session, not on the boot:

- a read of an undecoded address can fault the bus; the default list avoids the addresses nobody has
  shown to be decoded, and `-a` is the flag that gives that up (`SPEC.md` §9.3);
- a read of an interrupt status register may clear it (`SPEC.md` §9.4); those registers are skipped by
  default and `-I` is the flag that reads them anyway;
- the second open is safe by the driver's own reference counting (`SPEC.md` §9.2), but the tool must
  stay a *reader*: it has no code path that writes a register, resets a block or enqueues a buffer, and
  the tests check that no other ioctl is issued;
- on a production build, `strace -p` on the camera server may be refused by SELinux; the script
  reports that instead of changing the policy.

When a HAL starts using the pipe, the risks to watch are: a second client of `/dev/kd_camera_hw` (a
`T_CLOSE` from one process powers the module off under another, `SPEC.md` §3.4); an ISP reset while
another pipe streams (`SPEC.md` §6.10); and a captured register program from a *different* sensor mode
being replayed into a running stream - the program is data, so nothing validates its contents.

The open HAL adds its own, all currently moot because the module is not installed:

- if someone installs `camera.mt6737t.so` from this component before the device buffer source exists,
  a ROM build refuses `start_preview` (no `CAM_HAL_ALLOW_MALLOC_BUFS`) rather than DMA to placeholder
  addresses — the camera app would see an open failure, not a crash; a build that defines the macro
  anyway would corrupt memory, which is exactly why the macro exists as a separate switch;
- the HAL runs the open 3A every frame, so once it streams, the sensor's exposure and gain change
  under the app's feet — intended, but the first phone run should watch the trace;
- the AE target (512 on the 10-bit scale) and the AWB clamp range are chosen constants, not tuning
  values: the first pictures will be exposed differently from stock.

## How to go back to the blob

Nothing was replaced, so there is nothing to restore: drop `camera` from `MTKOSS_COMPONENTS` and
rebuild. `isp-dump` disappears with the component; it holds no state on the device, so nothing else
has to be undone. If a later step does replace stock files, they are listed in `MTKOSS_camera_REPLACES`; dropping
the component puts the vendor blobs back, because `mtk-oss.mk` only filters the stock copies out for
listed components.
