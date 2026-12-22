# hwcomposer.<platform>.so specification

Replaces the stock 32-bit `hwcomposer.<platform>.so` (HWC 1.4) of MediaTek
MT6735/MT6737 phones on a 3.18 kernel.  On the mt6735-k4.9 device (Meizu
M5c) the stock composer cannot be differentially tested against any
replacement - section 14 proves why and records what the target ships
instead.  Every claim below comes from the stock
binary's disassembly and symbol table, the kernel source of the reference
phone, or the AOSP headers and callers named in the text.  Kernel ABI values and
the MT6735 family defaults are in `platform/mt6735-k3.18/hwc*.h`; values that
can differ between phones (the gralloc handle layout and tuning values, plus
the panel and chip values the test world models) are read at run time from
`/vendor/etc/mtkoss/hwc.conf` through `common/config`.  Every key is
documented in `CONFIG.md`; the reference phone's overrides are in
`devices/ctyon-ct07/hwc/hwc.conf`.

Statements are marked **read** when a disassembly address, symbol or kernel
line proves them, **guess** when inferred, and **unknown** when this work could
not establish them.

## 1. Exported interface

`HAL_MODULE_INFO_SYM` is an `hwc_module_t` with `id = "hwcomposer"`,
`module_api_version = HWC_MODULE_API_VERSION_0_1` (0x0001),
`hal_api_version = HARDWARE_MAKE_API_VERSION(1, 0)`, name
`"MediaTek Hardware Composer HAL"`, author `"MediaTek Inc."` and
`methods->open` returning a `hwc_composer_device_1_t` whose
`common.version = HWC_DEVICE_API_VERSION_1_4` (**read**, blob 0x135bc and
0x135ec; `hardware/libhardware/include/hardware/hwcomposer_defs.h:39`).

The device slots implemented are `close`, `prepare`, `set`, `eventControl`,
`setPowerMode` (the union slot shared with `blank`), `query`,
`registerProcs`, `dump`, `getDisplayConfigs`, `getDisplayAttributes`,
`getActiveConfig` and `setActiveConfig`.  `setCursorPositionAsync` is NULL.
`blank()` and `setPowerMode()` share one slot in `hwcomposer_device_1_t`
(`hwcomposer.h`), so only `setPowerMode` is stored: a 1.4 caller uses it from
minor version 4 on, and its mode numbers disagree with `blank()`'s
"nonzero = off" convention for every value except zero.

`open` allocates the composer state, opens `/dev/mtk_disp_mgr`, creates the
primary direct-link session (`type = DISP_SESSION_PRIMARY (1)`, `device_id = 0`,
`mode = DISP_SESSION_DIRECT_LINK_MODE (1)`, `user = SESSION_USER_HWC (0)`), tells
the driver that this session owns the primary path with
`DISP_IOCTL_SET_SESSION_MODE`, and reads `DISP_IOCTL_GET_SESSION_INFO`.  A failed
open destroys the session and closes the descriptor; a failed *session-mode*
call is logged and open continues, as in the stock module, because a phone with
no composer cannot show anything at all while a wrong answer to that call still
boots and says why in the log.  The call is not optional - section 3.1 - and the
stock module makes it from its first `prepare` (**read**, blob
0x159c8-0x159e2).  Host-endian ABI types and ioctl numbers are in
`hwc_disp.h`; their 32-bit sizes are checked by static assertions because the
ioctl words encode them.

## 2. Device nodes, files and properties

| path | use | kernel evidence |
|---|---|---|
| `/dev/mtk_disp_mgr` | display session ioctls | `disp_session.h:4`, `mtk_disp_mgr.c:2260-2263` |
| `/dev/graphics/fb0` | `FBIOBLANK` for power mode | `fbmem.c:1645-1646`, `:1887` |
| `/proc/chip/hw_code` | chip code read at start-up | `mt_chip_common.c:60-61`, `:73-78`, `:120-133` |
| `/dev/ion` | buffer descriptors in the gralloc handles | `drivers/staging/android/uapi/ion.h:70` |
| `/dev/sw_sync`, `/dev/binder`, `/dev/mtk_cmdq` | sync fences and libraries the stock dependency graph opens | `sw_sync.c:248-250`, `binder.c:5845`, `cmdq_def.h:6`, `cmdq_driver.c:927-928` |

