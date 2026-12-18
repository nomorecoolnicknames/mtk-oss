# graphics configuration

The graphics component reads `/vendor/etc/mtkoss/graphics.conf` at run time with
`mtkoss_config_load("graphics")` (see `common/config/mtkoss_config.h`).  The file
is optional and a missing file or key gives the platform default, so a device
lists only the values that differ.  The reference phone's file is
`devices/ctyon-ct07/graphics/graphics.conf`.

The format is one `key = value` per line; blank lines and `#` comments are
ignored and later lines win.  The platform defaults are in
`platform/mt6735-k3.18/graphics_memtrack.h` (kernel paths) and
`platform/mt6735-k3.18/graphics_defaults.h` (differential-board panel and memory
model).

| key | type | default | meaning | how to find it on a phone |
|---|---|---|---|---|
| `memtrack_gpu_memory` | string path | `/sys/kernel/debug/mali0/gpu_memory` | File the memtrack HAL's GL/GPU query opens for the Mali kbase GPU memory accounting (`gl_memtrack_get_memory`). | `strings system/lib/hw/memtrack.<platform>.so \| grep gpu_memory`; mount debugfs and `ls /sys/kernel/debug` (the GPU directory is `mali<N>`, normally `mali0`, from the kbase device name). |
| `memtrack_ion_clients_dir` | string path (directory, trailing `/`) | `/sys/kernel/debug/ion/clients/` | Directory memtrack walks for the ION client entries (`travel_dir` / `graphic_memtrack_get_memory`). The HAL appends the entry name directly. | `strings system/lib/hw/memtrack.<platform>.so \| grep ion/clients`; check the debugfs mount (`/sys/kernel/debug` or the `/d` alias). The reference phone sets `/d/ion/clients/`. |
| `memtrack_ion_clients_log_path` | string path (no trailing `/`) | `/sys/kernel/debug/ion/clients` | Prefix used only in the error log when opening an ION client entry fails. | Same stock strings as `memtrack_ion_clients_dir`; it is the canonical path printed in the HAL's error message. |
| `fb_width` | integer (pixels) | `240` | Panel horizontal resolution in the differential test board model (`FBIOGET_VSCREENINFO` `xres`). | Panel timing in the kernel LCM/DTS files, or `FBIOGET_VSCREENINFO`/`/sys/class/graphics/fb0` on the phone. |
| `fb_height` | integer (pixels) | `320` | Panel vertical resolution (`yres`). | Same as `fb_width`. |
| `fb_virtual_height` | integer (pixels) | `960` | Total vertical size of the framebuffer memory (`yres_virtual`, usually buffer count times `fb_height`). | `FBIOGET_VSCREENINFO` `yres_virtual` or the panel/framebuffer configuration. |
| `fb_bpp` | integer (bits) | `16` | Framebuffer bits per pixel (`bits_per_pixel`, RGB565 here). | `FBIOGET_VSCREENINFO` `bits_per_pixel`, panel format or DTS. |
| `fb_smem_start` | integer, decimal or `0x` hex | `0x41000000` | Physical start of the framebuffer memory (`fix.smem_start`). | `FBIOGET_FSCREENINFO` or the reserved framebuffer-memory node in the kernel DTS. |
| `fb_smem_length` | integer, decimal or `0x` hex | `fb_width * fb_virtual_height * fb_bpp / 8` (`460800` for the defaults) | Size in bytes of the framebuffer memory (`fix.smem_len`). | `FBIOGET_FSCREENINFO` or the reserved framebuffer-memory size. |
| `fb_mmio_start` | integer, decimal or `0x` hex | `0x14000000` | Physical start of the display-controller MMIO window (`fix.mmio_start`). | `FBIOGET_FSCREENINFO` or the display-controller register base in the DTS. |
| `ram_bytes` | integer bytes, decimal or `0x` hex | `536870912` (512 MiB) | Total board RAM used by the emulated ION multimedia heap's half-of-memory limit. | The kernel's `totalram_pages` / `/proc/meminfo` `MemTotal` rounded to the board's RAM size. |

The FB panel and RAM keys configure the differential test board model; the
production gralloc framebuffer path is omitted (SPEC.md §11), so on a phone
only the three memtrack paths are read by production code.  The reference
phone's values for the board keys equal the platform defaults and are not
repeated in its `graphics.conf`.  The reference's one override is
`memtrack_ion_clients_dir = /d/ion/clients/`, the older debugfs alias of the
platform default `/sys/kernel/debug/ion/clients/`; on the phone both names
reach the same directory, and the no-config test checks the answers and
reports this path difference.

## Build-time data from the stock binaries

The `GpuAuxIsSupportFormat` answer table exists only inside the phone's stock
`libgpu_aux.so` and is never committed.  Set the stock library path in
`BoardConfig.mk`:

    MTKOSS_graphics_GPU_AUX_LIB := $(MTKOSS_SYSROOT)/system/lib/libgpu_aux.so

`components/graphics/Android.mk` runs `tools/graphics-aux-table.py` on that
file at build time and writes the decoded table under
`$(TARGET_OUT_INTERMEDIATES)/graphics/aux_table.txt`.  The differential tests
run the same script on `$MTKOSS_SYSROOT/system/lib/libgpu_aux.so` (or on
`$MTKOSS_graphics_GPU_AUX_LIB` when exported) and compare the stock answers
against it.
