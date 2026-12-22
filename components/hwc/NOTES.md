# State of the hwc replacement

What is open in this component, what is not, and what to do if a phone
misbehaves with it.  The evidence behind each claim is in `SPEC.md`; the
investigation of the frozen panel this branch fixed is in `NOTES-stall.md`.

**Nothing here has been run on a phone.**  The tests prove that the replacement
agrees with the stock module where the stock module can be measured under
emulation, and that every answer the emulated kernel gives matches the kernel
source of the reference phone.  They cannot prove that the panel shows the right
pixels.

## Per blob

| stock file | state | notes |
|---|---|---|
| `lib/hw/hwcomposer.<platform>.so` (CT07, k3.18) | **replaced** | HWC 1.4 module: one internal display over `/dev/mtk_disp_mgr`, overlay inputs for plain RGB layers, the GPU client target otherwise, release and retire fences, blank/unblank, vsync. Deliberate departures are `SPEC.md` section 11. Fixed on this branch: the composer now sends `DISP_IOCTL_SET_SESSION_MODE` at open, without which the kernel never releases the present fence and SurfaceFlinger stops presenting (`NOTES-stall.md`). |
| `lib64/hw/hwcomposer.mt6737m.so` + `lib/hw/...` (M5c, k4.9) | **not ported - proven broken on this kernel, target ships its own open module** | The stock blobs speak the 3.18 display ABI; the k4.9 kernel serves it only partially (2 of the 64-bit blob's 13 words match no case label and return -1; the present fence comes back with swapped members; the 32-bit blob's pixel path is unserved entirely). No differential test can pass for any ABI view the kernel serves. The LOS 14.1 and lineage-20 device trees build the open `forge_hwc.c` (native 4.9 ABI) under the same module name instead. Evidence and the runnable proof: `SPEC.md` section 14, `tests/m5c_abi_gap.py`. |

Not replaced and not needed by this component: the stock module's companions
(`libdpframework`, `libm4u`, `libbwc`, `libgralloc_extra`) stay closed; the
replacement links none of them.  `lib/hw/gralloc.<platform>.so` and the ion
paths belong to the `graphics` component.

## Build

```sh
MTKOSS_COMPONENTS += hwc            # in the device configuration
```

`components/hwc/component.mk` installs `hwcomposer.$(MTKOSS_PLATFORM)` as
`/system/lib/hw/hwcomposer.$(TARGET_BOARD_PLATFORM).so` and lists the stock
`lib/hw/hwcomposer.$(MTKOSS_PLATFORM).so` under `MTKOSS_hwc_REPLACES`, so the
device's makefile leaves the blob out.  The module needs `liblog` and
`libmtkoss_config` only.  Per-phone values come from
`/vendor/etc/mtkoss/hwc.conf`; keys and defaults are in `CONFIG.md`, and the
build needs the stock module's path in `BoardConfig.mk` for the ioctl table
(`MTKOSS_hwc_STOCK`, see `README.md`).

## Tests

```sh
export MTKOSS_TREE=/path/to/android-11-tree MTKOSS_OUT=/path/to/tree/out \
       MTKOSS_SYSROOT=/path/to/phone-root MTKOSS_PLATFORM=mt6737t \
       MTKOSS_KERNEL_SRC=/path/to/phone-kernel
source tools/emu/env.sh
components/hwc/tests/run.sh /tmp/hwc-test
```

The suite needs no phone and no network.  It builds the replacement, a 32-bit
tap for `/dev/mtk_disp_mgr`, `/dev/graphics/fb0`, `/dev/ion` and `/dev/sw_sync`,
the harness and the world probe; runs the stock module and the replacement
through the differential scenarios; checks the replacement's properties; audits
the emulated kernel against the kernel source; and compares the platform
defaults with the reference phone.  Logs stay under `<outdir>`.

The scenario that covers the stall is `stall`: it drives SurfaceFlinger's frame
loop (one frame per vsync; no frame composed while the previous retire fence has
not signalled) with the panel powered off and on in the middle, and
`findings.py` check 10 requires every frame of it to be presented.  Removing the
`DISP_IOCTL_SET_SESSION_MODE` call from `hwc.c` makes that run present one frame
and skip seven - the phone's symptom.

## Risks on the first boot

- The panel is fed by mtkfb's SPI pusher, not by the DSI output the OVL is
  programmed for; whether the pusher's continuous capture attaches depends on
  the path staying in direct-link mode (`primary_display.c:8273-8278`).  With
  this composer holding the only display session it does.  If another client
  ever holds a second session the kernel turns the session mode into decouple
  (`mtk_disp_mgr.c:1889-1895`), and the pusher falls back to one capture per
  trigger - the stock module's own behaviour, not a freeze.  **guess**: not
  measured.
- Frames while the panel is off are not programmed and hand out no fences
  (`SPEC.md` section 11, difference 5).  If a display came back from blank
  without an unblank, it would stay on its last frame; the composer never sends
  `FBIOBLANK` for anything but a power-mode change.
- Composition is all-overlay or all-GPU, never mixed (`SPEC.md` section 4).  A
  frame that is all overlay leaves SurfaceFlinger no client target, so a
  driver-side bug in one planeless overlay input would show up as a missing
  layer rather than as a slow frame.
- The acquire wait is bounded at 300 ms (`acquire_timeout_ms`); a producer that
  is slower than that loses the frame (`SPEC.md` difference 3).
- If `DISP_IOCTL_SET_SESSION_MODE` ever fails, logcat gets
  `DISP_IOCTL_SET_SESSION_MODE failed: ... the display will stop after the first
  frame` from the `hwc` tag and the panel freezes on one frame.  That is the
  symptom this branch fixed; check that first before looking anywhere else.
- Nothing writes identity data, dials, or touches audio or the modem: the
  composer only opens `/dev/mtk_disp_mgr`, `/dev/graphics/fb0` and the fences it
  is handed.

## Going back to the blob

Remove `hwc` from `MTKOSS_COMPONENTS` (and from `MTKOSS_BUILD_COMPONENTS`) and
drop the stock module from `MTKOSS_hwc_REPLACES`; the vendor makefile then
installs `proprietary/system/lib/hw/hwcomposer.$(TARGET_BOARD_PLATFORM).so`
again.  On a running phone the swap is the file itself: the composer process
(`/vendor/bin/hw/android.hardware.graphics.composer@2.1-service`) loads the
module when SurfaceFlinger asks for it, so both have to be restarted for the
change to take effect - a framework restart or a reboot.  The two modules are
drop-in: same HAL name, same API version, same device node, same session.
