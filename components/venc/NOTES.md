# venc NOTES

State of the stream, what is proven, what is only read, what is unknown.
`SPEC.md` has the evidence, `AUDIT.md` the kernel citations; this file is
the state and the verdicts. No phone was attached; nothing here claims to
work on the device.

## State (round 2)

Round 1 concluded "no open encoder can be written". Round 2 disproved that
with the pattern this project already uses for the GNSS engine image
(`components/gnss`): the closed part is a **16448-byte RCPU firmware image**
that exists only inside the phone's stock `libvcodecdrv.so`; the open driver
reads it **at run time from the phone's own copy** of that file, at the
offset and SHA-256 pinned in `devices/ctyon-ct07/venc/venc.conf`, and
refuses to start if the hash differs. The bytes are never committed
anywhere.

What exists now:

* **Open driver** `src/` (`venc_drv.c`, `venc_reg.c`, `venc_ion.c`,
  `venc_rcpu.c`, `venc_header.c`, `sha256.c`): power/lock/ISR ioctls, ION
  work buffers, the nine M4U ports, the RCPU image load, the init and
  per-frame register program (SPEC.md 4a), the driver-side rate-control
  loop around register 0x98 (SPEC.md 4c/8.2), SPS/PPS and slice output as
  the stock driver produces them (SPEC.md 9). Cache maintenance is by
  handle (`ION_CACHE_FLUSH_BY_RANGE` / `ION_CACHE_INVALID_BY_RANGE`); the
  `_USE_VA` variants are deliberately not used — they crashed the phone
  kernel in the decoder stream.
* **Codec2 component** `c2.mtkoss.avc.encoder` (`src/c2/`), Android 11
  `SimpleC2Component` style, carried by the same
  `android.hardware.media.c2@1.1-service.mtkoss` service as
  `c2.mtkoss.avc.decoder` (see "Shared service" below), with a
  `media_codecs` fragment (`configs/media_codecs_mtkoss.xml`). Input
  YUV420 flexible / NV12; the component grid is the driver's proven grid
  (SPEC.md 10).
