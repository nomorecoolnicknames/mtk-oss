# hwc configuration

Values shared by every phone of the MT6735/MT6737 family live in
`platform/mt6735-k3.18/hwc*.h`. A phone's own values live in
`/vendor/etc/mtkoss/hwc.conf`, read at run time with
`mtkoss_config_load("hwc")`. A missing file or key keeps the platform default
in `platform/mt6735-k3.18/hwc_defaults.h`, so a phone lists only what differs.
The reference phone's file is `devices/ctyon-ct07/hwc/hwc.conf`.

Each line is `key = value`; `#` starts a comment. Integers accept decimal or
`0x` hexadecimal. The keys below fall into two groups:

- **composer keys** are read by the replacement itself: the gralloc handle
  layout, the acquire-fence bound and the fallback refresh rate. The panel
  geometry, FPS and DPI shown to SurfaceFlinger are always the answers the
  kernel driver returns through `GET_SESSION_INFO`.
- **test-world keys** describe the phone's panel and chip to the emulated
  kernel and the test harness (`components/hwc/tests/`); they let the same
  differential tests run for another phone. The composer does not read them to
  override the driver.

## Run-time keys

| key | type | default | meaning | how to find it on a phone |
|---|---|---|---|---|
| `panel_width` | int | 240 | test-world panel width in pixels, reported by `GET_SESSION_INFO` | Read the panel's LCM driver parameters in the kernel tree (`lcm_params->width`, `primary_display.c:7465`); `dumpsys SurfaceFlinger` or `/sys/class/graphics/fb0/virtual_size` gives the active mode width. |
| `panel_height` | int | 320 | test-world panel height in pixels | Same as `panel_width`, using `lcm_params->height` (`primary_display.c:7466`). |
| `panel_fps` | int | 6000 | test-world refresh rate in hundredths of a hertz (6000 = 60.00 Hz) | Read `lcm_fps`/`lcd_fps` in the panel or `mtkfb` code (`mtkfb.c:2497-2499`) or the panel driver's frame rate; `dumpsys SurfaceFlinger` shows it in Hz, multiply by 100. |
| `panel_mm_width` | int | 0 | test-world panel width in millimetres; 0 means the driver does not know it | Read `physical_width` in the panel's `lcm_params`; `lcm_get_params()` leaves it 0 on the reference kernel (`primary_display.c:7468, 7949-7974`). The test knob `HWC_TAP_PHYS=WxH` overrides it for the DPI scenario. |
| `panel_mm_height` | int | 0 | test-world panel height in millimetres; 0 means unknown | Same as `panel_mm_width`, using `physical_height`. |
| `panel_if_type` | int | 2 | test-world `DISP_IF_TYPE` reported as `displayType` (2 = `DISP_IF_TYPE_DSI0`) | Read the panel LCM type in the kernel panel driver (`primary_display.c:7443-7456`); DSI panels report `DISP_IF_TYPE_DSI0`. |
| `panel_if_mode` | int | 0 | test-world `DISP_IF_MODE` reported as `displayMode` (0 = video, 1 = command) | Read the panel's LCM mode in the kernel panel driver (`primary_display.c:7451`: burst video mode is `DISP_IF_MODE_VIDEO`). |
| `chip_hw_code` | string | `6735` | test-world text of `/proc/chip/hw_code` (`%04X`, no `0x`) | `adb shell cat /proc/chip/hw_code` on the phone; the chip driver prints the SoC code (`mt_chip_common.c:73-78`). The reference MT6737T has `6737`, the MT6735 family default is `6735`. |
| `acquire_timeout_ms` | int | 300 | composer bound in milliseconds on waiting for a frame's merged acquire fence before refusing it with `-ENODATA` | A tuning value, not a hardware constant: choose it from the slowest producer fence on that phone, staying below the display's frame deadline; 300 ms is the reference default. |
| `vsync_fallback_fps` | int | 6000 | composer fallback refresh rate in hundredths of a hertz when the driver reports `vsyncFPS == 0` | The panel's refresh rate as above; the kernel reports `lcm_fps` on `GET_SESSION_INFO` (`primary_display.c:7472`), and `mtkfb.c:2497-2499` uses 6000 when the panel supplies no rate. |
| `gralloc_fd_offset` | int | 12 | byte offset of the dma-buf descriptor in a gralloc `buffer_handle_t` | Run the stock `gralloc.<platform>.so` allocation sweep against an emulated `/dev/ion` and confirm the field in the stock readers; the family layout is in `components/graphics/SPEC.md` §2.1. `data[0]` starts at byte 12 of `native_handle_t`. |
| `gralloc_ion_handle_offset` | int | 16 | byte offset of `ion_user_handle_t` | Same allocation sweep / `components/graphics/SPEC.md` §2.1; readable with `gralloc_extra_query(GE_GET_ION_HANDLE)` on the stock stack. |
| `gralloc_magic_offset` | int | 20 | byte offset of the handle magic word | Same sweep; the stock gralloc writes `0x03141592` there. |
| `gralloc_format_offset` | int | 24 | byte offset of the HAL pixel format | Same sweep; compare with the requested format in `alloc()` and `gralloc_extra_query(GE_GET_FORMAT)`. |
| `gralloc_byte_stride_offset` | int | 40 | byte offset of the byte stride (`stride * bytes per pixel`) | Same sweep; verify it equals the returned stride times the format's bytes per pixel. |
| `gralloc_heap_flags_offset` | int | 44 | byte offset of the ION heap flags | Same sweep; the stock gralloc records the selected heap flags (for example 0x04 multimedia, 0x24 framebuffer). |
| `gralloc_usage_offset` | int | 48 | byte offset of the requested usage flags | Same sweep; compare with the flags passed to `alloc()` and `gralloc_extra_query(GE_GET_USAGE)`. |
| `gralloc_size_offset` | int | 52 | byte offset of the ION allocation length | Same sweep; compare with the length passed to `ION_IOC_ALLOC` and `gralloc_extra_query(GE_GET_ALLOC_SIZE)`. |
| `gralloc_width_offset` | int | 56 | byte offset of the buffer width in pixels | Same sweep; compare with the requested width and `gralloc_extra_query(GE_GET_WIDTH)`. |
| `gralloc_height_offset` | int | 60 | byte offset of the buffer height in pixels | Same sweep; compare with the requested height and `gralloc_extra_query(GE_GET_HEIGHT)`. |
| `gralloc_stride_offset` | int | 72 | byte offset of the stride in pixels (what `disp_input_config.src_pitch` takes) | Same sweep; compare with the `stride` returned by `alloc()` and `gralloc_extra_query(GE_GET_STRIDE)`. |
| `gralloc_vstride_offset` | int | 120 | byte offset of the vertical stride | Same sweep; compare with `gralloc_extra_query(GE_GET_VERTICAL_STRIDE)`. |
| `gralloc_secure_handle_offset` | int | 128 | byte offset of the secure-buffer handle word | Same sweep; the stock layout stores the TEE handle there; secure buffers are not modelled. |
| `gralloc_magic_value` | int | 0x03141592 | magic word expected in a valid handle | Read the magic constant the stock gralloc writes at `gralloc_magic_offset`; the graphics ABI calls it `GFX_HANDLE_MAGIC`. |
| `gralloc_handle_version` | int | 12 | expected `native_handle_t.version` (`sizeof(native_handle_t)`) | `sizeof(native_handle_t)` in the Android headers for that userspace ABI; 12 on 32-bit Android 11. |
| `gralloc_handle_num_ints` | int | 34 | expected `native_handle_t.numInts` | `sizeof(gfx_private_handle_t)/4 - 3` from the stock gralloc layout (152-byte handle, one fd, 34 ints). |