The stock module also reads properties `debug.hwc.*`, `ro.sf.lcd_density`,
`ro.sf.hwrotation`, `ro.sf.triplebuf.disable`, `ro.sf.hwvsync.disable`,
`debug.sf.sw_vsync_fps`, `ro.build.characteristics` (**read**, property_get
sites).  None is defined on the reference phone except
`ro.sf.lcd_density=120`; the replacement does not depend on any of them and
reports geometry and DPI from the driver's session info.

## 3. Display session ABI and life cycle

The structures and ioctl numbers are those of
`drivers/misc/mediatek/video/include/disp_session.h`.  On 32-bit ARM the sizes
are 36 (`disp_session_config`), 36 (`disp_buffer_info`), 1068
(`disp_session_input_config` with eight 132-byte `disp_input_config` records),
56 (`disp_session_output_config`), 72 (`disp_session_info`), 24
(`disp_session_vsync_config`), 12 (`disp_present_fence`) and 24
(`disp_caps_info`), giving the command words in `hwc_disp.h` (**read**,
`disp_session.h:162-390`; the 32-bit compat path rebuilds the same records at
`mtk_disp_mgr.c:2105-2228`).

The session id is `MAKE_DISP_SESSION(type, dev) = (type << 16) | dev`
(`disp_session.h:14`); the driver computes it in `disp_create_session`
(`mtk_disp_mgr.c:227-291`).

### 3.1 `SET_SESSION_MODE` is what makes the present fence signal

`DISP_IOCTL_GET_PRESENT_FENCE` creates a fence on the session's present timeline
(`_ioctl_prepare_present_fence`, `mtk_disp_mgr.c:597-655`).  Nothing signals it
directly: a kernel thread advances that timeline at the panel's vertical sync,
and it returns early while `pgc->session_id` is still zero - "if session not
created, do not release present fence" (`primary_display.c:4799-4805`), then
`timeline_inc()` to the index the trigger carried (`:4816-4822`).  The field is
written only at the exit of `primary_display_switch_mode()`
(`primary_display.c:7188`, `:7268`), which `set_session_mode()` reaches from
`DISP_IOCTL_SET_SESSION_MODE` alone (`mtk_disp_mgr.c:1916-1939`); creating a
session (`:380-446`) and triggering do not touch it.

A composer that never sends that ioctl hands SurfaceFlinger a retire fence that
never signals; SurfaceFlinger treats the previous frame as pending
(`SurfaceFlinger.cpp:1826-1836`), skips every later frame with backpressure on
(`:1954-1959`) and the panel freezes on its last image.  That is the stall this
branch fixes; `NOTES-stall.md` has the traces and the whole chain.

The mode requested is the one the path is already in
(`primary_display.c:5152-5155`), so the switch is a no-op and only the session
id is assigned.  The kernel resolves the request through
`select_session_mode()` (`mtk_disp_mgr.c:1856-1914`), which keeps direct link
while this is the only session; with a second session it forces
`DISP_SESSION_DECOUPLE_MODE` (`:1889-1895`, `OVL_TIME_SHARING` is defined for
mt6753/mt6735, `videox/mt6735/disp_drv_platform.h:62`).  The composer cannot
read the resulting mode back (`GET_SESSION_MODE` is not implemented,
`:2032-2100`), and it never repeats the request: the field survives suspend and
resume (nothing else assigns it), and a composer restart opens a session again
and sends it again.  `GET_SESSION_INFO` on a primary session calls
`primary_display_get_info` (`mtk_disp_mgr.c:1692-1727`); the driver memsets the
caller's struct first (`primary_display.c:7402`) and writes only its own
fields.  For the reference panel the answers are: `displayWidth/Height` from
the panel parameters (`primary_display.c:7465-7466`), `displayType =
DISP_IF_TYPE_DSI0`, `displayMode = DISP_IF_MODE_VIDEO`,
`isHwVsyncAvailable = 1` (`primary_display.c:7443-7457`), `displayFormat =
DISP_IF_FORMAT_RGB888` (`:7463`), `vsyncFPS` from `pgc->lcm_fps` (`:7472`),
which the framebuffer driver sets to 6000 hundredths of a hertz
(`mtkfb.c:675`, `:2497-2499`; `:2033` divides by it as a frame rate);
`physicalWidth/Height` from `DISP_GetActiveWidth/Height` (0 when the panel
parameters never set a physical size; `primary_display.c:7468-7469`,
`:7949-7974`); `isConnected = 1` (`:7473`); `maxLayerNum` is 4 when the DAL
assert layer is off (`:7419-7422`, `disp_assert_layer.c:45`,
`ddp_ovl.h:12`).  `session_id`, `updateFPS` and `is_updateFPS_stable` stay 0.