* **Differential test** `tests/run.sh`: 53 cases, all identical between
  the stock libraries and the open driver — every ioctl with its argument
  fields, every register read/write in program order, the M4U port array,
  the harness's semantic output, and a hash of every engine-readable buffer
  at each WAITISR (which proves the loaded RCPU image is byte-identical to
  the stock driver's embedded copy). The one whitelisted difference is the
  cache-op strategy (stock `FLUSH_ALL` vs open by-handle range ops,
  SPEC.md 11.1); `AUDIT.md` section 4 states exactly what is and is not
  proven.
* **Phone test tool** `tools/ct07_venctest.cpp` (below).

Proven: the driver's action sequence is identical to the stock driver's
under the emulated kernel, on every parameter point of the SPEC grid.
Only read (disassembly, not executed): the RCPU image's internals, the
engine's reaction to the register program. Unknown: everything about real
hardware behaviour — see "Risks" and `AUDIT.md` section 2.

## Verdicts

| blob | verdict | evidence |
|---|---|---|
| encoder half of `libvcodecdrv.so` (H.264 HW path) | **replaced** | open driver `components/venc/src` + `c2.mtkoss.avc.encoder`; differential test 53/53 identical (`tests/run.sh`). The RCPU image itself stays closed bytes, loaded at run time from the phone's own file with a SHA-256 pin (`devices/ctyon-ct07/venc/venc.conf`, SPEC.md 4b) — the `components/gnss` pattern. Bitstream production is untested (no phone; see below) |
| `libMtkOmxVenc.so` | **partly** | the OMX IL wrapper. Its AVC role can move to `c2.mtkoss.avc.encoder` today (device-tree change: drop the `OMX.MTK.VIDEO.ENCODER.AVC` entry from the shipped media_codecs XML); its MPEG-4/H.263 roles still need the blob — no open MP4/H.263 encoder exists in this project |
| encoder half of `libvcodec_utility.so` | **replaced for the venc path** | the open driver is self-contained (own ION/M4U/power/lock code, `src/venc_ion.c`, `src/venc_drv.c`); it does not link `libvcodec_utility.so`. The file stays on the device for the stock camera/OMX path |
| `libh264enc_sb.ca7.so`, `libh264enc_sa.ca7.so` | **replaced by AOSP** | pure software encoders (SPEC.md 1); AOSP Android 11 ships `OMX.google.h264.encoder` and `c2.android.avc.encoder` (`frameworks/av/media/codec2/components/avc/C2SoftAvcEnc.cpp:42`) |
| `libmp4enc_sa.ca7.so` | **replaced by AOSP** | pure software MPEG-4 encoder; AOSP ships `OMX.google.mpeg4.encoder` / `c2.android.mpeg4.encoder` |
| `libmp4enc_xa.ca7.so` | **still closed if ever selected; replaced by AOSP otherwise** | the only encoder library that imports hardware access — the hybrid MP4-VENC path at 0x15009000; which of xa/sa `GetEncoderAPI` selects on this chip is unknown (SPEC.md 7) |
| `libvp8enc_sa.ca7.so` | **delete** | pure software VP8 encoder; no VP8 encoder role is declared in any media_codecs XML this device ships, so nothing instantiates it (round-1 check, SPEC.md 1) |
| `libhevce_sb.ca7.android.so` | **delete** | pure software HEVC encoder; no HEVC encoder role is declared anywhere in the shipped XMLs (round-1 check) |

The "replaced by AOSP" and "delete" verdicts are device-tree changes, not
code this component installs; `component.mk` therefore has an empty
`MTKOSS_venc_REPLACES`. The stock `libvcodecdrv.so` must **stay on the
device**: the open driver reads the RCPU image out of it at run time, and
the stock camera path still uses it.

## Shared service (read before building)

When `venc` is listed in `MTKOSS_COMPONENTS`, `components/venc/Android.mk`
defines `android.hardware.media.c2@1.1-service.mtkoss` itself, linking the
decoder's C2 sources from `components/vdec` plus both driver static
libraries, and `components/vdec/Android.mk` leaves its own service and
config modules out (`VDEC_VENC_BUILT` guard) — one store instance, one
service. `MTKOSS_venc_REQUIRES := vdec` makes mtk-oss.mk error out if a
device lists venc without vdec. A device that wants only the decoder keeps
listing just `vdec`; nothing changes for it.

## How to build

In the device's mk (pattern from `mtk-oss.mk`):

    MTKOSS_COMPONENTS := vdec venc      # venc requires vdec
    # optional: MTKOSS_BUILD_COMPONENTS := vdec venc   # limit defined modules

`ct07_venctest` is **not** in `MTKOSS_venc_PACKAGES`: it is a manual-install
module (`components/venc/Android.mk`, 32-bit executable to `/system/bin`)
for the owner's on-phone testing. `src/c2/service.cpp` could not be
compile-checked in this environment (it needs hidl-gen headers) — the same
documented exception as `components/vdec`; every other C2 source compiles
warning-free with the tree's clang.

## How to run the tests

From the repository root:

    export MTKOSS_TREE=<Android 11 source tree>
    export MTKOSS_SYSROOT=<root containing the phone's system/>
    export MTKOSS_PLATFORM=mt6737t
    export MTKOSS_KERNEL_SRC=<kernel source>
    export MTKOSS_OUT=<directory with the bionic crt objects>
    source tools/emu/env.sh
    components/venc/tests/run.sh /tmp/venc-test

`MTKOSS_OUT` must contain the four bionic crt objects (from an Android 11 build's out/ directory). Last full run:
**53/53 cases identical** — 43 harness cases, the nv12-refused negative
case, and 9 `core_*` wrapper cases. The test exits non-zero on any
difference outside the documented cache-op whitelist.

## The emulator cannot run the RCPU — the bitstream is only produced on the phone

The emulated kernel answers the produced-size register (0x98) from a script
(`EMU_VENC_BYTE_COUNT` / `EMU_VENC_BYTE_SEQ`); no engine code executes in
either the stock or the open run. The differential test therefore proves
the driver's **action sequence** is identical, not that the hardware
encodes correctly — `AUDIT.md` section 4 says the same.

`tools/ct07_venctest` is the on-phone check:

    ct07_venctest [-w W] [-h H] [-f FPS] [-b BPS] [-i INTRA] [-p PROFILE]
                  [-n FRAMES] [-c CONF] [-y] out.h264

It encodes N synthetic frames (deterministic moving-box pattern) through
the same `MtkossVenCore` wrapper the C2 component uses and writes an
`.h264` file; `-y` also writes the input as `out.yuv`. Owner flow:

1. run `ct07_venctest -n 30 out.h264` on the phone with the open driver;
2. decode `out.h264` with a software decoder (e.g. the AOSP
   `c2.android.avc.decoder` or ffmpeg) and compare against `out.yuv`;
3. run the same command with the stock encoder selected (or compare
   against a stock-encoded clip of the same input) and compare size/
   keyframe placement/quality.

## Risks on the first boot

* **Bitstream production is untested.** If the register program or the
  loaded image is wrong for real hardware, encoding fails or produces
  garbage on the phone only. `ct07_venctest` is the checkpoint; keep the
  stock encoder installed until it passes.
* **Bitstream buffer overflow behaviour is unknown.** The wrapper sizes the
  bitstream buffer at max(w\*h, 256 KiB) (SPEC.md 8.4); what the engine
  does when a frame exceeds it was never probed. A very high bitrate at a
  large frame size is the risk case.
* **Rate control on the phone depends on real produced sizes.** The
  driver-side RC loop was validated against scripted byte counts
  (`rc_*` cases); if the stock OMX path actually passed kbps rather than
  bps anywhere, the on-phone RC targets would differ — compare
  `ct07_venctest` output against the stock encoder before trusting it.
* **The C2 component shell is untested in emulation** (needs a phone/A11
  build): the store, the config XMLs and the gralloc stride copy have only
  been compile-checked and logic-reviewed against the A11 framework
  sources, not run.
* The phone's real `/proc/chip/hw_code` and dev_info entries 20/47 are
  unknown; the driver refuses to start if `chip.expect` does not match,
  which is the safe failure mode.
* Cache maintenance is by handle only; do not "simplify" it to the
  `_USE_VA` variants — they crashed the phone kernel in the decoder stream.

## How to go back to the blobs

Nothing was removed: the stock files are untouched in the system trees.
To revert, drop `venc` from `MTKOSS_COMPONENTS` (the vdec guard restores
vdec's own service modules) and restore the stock
`OMX.MTK.VIDEO.ENCODER.AVC` entry in the device's media_codecs XML if it
was removed. The open driver never writes to the stock file it reads the
RCPU image from.

## Known issue in a peer component (not fixed here)

`components/vdec/include/vcodec_abi.h:64-76` and
`components/vdec/tests/emu.c:442` carry the same `VAL_DRIVER_TYPE_T`
off-by-one this component had (VP8_ENC=24 omitted, shifting
VC1_ADV_DEC..HEVC_DEC down by one against
`val_types_public.h:122-157`). Only types 0/5/6 are exercised there, so no
vdec test result is affected. Fixed in venc in commit 3dc888a; the vdec
copies are another stream's files and were left for that stream.

## Unknowns that would settle open questions

* The phone's real `/proc/chip/hw_code`, dev_info entries 20/47.
* What the engine does with each register word beyond the traced program
  (only one chip name, DENALI_1=14, was traced).
* Bitstream buffer overflow behaviour; emulation-prevention byte insertion
  inside the SPS at extreme parameters (none seen up to 1600x480, SPEC.md 9).
* Which of `libmp4enc_xa`/`_sa` and `libh264enc_sb`/`_sa` the wrapper
  selects, on what condition.