## BoardConfig variables

| variable | meaning | how to find it |
|---|---|---|
| `MTKOSS_hwc_STOCK` | Path to the phone's stock `hwcomposer.$(TARGET_BOARD_PLATFORM).so`. At build time `components/hwc/Android.mk` runs `tools/hwc-extract-ioctls.py --stock $(MTKOSS_hwc_STOCK)` and writes the DISP ioctl words found in the binary to `$(TARGET_OUT_INTERMEDIATES)/MTKOSS/hwc/hwc-ioctls.txt`. This is data that exists only inside the stock binary; it is generated, never committed. | The blob in the device's proprietary-files directory (for example `system/lib/hw/hwcomposer.mt6737t.so`), or `$MTKOSS_SYSROOT/system/lib/hw/hwcomposer.$(TARGET_BOARD_PLATFORM).so`. |
| `MTKOSS_KERNEL_VERSION` | Optional kernel line for `platform/platforms.mk` (default `3.18`); selects `platform/mt6735-k$(MTKOSS_KERNEL_VERSION)`. | The phone's kernel version in `uname -r` / the kernel source tree. |

`TARGET_BOARD_PLATFORM` (for example `mt6737t`) selects the module name
`hwcomposer.$(TARGET_BOARD_PLATFORM)` and, through
`platform/platforms.mk`, the platform family.