`DISP_IOCTL_GET_DISPLAY_CAPS` reports direct-link output, single-pass, four
overlay inputs and `DISP_FEATURE_TIME_SHARING` (`mtk_disp_mgr.c:
1744-1786`, `disp_drv_platform.h:62,172,188,196-200`).  It leaves
`is_support_frame_cfg_ioctl` and `is_output_rotated` as the caller passed them.
The kernel does not implement `GET_SESSION_MODE`, `SET_SESSION_TYPE`,
`GET_SESSION_TYPE` or `SET_MAX_LAYER_NUM`: their switch cases are absent and
the default arm returns -1 (`mtk_disp_mgr.c:2027`, `:2032-2100`), i.e. EPERM.

Per frame the overlay path is:

1. `GET_PRESENT_FENCE` creates a fence on the present timeline and returns its
   index and fd (`mtk_disp_mgr.c:597-650`);
2. `PREPARE_INPUT_BUFFER` per input imports the ion fd and returns the layer's
   fence index and release fence (`mtk_disp_mgr.c:675-716`,
   `mtkfb_fence.c:1057-1120`); an index of 0 with `fence_fd = -1` means the
   driver could not map the buffer;
3. `SET_INPUT_BUFFER` carries the 1068-byte input configuration; the driver
   rejects a count of 0 or above `OVL_LAYER_NUM = 4` (`mtk_disp_mgr.c:
   1362-1366`) and per layer keeps `layer_enable` and the rectangle;
4. `TRIGGER_SESSION` merges and triggers; the present fence index is passed
   through and `-1` means no present fence (`mtk_disp_mgr.c:494-557`).

Inputs are sticky: the kernel keeps one overlay configuration per layer and
only rewrites the layers named in `SET_INPUT_BUFFER` (`mtk_disp_mgr.c:
1347-1418`).  A layer that was enabled and is not mentioned in a later frame
stays enabled with its previous buffer, so the replacement tracks
`slot[i].enabled` and sends `layer_enable = 0` entries for inputs that stop
being used.

When the panel is asleep (`FBIOBLANK` power-down), `primary_display_trigger`
jumps to its exit before programming the OVL (`primary_display.c:6204-6224`):
nothing is released and the trigger still returns 0.  The replacement
therefore sends no OVL ioctls and no fences for a frame while its power mode is
off.

The stock module also creates a second `DISP_SESSION_MEMORY` session with
`device_id = 2` at open time (**read**, blob open path; the driver supports it
through `OVL_TIME_SHARING`, `mtk_disp_mgr.c:275-279`).  That is the OVL to
memory path used for screenshots and MDP composition; the replacement does not
create it.

## 4. Composition policy

The replacement uses one rule, with no mixing of overlay and client target:

- if every non-target layer of the frame can go to an OVL input, all of them
  do, in z order, and the target is not programmed;
- otherwise every layer is `HWC_FRAMEBUFFER`, the client target is rendered
  and only that target is programmed in input 0.

A layer can use an OVL input only when: it has a handle; it is not
`HWC_BACKGROUND`; `HWC_SKIP_LAYER` is not set; `transform == 0`; its format is
one of the RGB formats in `hal_to_disp_format`; its stride is positive and its
ion fd valid; the source crop is non-negative, integral, non-empty and inside
the buffer; the crop size equals the display frame size (the OVL has no
scaler); and the display frame is non-empty and inside the panel.  The driver
clamps destination width/height to the source (`mtk_disp_mgr.c:920-925`) and
addresses source pixels as `(x + y * pitch) * Bpp` (`:1410-1415`), so scaling,
sub-pixel cropping or an out-of-buffer crop would silently display the wrong
pixels.  The format mapping matches the stock blob's `mapDispInFormat` (**read**,
blob 0x1a834): HAL RGBA_8888 -> `DISP_FORMAT_RGBA8888` (0x604), RGBX_8888 ->
0xb04, RGB_888 -> 0x203, RGB_565 -> 0x102, BGRA_8888 -> 0x704.

The stock blob's own overlay decision logic (`DevicePlatform::isUILayerValid`
and `isMMLayerValid`) is **read** in the disassembly, but under the differential
harness the stock module stops inside its own `open()` in libbinder, so its
actual composition policy on this panel is **unknown**.

## 5. Alpha and blending

