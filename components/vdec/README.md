# vdec: H.264 decoding with no closed library

Three pieces of the phone's video decode stack, written from the ABI and the
kernel source instead of copied from the closed libraries:

* **`libvcodecdrv_h264`** — the H.264 half of `libvcodecdrv.so`: the nine
  `eVDecDrv*` entries, an H.264 parser for the fields the hardware needs, and
  the register program that drives the phone's VDEC through `/dev/Vcodec`.  It
  is linked into the Codec2 service, so the service decodes without loading any
  closed library.  The stock `libvcodecdrv.so` stays on the device for the other
  codecs.  `SPEC.md` section 7 is its interface and its registers.
* **`c2.mtkoss.avc.decoder`** — a Codec2 component (Android 11) that decodes
  H.264 through that driver and hands the display YV12 frames.
* **`libvcodec_utility.so`** — the library every MediaTek video driver calls
  into: the command engine that turns a driver's register program into ioctls on
  `/dev/Vcodec` (`eHalCmdProc`), the bit reader the parsers use (`eBuf*`), the
  ION/M4U memory manager (`eVideoMem*`) and the power, lock and interrupt calls.
  This replacement covers what H.264 decode needs; it is installed only with
  `MTKOSS_VDEC_REPLACE_VCODEC=1`, because the other codecs' drivers call into it
  too.  `SPEC.md` sections 1-6 say what is covered and what is not.

`AUDIT.md` checks the emulated kernel in the tests against the kernel source, and
`NOTES.md` says what is proven, what is only read in the disassembly, and what
only a run on the phone can settle.

## Build

Inside an Android 11 tree with the repository at `hardware/mtk-oss`:

    MTKOSS_COMPONENTS += vdec

in the product makefile, plus the usual `MTKOSS_PLATFORM`/`MTKOSS_SYSROOT`
settings described in the repository's README.

## Test

    export MTKOSS_TREE=... MTKOSS_SYSROOT=... MTKOSS_PLATFORM=mt6737t
    source tools/emu/env.sh
    components/vdec/tests/run.sh /tmp/vdec-tests

The script builds the two replacements, the emulated kernel (`tests/emu.c`, an
`LD_PRELOAD` library that answers `/dev/Vcodec`, ION, M4U and BWC), and the test
drivers (`util_t`, `drv_t`, `core_t`, `pool_t`, `detile_t`); it runs the stock library
and the replacement on the same input under `qemu-arm` and fails on any
difference.  For the driver cases it compares
the register windows at every picture, a hash of every ION buffer the hardware
would have read, and the whole hardware program in order (every register access,
ioctl, cache flush and M4U port setting, `tests/trace_cmp.py`), not just the
return codes.

Set `VCODEC_REAL_STREAMS` to a colon-separated list of MP4 or Annex B streams to
run the driver cases over real video as well; `tests/mp4_to_annexb.py` demuxes the
MP4s, so nothing is committed as a test input.

The display order (`order-*`: the pictures the driver hands out through
`GetParam`, ended by the NULL ring buffer) is compared with the stock driver's on
every stream.  With `ffmpeg` (with libx264) on the PATH, or `VCODEC_REF_DIR`
pointing at the output of `tests/make_ref.py make`, the `pic-*` cases also check
the engine's pictures: the emulator writes a reference decode into the output
buffers in the hardware's block layout, and the engine's display-order output,
converted back to planar YUV, must equal the reference in all three planes.
