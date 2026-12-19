# mtk-oss

Phones rarely die because the hardware wears out. They die because the software stops being
updated, and on MediaTek phones that software is a pile of closed vendor binaries built for one old
Android version. Once nobody can rebuild them, the phone is stuck.

This project rewrites those binaries as open source, so the phones can keep running current Android
for as long as the hardware works.

It started on a Ctyon CT07 keypad phone (MT6737T) moving from LineageOS 16 to 18.1, and targets the
MT6735/MT6737 family with MediaTek's 3.18 kernel.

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

| Component | Replaces | Status |
|---|---|---|
| nvram | libnvram and friends, nvram_daemon, nvram_agent_binder | tested in emulation |
| ccci | modem control: ccci_fsd, ccci_mdinit, md_ctrl, muxreport, gsm0710muxd, libccci_util | tested in emulation |
| ril | mtk-ril.so: 92 of 143 requests; 27 more are CDMA-only or have no stock handler | work in progress |
| audio | audio.primary HAL, including the voice call path | tested in emulation |
| graphics | gralloc, memtrack, libion_mtk, libgralloc_extra, libui_ext, libged, libgpu_aux | tested in emulation |
| hwc | hwcomposer (HWC 1.4) | tested in emulation |
| connectivity | wmt_loader, 6620_launcher, libbt-vendor | tested in emulation |
| gps | the GPS HAL (the position engine mnld/libmnl stays stock) | tested in emulation |
| fm | libfmcust, libfmjni | tested in emulation |
| media | libm4u, libbwc | tested in emulation |
| camera | sensor control and the ISP device of the camera path; the ISP register programs and tuning tables stay closed | first step: tested in emulation, stock-side comparison does not run on this host (its NOTES.md) |
| lights, sensors | the two HALs | tested in emulation |
| fgauge, thermal | daemons that have nothing to do on this kernel; they are dropped or replaced by a no-op | tested in emulation |
| stubs | libaed, libmrdump, libperfservicenative: libraries other blobs import, as stubs | tested in emulation |

"Tested in emulation" means identical to the stock binary in every test, but not yet run on a real
phone. All components together build in a LineageOS 18.1 tree. This table will say which phones each
part has been confirmed on.

Still closed: the Mali GPU driver, camera image processing (see `components/camera/NOTES.md` for what
is open and what is not), the GPS position engine and the hardware video codecs. Work on them is going on elsewhere (Panfrost for the Mali-T720, the codec
driver layer) and will land here when it is tested.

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