The driver copies `alpha_enable`, `alpha`, `sur_aen`, `src_alpha` and
`dst_alpha` into the overlay registers (`mtk_disp_mgr.c:887-893`,
`ddp_ovl.c:618-622`), and clears `alpha_enable`/`sur_aen` itself for formats
without a channel alpha (`mtk_disp_mgr.c:895-909`).  The replacement programs:

| blending | planeAlpha | alpha_enable | sur_aen | alpha | src_alpha | dst_alpha |
|---|---|---|---|---|---|---|
| NONE (or target) | any | 0 | 0 | 255 | ONE | ONE |
| PREMULT | n | 1 | 1 | n | ONE | SRC_INVERT |
| COVERAGE | n | 1 | 1 | n | SRC | SRC_INVERT |

## 6. Fences, acquire waits and descriptors

The session ioctls carry no acquire fence in; `disp_buffer_info` carries
`ion_fd` in and `fence_fd` out (`disp_session.h:296-309`).  The composer:

- closes every acquire fence it is handed, whether or not that layer is
  consumed (`hwcomposer.h`: the HAL takes ownership);
- for consumed layers merges the acquire fences with `SYNC_IOC_MERGE` and waits
  on the merged fence with `SYNC_IOC_WAIT` bounded at 300 ms; a timeout returns
  `-ENODATA` and the frame is not displayed;
- treats the fence returned by `PREPARE_INPUT_BUFFER` as each layer's release
  fence and hands it out only after `TRIGGER_SESSION` succeeds;
- treats the fence from `GET_PRESENT_FENCE` as the display's retire fence, and
  relies on the kernel releasing it at the next vertical sync, which needs the
  session-mode call of section 3.1 - the trigger only records the index
  (`mtk_disp_mgr.c:527-531`, `primary_display.c:6194`);
- closes all fences and returns `releaseFenceFd = -1` and `retireFenceFd = -1`
  on any failed ioctl or refused frame;
- if `PREPARE_INPUT_BUFFER` returns index 0 / fence -1, drops that layer and
  does not program it (the driver would disable it anyway for having no MVA,
  `mtk_disp_mgr.c:1396-1408`); if every input was dropped the frame returns
  `-ENODATA`.

The kernel never receives an acquire fence on this path; what the stock blob
does with acquire fences is not visible in the harness (**unknown**).

## 7. Vsync

`WAIT_FOR_VSYNC` with the display awake sleeps until the panel's vsync and then
does `c->vsync_cnt++` and writes `c->vsync_ts = get_current_time_us()`
(`primary_display.c:5519-5558`).  `get_current_time_us()` is CLOCK_REALTIME
microseconds with the seconds masked to 12 bits (`primary_display.c:1586-1592`)
and is not usable as a SurfaceFlinger timestamp; `vsync_cnt` is the caller's
own value plus one, not an absolute count.  With the path asleep the ioctl
returns 0 immediately without changing either field (`primary_display.c:
5527-5531`).

The replacement runs a worker thread while `eventControl(VSYNC, 1)` is active
and the panel is not off.  It waits on a condition variable instead of polling
when vsync is disabled, calls `WAIT_FOR_VSYNC` in a loop, ignores a zero
`vsync_cnt` (asleep path), and invokes `procs->vsync(procs, HWC_DISPLAY_PRIMARY,
t)` with `t` read from `clock_gettime(CLOCK_MONOTONIC)` at wakeup.  No
invalidate or hotplug callback is sent: `hwc2on1adapter` rejects a hotplug for
the primary display and there is no external display.

The stock `VSyncThread::threadLoop` also loops on `WAIT_FOR_VSYNC` and passes
the driver timestamp through to its listener (**read**, blob 0x1c2e9, 0x14cec);
whether the stock thread honours `ro.sf.hwvsync.disable` is read in its code
but that property is not set on the reference phone.

## 8. Power mode and refresh period

`setPowerMode` opens `/dev/graphics/fb0` and issues `FBIOBLANK`: OFF sends
`FB_BLANK_POWERDOWN` (4), NORMAL/DOZE/DOZE_SUSPEND send `FB_BLANK_UNBLANK`
(0).  The kernel answers mode 0..4 and rejects higher modes with EINVAL
(`mtkfb.c:2024-2044`, `include/uapi/linux/fb.h:301-316`).  The session stays
open across blank/unblank.

