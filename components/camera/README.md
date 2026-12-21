# camera

The camera path of the MT6735/MT6737 family, taken apart far enough to control a sensor from open
source on a MediaTek 3.18 kernel.

What this component contains today:

- `libmtkoss_camera.so`: sensor power-up, chip id, mode selection, exposure and gain through
  `/dev/kd_camera_hw`; the `/dev/camera-isp` device - reference counting, resets, register pairs and
  the pass-1 buffer ring; the pass-1 preview pipe on top: TG window, port activation, the ring,
  the pass-1-done wait and the dequeue; the open 3A (gray-world AWB, mean-luma AE driving the
  sensor's shutter/gain features); the raw-to-YUV converter; and the loader for the register program
  that the phone's own tuning data has to supply.
- `camera.<platform>.so` (defined in `Android.mk`, **not installed**, built only with
  `MTKOSS_CAMERA_HAL := true`): the open legacy HAL1 module on top of all of it plus
  `libmtkoss_jpeg` — preview at 240x320, still capture at 640x480 with minimal EXIF, the register
  program from a file, and DMA buffers from the device buffer source (`src/hal_bufsrc_ion.c`: ION
  multimedia-heap allocations with M4U MVAs and the camera port configs, cache maintenance by handle
  only). `SPEC.md` §13/§14 and `NOTES.md` say what is missing before it can replace the stock module
  (chiefly feature parity, the captured register program and a phone run); the buffer-source
  sequence is differentially tested against the stock `libcamdrv.so` (`tests/run.sh` §2d).
- the specification of the whole minimal preview path (`SPEC.md` §§5-8: the sensor's RAW output, the
  pipe in order, the interrupt and dequeue protocol, and the register program), with the kernel line or
  the blob address behind every claim;
- the tools that capture what is missing from the phone, without a phone attached to this work:
  `tools/isp-dump.c` (a static 32-bit binary that reads the ISP's register ranges through
  `ISP_READ_REGISTER` and prints them in the format the register-program loader reads, never writing
  anything), `tools/dump2program.py` (a capture, or several, to a program for `cam_pipe_start`) and
  `tools/phone-capture.sh` (one phone session: strace of the camera server, five register dumps a frame
  apart, the MIPI analog window, dmesg, interrupts, the camera log). `NOTES.md` lists the file each
  part of that session produces and the question it settles;
- tests that run the library against an emulated kernel built from the kernel source (`AUDIT.md`
  checks every answer), that compare it with the phone's own libraries, and that run the capture tools
  against the same emulated kernel.

What it does not contain: the ISP module register values and the sensor tuning tables. They exist only
inside the closed libraries and cannot be derived without a phone to measure against, so the pipe takes
them as a data file and refuses the registers the kernel owns (`SPEC.md` §8). `NOTES.md` states the
split, what would close it, and what the HAL still needs.

## Building

The library builds in a LineageOS 18.1 tree like any other module; it needs nothing from the phone:

    MTKOSS_COMPONENTS := camera graphics jpeg      # in device.mk, with MTKOSS_PLATFORM := mt6737t
    MTKOSS_BUILD_COMPONENTS := camera graphics jpeg

## Testing

    export MTKOSS_TREE=~/los18 MTKOSS_SYSROOT=~/ct07-root MTKOSS_PLATFORM=mt6737t
    source tools/emu/env.sh
    components/camera/tests/run.sh /tmp/camera

`tools/camera-extract.py` reads the sensor table out of the phone's `libcameracustom.so`, the TG
register offsets out of its `libcam.halsensor.so` and the ioctl constants out of its camera libraries;
the run fails if the device's `camera.conf`, the platform headers or the registers the pipe writes
disagree with them. Two stock libraries are also driven inside the same emulated kernel: the
`libcamdrv.so` buffer allocator (`IMemDrvImp`), whose ION/M4U command sequence the run compares
against the open buffer source command by command (§2d), and `libcam.halsensor.so`, which some hosts
cannot load — `NOTES.md` explains why that part reports itself as not run there.

## Another phone

1. Find its sensor in its kernel's defconfig (`CONFIG_CUSTOM_KERNEL_IMGSENSOR`) and in its
   `libcameracustom.so`, and write the chip ids, driver names and mode timing into
   `devices/<phone>/camera/camera.conf` as `devices/ctyon-ct07/camera/camera.conf` does.
2. Run `components/camera/tests/run.sh`; if the ioctl constants differ, the platform headers are wrong
   for that kernel and must be updated from its own sources before anything else.
3. Check that its kernel has the same two devices (`kd_camera_hw`, `camera-isp`) and the same
   cameraisp variant: `cameraisp/src/<platform>/Makefile` picks D1 or D2 by `CONFIG_ARCH_MT6735M`.
