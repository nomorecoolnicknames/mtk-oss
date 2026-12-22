# mtk-oss

Phones rarely die because the hardware wears out. They die because the software stops being
updated, and on MediaTek phones that software is a pile of closed vendor binaries built for one old
Android version. Once nobody can rebuild them, the phone is stuck.

This project rewrites those binaries as open source, so the phones can keep running current Android
for as long as the hardware works.

It started on a Ctyon CT07 keypad phone (MT6737T) moving from LineageOS 16 to 18.1. The code is
organised by SoC family and kernel line, not by phone:

| Platform | Test phone | State |
|---|---|---|
| MT6735/MT6737, kernel 3.18 | Ctyon CT07 | all components in the table below |
| MT6735/MT6737, kernel 4.9 | Meizu M5c | sensors, nvram, ccci, connectivity, gps, gnss, graphics, media, audio, fm, fgauge and stubs match the phone's 32-bit stock files in emulation; the rest is not ported (`platform/mt6735-k4.9/README.md`) |
| MT6757, kernel 4.4 | Meizu Pro 7s | lights and media match the phone's stock files in emulation, graphics except gralloc; the rest is not ported (`platform/mt6757-k4.4/README.md`) |

## How a replacement is made

1. Write down what the stock binary does, with evidence: which device nodes and ioctls it uses, what
   it writes, in what order, what it returns on errors. Each claim points to an address in the
   binary or a line in the kernel source.
2. Write new code from that description. Nothing is copied or decompiled.
3. Run the stock binary and the new code side by side under qemu, against the same emulated kernel,
   and compare everything they do. Any difference fails the test.
4. Check the emulated kernel itself against the real kernel source, because two programs can agree
   with each other in a fake world and both be wrong on a phone.

No vendor binaries or firmware are in this repository. Data that only exists inside a vendor binary,
like NVRAM defaults, is extracted from your own phone's files at build time.

## What is here

The state of each component on the first platform (MT6735/MT6737, kernel 3.18):

| Component | Replaces | Status |
|---|---|---|
| vdec | the hardware H.264 decoder: libvcodecdrv (H.264 part), libvcodec_utility, the Codec2 component | **works on the phone**: every frame of baseline and main (CABAC, B-frames) test clips is bit-exact with the software decoder in all three planes, about 1.5x faster |
| venc | the hardware H.264 encoder: the encoder half of libvcodecdrv, libMtkOmxVenc, as Codec2 component c2.mtkoss.avc.encoder; the engine runs a 16 KiB image that the driver reads at run time from the phone's own libvcodecdrv.so and checks by SHA-256 | tested in emulation: every ioctl, register write and engine buffer identical to the stock driver in 53 cases; the bitstream itself needs a phone run (tools/ct07_venctest) |
| gnss | the GPS daemon mnld and its position engine libmnl | **runs the chip on the phone**: engine download, start-up and 1 Hz frames as libmnl sends them, satellites reported every second; a position fix still needs an outdoor run |
| gps | the GPS HAL | tested in emulation |
| nvram | libnvram and friends, nvram_daemon, nvram_agent_binder, libhwm (sensor calibration) | tested in emulation |
| ccci | modem control: ccci_fsd, ccci_mdinit, md_ctrl, muxreport, gsm0710muxd, libccci_util | tested in emulation |
| ril | mtk-ril.so: 92 of 143 requests; 27 more are CDMA-only or have no stock handler | work in progress |
| audio | audio.primary HAL, including the voice call path | tested in emulation |
| graphics | gralloc, memtrack, libion_mtk, libgralloc_extra, libui_ext, libged, libgpu_aux | tested in emulation |
| hwc | hwcomposer (HWC 1.4) | tested in emulation |
| connectivity | wmt_loader, 6620_launcher, libbt-vendor | tested in emulation |
| fm | libfmcust, libfmjni | tested in emulation |
| media | libm4u, libbwc | tested in emulation |
| camera | sensor control and the ISP device of the camera path, the pass-1 preview pipe, an open 3A (gray-world AWB, mean-luma AE driving the sensor's shutter/gain ioctls) and an open legacy HAL1 module (built, tested in emulation, not installed yet: its DMA buffer source is still test-only); the ISP register programs and tuning tables stay closed | tested in emulation, stock-side comparison does not run on this host (its NOTES.md) |
| jpeg | the hardware JPEG encoder over /proc/mtk_jpeg with a stock-compatible C interface, plus a software codec through the platform libjpeg; the decoder direction and libmtkjpeg.so's extended ABI stay closed | differential test against the stock libJpgEncPipe.so runs and passes in emulation |
| lights, sensors | the two HALs | tested in emulation |
| fgauge, thermal | daemons that have nothing to do on this kernel; they are dropped or replaced by a no-op | tested in emulation |
| stubs | libaed, libmrdump, libperfservicenative: libraries other blobs import, as stubs | tested in emulation |
| adsp | 13 audio processing libraries of the stock HAL (resamplers, BesSound, compensation filter, limiter, shifter, speech enhancement for recording/VoIP, Bluetooth SCO codecs): the open audio HAL needs none of them, so they are left out | loader graph checked against the stock and the open image |
| misc | leftover daemons and libraries: unreferenced ones (RPC RIL, FM radio service, WAPI, factory and flashing tools, resize_ext4) are left out with proof; AGPS and a few others can go when their users go (components/misc/NOTES.md) | reference scan checked against the stock and the open image |
| mmclean | verdicts for the multimedia leftovers: the OMX stack and what only it loads can be deleted (proof in tests/), libmatv_cust as an open stub; the camera-bound JPEG/PQ/dpframework libraries stay closed | loader graph checked against the stock tree; the stub load-tested differentially under qemu-arm |

"Tested in emulation" means identical to the stock binary in every test, but not yet confirmed on a
real phone. "Works on the phone" means it ran on a Ctyon CT07 with the stock part removed. All
components together build in a LineageOS 18.1 tree.

Two parts read data that only exists inside a vendor library at run time, from the phone's own
copy, and check it by SHA-256 before use: gnss takes the engine image of the chip (45 or 60 KiB) and two small tables
from libmnl.so, venc the 16 KiB encoder image from libvcodecdrv.so. Nothing of it is in this repository.

Still closed: the Mali GPU userspace driver (Panfrost for the Mali-T720 is being worked on
elsewhere and will land here when it is tested) and camera image processing (see
`components/camera/NOTES.md` for what is open and what is not).

## Using it

Clone into `hardware/mtk-oss` of an Android 11 tree and list the components in the device tree:

    # device.mk
    MTKOSS_PLATFORM   := mt6737t
    MTKOSS_COMPONENTS := lights sensors nvram
    MTKOSS_DEVICE     := ctyon-ct07
    include hardware/mtk-oss/mtk-oss.mk

    # BoardConfig.mk
    MTKOSS_BUILD_COMPONENTS := lights sensors nvram
    MTKOSS_SYSROOT := device/<vendor>/<phone>/mtkoss-sysroot

Components that are not listed stay stock, so a port can switch them over one at a time.
`docs/ARCHITECTURE.md` explains the variables, `docs/TESTING.md` how to run the tests, and each
component's README and CONFIG.md what it needs from the phone.

## Layout

- `components/` the replacements, each with its description (SPEC.md) and tests
- `platform/` kernel interfaces per SoC and kernel version
- `devices/` per-phone settings: mixer paths, timings, values read from the phone
- `tools/` the emulation test environment and the data extractors
- `docs/` how it fits together and how to add a phone

Apache License 2.0.