`HWC_VSYNC_PERIOD` and `HWC_DISPLAY_VSYNC_PERIOD` are nanoseconds.
`disp_session_info.vsyncFPS` is hundredths of a hertz, so the period is
`100000000000 / vsyncFPS` (16666666 ns for 6000); the default when the driver
reports 0 is 16666666 ns.  DPI attributes are in thousandths of an inch:
`pixels * 25400 / physical_mm`, or 0 when the driver reports a physical size of
0.  `getDisplayConfigs` returns one config (id 0) for the primary display;
`getActiveConfig` returns 0 and `setActiveConfig` accepts only 0.

## 9. Layer capacity

The replacement asks both `GET_DISPLAY_CAPS.max_layer_num` and the per-session
`GET_SESSION_INFO.maxLayerNum` (and `const_layer_num`) and uses the smallest
positive answer capped at `OVL_LAYER_NUM = 4` (`hwc_disp.h`).  With the DAL
assert layer up the driver reports one layer less (`primary_display.c:
7405-7422`); the test knob `HWC_TAP_MAXLAYER=3` models that case and the
`maxlayer` scenario checks that four layers then go to the GPU.

## 10. Gralloc handle layout

The composer reads the phone's `buffer_handle_t` fields through offsets from
its run-time configuration, with the MT6735 family layout as the platform
defaults in `platform/mt6735-k3.18/hwc_defaults.h`: dma-buf fd at byte 12,
magic at 20, format at 24, byte stride at 40, allocation size at 52,
width/height at 56/60, pixel stride at 72 and vstride at 120 (**read**, stock
`gralloc.<platform>.so` allocation sweep; every field checked by the harness
against the stock allocator's output before it is handed to the composer).
The keys are `gralloc_*` in `CONFIG.md`; a phone whose gralloc differs can
override them in `hwc.conf`.  Reading the wrong offsets still lets every ioctl
succeed, so the test verifies the handle fields independently.

## 11. Deliberate differences

Each difference is intentional; the tests check the replacement's behaviour and
the spec records why it differs from the stock module where observable.

1. **No memory session or MDP path.**  The stock module creates a second
   `DISP_SESSION_MEMORY` session and links the closed `libdpframework` for
   YUV, scaled, rotated and screenshot paths.  The replacement creates only
   the primary direct-link session; layers the OVL cannot take stay on the GPU.
   Reason: avoid closed libraries and inputs this phone's composition does not
   need.
2. **Session destroyed on close.**  The replacement destroys the session it
   created and closes `/dev/mtk_disp_mgr` after the vsync thread has stopped.
   The stock module's `DESTROY_SESSION` site is only read in an overlay-session
   helper (**read**, blob 0x1b7e4), and no test reaches it.  Reason: leave no
   orphan session on a composer restart.
3. **Bounded acquire wait.**  The replacement merges acquire fences and waits
   up to 300 ms, then refuses the frame with `-ENODATA`; it always closes every
   acquire fence it receives.  Reason: a buffer that never signals must not
   block the composer or leak a descriptor; the trade-off is a dropped frame.
4. **Monotonic vsync timestamp.**  The replacement ignores the driver's wrapped
   realtime `vsync_ts` and passes CLOCK_MONOTONIC nanoseconds taken at wakeup.
   Reason: SurfaceFlinger requires a monotonic timestamp.
5. **No driver calls while the panel is off.**  Frames that arrive while the
   power mode is OFF get no release/retire fences and no OVL programming.
   Reason: the kernel would drop the trigger and never signal those fences,
   keeping buffers owned forever.
6. **Dropped unmapped inputs.**  A layer whose `PREPARE_INPUT_BUFFER` returns
   index 0 is not programmed; if no inputs remain the frame reports
   `-ENODATA`.  Reason: the kernel disables that layer for lack of an MVA, and
   programming it would make a missing layer look composed.
7. **Vsync thread sleeps while disabled.**  The thread blocks on a condition
   variable when vsync is off or the panel is off instead of polling a timer.
   Reason: no wakeup loop while the screen is idle.
8. **No hotplug or invalidate callbacks.**  The replacement registers no
   hotplug event for the primary display and never calls
   `procs->invalidate`.  Reason: `hwc2on1adapter` rejects hotplug for a
   non-external display and composition is driven by `prepare`/`set` with the
   buffers directly.

## 12. Unknowns and limits

- No part of this component has run on a phone.  The panel's SPI output path
  is below `/dev/mtk_disp_mgr`; whether frames show correctly on hardware is
  unmeasured.
- What the stock blob decides about overlays, how it handles acquire fences in
  the frame path, and which binder service it waits for in `open()` cannot be
  measured here: under the harness it stops inside libbinder
  (`Value::readFromParcel`) during `open()` and composes no frame.  The
  differential test therefore compares the module preamble and the static ioctl
  vocabulary, while the property and kernel-audit checks verify the
  replacement.
- Whether the OVL takes the `RGB_888` and `BGRA_8888` handles with the expected
  colour order on this panel is not established; the encoder maps them as the
  stock format table does, and the rest is untested.
- The real DPI is unknown because the driver reports physical size 0; the
  composer reports 0 rather than inventing a size.
- Secure-buffer handles (offset 128) and the TEE path are not used or tested.
- The fix of section 3.1 is proven against the kernel source and the emulated
  kernel, not on the phone: whether the panel then updates at the SPI pusher's
  rate in continuous capture (direct link) or one capture per trigger
  (decouple, if another client holds a second session) is **guess**; both paths
  are in `mtkfb.c` and both are driven by the trigger the composer already
  sends.
- `query(HWC_DISPLAY_TYPES_SUPPORTED)` answers primary only.  The stock
  module's answer could not be read reliably; primary-only keeps virtual
  displays off the HWC1 path, which is a performance choice, not a display
  failure.

## 13. Tests

`tests/run.sh <outdir>` is the single entry point.  It builds the replacement,
the tap emulator, the harness and the world probe, then:

1. compiles the configuration path to the test directory
   (`-DMTKOSS_CONFIG_DIR=...`) and installs
   `devices/${MTKOSS_DEVICE:-ctyon-ct07}/hwc/*.conf` there, then runs the
   replacement through the scenario list and the stock module through the
   differential scenarios with the stock gralloc allocator supplying real
   handles checked against the configured layout (`HWC_GRALLOC`, `HWC_TAP_*`);
2. `compare.py` compares the module preamble both sides produce and checks that
   every DISP ioctl word the replacement sends is present in the stock binary;
   the words are extracted by `tools/hwc-extract-ioctls.py` from
   `$MTKOSS_hwc_STOCK` or `$MTKOSS_SYSROOT` (no vendor table is committed).
   The build extracts the same table from the file named by
   `MTKOSS_hwc_STOCK` in `BoardConfig.mk`;
3. `findings.py` checks the handle values, vsync callback and timestamp,
   composition policy, alpha matrix, stale input disabling, overlay
   eligibility, max layer fallback, fence/descriptor bookkeeping (including
   1000 frames and injected ioctl failures) and the three-display call
   sequence;
4. `audit.py` compares every answer the world probe gets from the emulated
   kernel with the kernel source line that computes it, and checks the
   composer's use of those answers (refresh period, DPI, offframe handling,
   present-fence index, dropped prepare, vsync idle, close during a wait,
   descriptor balance, strict `-Werror` build, and the present-fence release
   that section 3.1 depends on);
