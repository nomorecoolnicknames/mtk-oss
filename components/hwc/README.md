# hwc

Open replacement for the closed 32-bit `hwcomposer.<platform>.so` (HWC 1.4)
of MediaTek MT6735/MT6737 phones on a 3.18 kernel:

- `hwc.c` implements one internal display over `/dev/mtk_disp_mgr`, overlay
  inputs for plain RGB layers, the GPU client target otherwise, release and
  retire fences, blank/unblank and vsync.
- `hwc_config.c` reads the phone's `/vendor/etc/mtkoss/hwc.conf` through
  `common/config`; a missing key keeps the platform default in
  `platform/mt6735-k3.18/hwc_defaults.h`.

`SPEC.md` has the interface, kernel evidence, deliberate differences and open
questions; `NOTES.md` is the state of the blob and what to do if a phone
misbehaves; `NOTES-stall.md` is the investigation of the frozen panel this
branch fixed (a retire fence the kernel never signalled because the composer
never named its display session).  Kernel ABI values and family defaults are in
`platform/mt6735-k3.18/hwc*.h`; per-phone values are documented in
`CONFIG.md` and the reference phone's overrides are in
`devices/ctyon-ct07/hwc/hwc.conf`.  The stock binary's ioctl words used by the
test are extracted at test time by `tools/hwc-extract-ioctls.py` from
`$MTKOSS_SYSROOT` (or `$MTKOSS_hwc_STOCK`); at build time the same script
generates them from the file named by `MTKOSS_hwc_STOCK` in `BoardConfig.mk`
into the module intermediates.  Nothing extracted is committed.

## Enable

Add `hwc` to the device's component list in `MTKOSS_COMPONENTS` (see
`mtk-oss.mk`):

    MTKOSS_COMPONENTS += hwc

`components/hwc/component.mk` then installs `hwcomposer.$(MTKOSS_PLATFORM)`
as `/system/lib/hw/hwcomposer.$(TARGET_BOARD_PLATFORM).so` and lists the stock
`lib/hw/hwcomposer.$(MTKOSS_PLATFORM).so` under `MTKOSS_hwc_REPLACES` so the
vendor makefile can leave the blob out.  The component requires no other
mtk-oss component (`MTKOSS_hwc_REQUIRES :=`).  Put the phone's values in
`$(MTKOSS_CONFIG)/hwc/hwc.conf` (only keys that differ from the platform
defaults; see `CONFIG.md`) and, in `BoardConfig.mk`, name the stock module for
the build-time ioctl table:

    MTKOSS_hwc_STOCK := $(LOCAL_PATH)/proprietary/system/lib/hw/hwcomposer.$(TARGET_BOARD_PLATFORM).so

`MTKOSS_KERNEL_VERSION := 3.18` is optional (3.18 is the default).  The module
is built 32-bit only because the display ioctl structures and command words
in `hwc_disp.h` are the 32-bit kernel ABI (their sizes are static-asserted);
it links only `liblog`, `libmtkoss_config` and the C runtime.  It does not link
the closed `libdpframework`, `libgralloc_extra`, `libm4u` or `libbwc` libraries
the stock blob depends on.

## Test

    export MTKOSS_TREE=/path/to/android11-tree
    export MTKOSS_OUT=/path/to/out        # if separate from $MTKOSS_TREE/out
    export MTKOSS_SYSROOT=/path/to/phone-root
    export MTKOSS_PLATFORM=mt6737t
    source tools/emu/env.sh
    components/hwc/tests/run.sh /tmp/hwc-test

The single command builds the replacement, a 32-bit kernel tap for
`/dev/mtk_disp_mgr`, `/dev/graphics/fb0`, `/dev/ion` and `/dev/sw_sync`, and
the test harness.  It compiles the configuration path to the test directory
(`-DMTKOSS_CONFIG_DIR=...`) and installs
`devices/${MTKOSS_DEVICE:-ctyon-ct07}/hwc/*.conf` there, then runs stock and
replacement under qemu-arm against the phone's own stock modules and gralloc.
It also builds a second copy with an empty configuration directory and runs
the basic scenario with no configuration file at all, checking that the
platform defaults are the reference phone's behaviour and that any documented
difference is the one in `CONFIG.md`.  The run checks composition, fence and
descriptor properties, the composer's fallback rules and the kernel audit, and
exits non-zero on any difference.  Logs stay under `<outdir>`.

## Known differences and unknowns

Deliberate differences are listed in `SPEC.md` section 11: no memory/MDP
path, the session is destroyed on close, acquire waits are bounded, vsync
timestamps are CLOCK_MONOTONIC, frames while the panel is off are not
programmed and hand out no fences, unmapped inputs are dropped, and the vsync
thread sleeps when disabled.

Known unknowns: nothing has run on a phone; the stock module blocks in
libbinder during `open()` under the harness so its overlay policy cannot be
measured; DPI is reported as 0 because the driver gives no panel size; the
colour order of `RGB_888`/`BGRA_8888` and the real panel refresh behaviour are
untested on hardware.