5. the `stall` scenario drives SurfaceFlinger's own frame loop - one frame per
   vsync, and no frame composed while the previous retire fence has not
   signalled (`SurfaceFlinger.cpp:1826-1836`, `1954-1959`), with the panel
   powered off and on in the middle - and `findings.py` requires every frame of
   that run to be presented.  The same run with the tap refusing
   `DISP_IOCTL_SET_SESSION_MODE` (`stall-nomode`, `HWC_TAP_FAIL`) stops after the
   first frame - the phone's behaviour (`NOTES-stall.md`) - so the check is
   sensitive to that one call and not to the harness;
6. a second copy built with an empty configuration directory runs the basic
   scenario with no configuration file at all, and `config.py` checks that the
   platform defaults are the reference phone's behaviour and that any value
   the reference phone overrides is recorded in `hwc.conf` and documented in
   `CONFIG.md`.

All logs are written under `<outdir>`; none are committed.  The test fails on
any difference or failed property check.

## 14. Meizu M5c (mt6735-k4.9): the stock composer cannot be differentially tested

This component's differential suite runs on the CT07 (k3.18) configuration.
On the M5c the stock composer speaks an ABI this kernel serves only
partially, so no replacement can both match the stock vocabulary and be
served; the section proves that and records what the target image does
instead.  Everything below is **read** (blob call sites, kernel source);
the runnable proof is `tests/m5c_abi_gap.py`, driven by `tests/run.sh`
when `MTKOSS_DEVICE=meizu-m5c`.

### 14.1 Which stock file loads

The M5c userspace is 64-bit: the test sysroot's `build.prop` has
`ro.product.cpu.abi=arm64-v8a` and `ro.product.cpu.abilist64=arm64-v8a`,
and the lineage-20 device tree sets `TARGET_ARCH := arm64` with
`TARGET_2ND_ARCH := arm` (`BoardConfig.mk:36-44`).  SurfaceFlinger
therefore loads `system/lib64/hw/hwcomposer.mt6737m.so` (ELF64, 333872
bytes, the C++ `DispDevice`/`BlitDevice` generation).  The 32-bit
`system/lib/hw/hwcomposer.mt6737m.so` (190204 bytes, the same build family
as the CT07 blob) sits in the image for 32-bit processes, but no 64-bit
process loads a composer HAL.

### 14.2 The vocabulary both stock blobs speak

`tools/hwc-scan-calls.py` resolves the `ioctl` PLT stub through its GOT
slot and reconstructs the cmd argument at every call site (content-based,
no offsets).  The 64-bit blob issues 21 call sites with 13 distinct
`/dev/mtk_disp_mgr` words plus `FBIOBLANK`:

| word | 3.18 meaning | call sites (blob VA) |
|---|---|---|
| `0x40244fc9` | CREATE_SESSION (201, 36) | 0x2aeb0, 0x3a6ac |
| `0x40244fca` | DESTROY_SESSION (202, 36) | 0x2b3b4, 0x3abc0 |
| `0x40244fcb` | TRIGGER_SESSION (203, 36) | 0x28c0c, 0x29090 |
| `0x40244fcc` | PREPARE_INPUT_BUFFER (204, 36) | 0x29364 |
| `0x40244fcd` | PREPARE_OUTPUT_BUFFER (205, 36) | 0x29180 |
| `0x44904fce` | SET_INPUT_BUFFER (206, LP64 3.18 size 1168) | 0x28b98, 0x29d1c |
| `0x40484fcf` | SET_OUTPUT_BUFFER (207, LP64 3.18 size 72) | 0x297bc |
| `0x40484fd0` | GET_SESSION_INFO (208, 3.18 18-word info) | 0x2888c, 0x28910, 0x2af78 |
| `0x40244fd1` | SET_SESSION_MODE (209, 36) | 0x287cc |
| `0x40184fd5` | WAIT_FOR_VSYNC (213, 24) | 0x2a2e4 |
| `0x400c4fd8` | GET_PRESENT_FENCE (216 in 3.18 numbering, 12) | 0x28988 |
| `0x40184fda` | GET_DISPLAY_CAPS (218 in 3.18 numbering, 24) | 0x29f00 |
| `0x40104fdb` | INSERT_SESSION_BUFFERS (219 in 3.18 numbering, 16) | 0x2b09c |
| `0x00004611` | FBIOBLANK on `/dev/graphics/fb0` | 0x28efc, 0x28f80 |

The 32-bit blob speaks the same 3.18 layout with ILP32 sizes
(`0x442c4fce` = 206/1068, `0x40384fcf` = 207/56; the pointer-free words
are identical to the 64-bit blob's).  Both blobs were built against 3.18
headers; the LP64 sizes (1168, 72) are the 3.18 structs compiled for
arm64, which is also what the kernel's legacy-shim case labels encode.

### 14.3 What the k4.9 kernel serves

- 64-bit callers reach `mtk_disp_mgr_ioctl` directly
  (`mtk_disp_mgr.c:2439`, fops `:2641-2651`).  Its switch matches the
  native 4.9 labels (LP64 sizes, `platform/mt6735-k4.9/hwc_disp.h`) plus
  four legacy-shim labels (`:2473`, `:2475`, `:2481`, `:2487`).  A word
  that matches nothing falls to `default:` (`:2540-2545`) and the
  function returns its initial `ret = -1` (`:2441`, `:2548`) - userspace
  sees -1/EPERM.
- 32-bit callers reach `mtk_disp_mgr_compat_ioctl` (`:2552`), whose
  switch lists only the `COMPAT_DISP_IOCTL_*` labels (built from
  `compat_mtk_disp_mgr.h`) and the PQ/AAL commands; its `default:`
  returns -ENOIOCTLCMD (`:2631-2633`).  The vfs then does **not** fall
  back to `unlocked_ioctl`: `fs/compat_ioctl.c:1600-1617` consults the
  generic compat table and `do_ioctl_trans()` and returns -ENOTTY.
  Drivers pass pointer-free commands through themselves inside their
  compat handler (example: `compat_ion_ioctl`, which calls
  `filp->f_op->unlocked_ioctl` explicitly for its pass-through cases).
  The legacy shim is therefore unreachable from 32-bit tasks.

### 14.4 The gap, word by word (64-bit blob, the one that loads)

| word | served by | verdict |
|---|---|---|
| 201, 202, 203, 204, 205, 209 (36-byte words) | native label (identical word; 3.18 and 4.9 layouts of `disp_session_config`/`disp_buffer_info` are the same) | served, compatible |
| 213 (`0x40184fd5`) | native label (vsync config unchanged) | served, compatible |
| 206 (`0x44904fce`) | legacy shim (`_ioctl_set_input_buffer_legacy`, `mtk_disp_mgr.c:1623`; legacy input config is the 3.18 field order verbatim) | served, compatible |
| 208 (`0x40484fd0`) | legacy shim (`_ioctl_get_info_legacy`, `:1942`) | served, compatible |
| 218 (`0x40184fda`) | legacy shim (`_ioctl_get_display_caps_legacy`, `:2086`) | served, compatible |
| 216 (`0x400c4fd8`) | legacy shim (`_ioctl_prepare_present_fence_legacy`, `:679`) | **served with swapped outputs** - see below |
| 207 (`0x40484fcf`) | nothing (native 207 label encodes 88, `0x40584fcf`) | **unserved, returns -1** |
| 219 (`0x40104fdb`) | nothing (native 219 is GET_DISPLAY_CAPS, 156; native INSERT_SESSION_BUFFERS is nr 220) | **unserved, returns -1** |

The present-fence swap is proven through the blob's own reads.  In
`DispDevice::prepareOverlayInput` (0x292c8) the blob reads the
`disp_buffer_info` reply at offsets 20 and 24 into param+0xc and
param+0x10 (0x29368-0x29374); the verified 3.18/4.9 `disp_buffer_info`
layout puts `index` at 20 and `fence_fd` at 24, so param+0xc is the index
field and param+0x10 the fence-fd field.  `prepareOverlayPresentFence`
(0x28944) then reads the present-fence reply at offset 4 into param+0x10
(the fd field) and offset 8 into param+0xc (the index field)
(0x2898c-0x29998) - the 3.18 order (fd@4, index@8).  The shim's
`disp_present_fence_legacy` orders the members (index@4, fence_fd@8) and
`_ioctl_prepare_present_fence_legacy` writes them that way, so the blob
receives the fence index as its fd and the fd as its index on every
call.  (The 4.9 native `disp_present_fence` keeps the 3.18 order.)

For the 32-bit blob the compat labels decide: 201-205, 209 and 213 match
(`compat_disp_session_config`/`compat_disp_buffer_info`/
`compat_disp_session_vsync_config` agree with the 3.18 layouts) and are
served through the compat handlers; 206 (compat label encodes 1212),
207 (64), 208 (80), 216 (compat 216 is SET_VSYNC_FPS, 4 bytes), 218
(GET_IS_DRIVER_SUSPEND, 4) and 219 (GET_DISPLAY_CAPS, 92) match nothing
and get -ENOTTY - including SET_INPUT_BUFFER, the per-frame pixel path.
Nothing loads that blob anyway (14.1).

### 14.5 Consequence and what the target ships

No ABI view lets a replacement both match the stock vocabulary and be
served on this kernel: the native view mismatches the vocabulary by
design, and a stock-word-compatible 64-bit build would validate a
configuration with two unserved calls and a swapped present fence.  The
device tree reports that configuration broken on this kernel (frames
stall; on A13 the blob aborts in `GameDetector::LayersStrategy` and the
boot ends on a black screen - vendor tree `m5c-vendor-blobs.mk` header).
Which of the three gaps causes the stall is **unknown** (no phone
attached); all three are proven to exist.

The target image therefore ships no stock composer: both the LOS 14.1
and the lineage-20 device trees build the open `forge_hwc.c` under the
module name `hwcomposer.mt6737m` (HWC1 facade over the **native** 4.9
session ABI, `compile_multilib: "both"`, loaded through
`composer@2.1-service` + `HWC2On1Adapter`; its `disp_session_uapi.h` is a
byte copy of the kernel's `disp_session.h`).  This component does not
duplicate it; the CT07 (k3.18) configuration is unchanged, and
`platform/mt6735-k4.9/hwc_disp.h` documents both ABI views with the
serving rules above.  `tests/run.sh` on `MTKOSS_DEVICE=meizu-m5c` still
compiles the component against the k4.9 headers, then runs
`tests/m5c_abi_gap.py`, which re-derives the table in 14.4 from the stock
blob and the platform header and exits non-zero if any of it changes.
