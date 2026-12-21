# graphics

Open-source replacements for the closed 32-bit graphics buffer and helper
libraries of MediaTek MT6735/MT6737 phones (Android 11 userspace, 3.18 kernel):

- `gralloc.<platform>.so` - buffer allocator (`gralloc/gralloc.c`)
- `libion_mtk.so` - ION client and the plain `libion.so` ABI (`ion_mtk/ion_mtk.c`)
- `libgralloc_extra.so` - forwarder to the gralloc "extra" device
  (`gralloc_extra/gralloc_extra.c`)
- `memtrack.<platform>.so` - GPU/graphics memory tracker (`memtrack/memtrack.c`)
- `libui_ext.so` - debug helper stub (`ui_ext/ui_ext.c`)
- `libged.so` - GED kernel-bridge client without DVFS policy (`ged/ged.c`)
- `libgpu_aux.so` - "no auxiliary conversion" stub (`gpu_aux/gpu_aux.c`)

`SPEC.md` has the interfaces, structure layouts, error codes, kernel evidence,
deliberate differences and open questions. Kernel ABI values and platform
defaults are in `platform/mt6735-k3.18/graphics*.h`; the per-phone run-time
values are read from `/vendor/etc/mtkoss/graphics.conf` and every key is
documented in `CONFIG.md`.

## Enable it

Add `graphics` to `MTKOSS_COMPONENTS` in the device configuration, for example
in `device.mk`:

    MTKOSS_PLATFORM   := mt6737t
    MTKOSS_COMPONENTS += graphics
    include hardware/mtk-oss/mtk-oss.mk

`components/graphics/component.mk` declares what the device installs:

    MTKOSS_graphics_PACKAGES := gralloc.$(MTKOSS_PLATFORM) memtrack.$(MTKOSS_PLATFORM) \
        libion_mtk libgralloc_extra libui_ext libged libgpu_aux
    MTKOSS_graphics_REPLACES := lib/hw/gralloc.$(MTKOSS_PLATFORM).so \
        lib/hw/memtrack.$(MTKOSS_PLATFORM).so lib/libion_mtk.so \
        lib/libgralloc_extra.so lib/libui_ext.so lib/libged.so lib/libgpu_aux.so
    MTKOSS_graphics_REQUIRES :=

`components/graphics/Android.mk` defines the modules for every platform; the
ones whose stock name carries the platform use `$(TARGET_BOARD_PLATFORM)`, and
the build adds `$(MTKOSS_PLATFORM_DIR)` to the include path. `mtk-oss.mk`
installs only the packages of components listed in `MTKOSS_COMPONENTS`, and
`MTKOSS_REPLACED_FILES` gets the files above so the vendor makefile can leave
the stock blobs out. The phone's run-time values go in a
`$(MTKOSS_CONFIG)/graphics/graphics.conf` file (copied to
`/vendor/etc/mtkoss/`); a missing file or key gives the platform default, so a
device only lists what differs. `CONFIG.md` lists all keys and how to find
them.

The stock `libgpu_aux.so` answer table exists only in that binary and is never
committed. Point `BoardConfig.mk` at the phone's own stock library:

    MTKOSS_graphics_GPU_AUX_LIB := $(MTKOSS_SYSROOT)/system/lib/libgpu_aux.so

`Android.mk` runs `tools/graphics-aux-table.py` on it at build time and
generates the table under `$(TARGET_OUT_INTERMEDIATES)/graphics/`; the same
script supplies the test oracle.

The modules `gralloc`, `libion_mtk`, `libgralloc_extra` and `libgpu_aux` are
32-bit only (private 32-bit handle/context layouts, compat ION ioctl numbers
and stock C++ ABI); each says so in `Android.mk`. The remaining modules have
no 32-bit-only ABI and build for the target ABI. No module links a stock
library without an open replacement; `libion_mtk.so` provides the plain
`libion.so` client ABI itself. `libgui_ext.so` is not replaced, and
`bin/guiext-server` can be deleted from the image; see `SPEC.md` §1.

## Test it

    export MTKOSS_TREE=/path/to/android11-tree
    export MTKOSS_SYSROOT=/path/to/phone-root
    export MTKOSS_PLATFORM=mt6737t
    source tools/emu/env.sh
    components/graphics/tests/run.sh /tmp/graphics-test

The single command builds every module and test driver against a test
configuration directory (`-DMTKOSS_CONFIG_DIR=...`), installs
`devices/${MTKOSS_DEVICE}/graphics/*.conf` there, runs the stock modules and
the replacements side by side under qemu against the phone's own system files
and the emulated kernel, checks the emulator's answers against the kernel ABI,
and exits non-zero on any difference. It also runs the memtrack tests with no
configuration file to check the platform defaults. It needs the stock modules
in `$MTKOSS_SYSROOT/system/lib` and `python3` with `pyelftools` and `capstone`
for the aux-table extractor; nothing is written outside the output directory.

## What differs or is unknown

- `gpu_aux` always reports no format support so Mali uses its normal path;
  `libui_ext` dumps are no-ops; `libged` has no DVFS policy or fence worker.
- The stock's `perform(104)` orientation write is not implemented because the
  bit layout is unknown; secure/TEE allocation fails as it does without a TEE.
- The stock `gralloc` framebuffer path is unreachable and omitted; the stock
  480x480 YV12 exhaustion after repeated allocations is not reproduced.
- The platform default `memtrack_ion_clients_dir` is
  `/sys/kernel/debug/ion/clients/`; the reference phone's `graphics.conf`
  overrides it to the `/d/ion/clients/` debugfs alias (same directory on the
  phone; see `CONFIG.md`).
- All differences with reasons are listed in `SPEC.md` §10; open questions are
  in §11.

## M5c (mt6735-k4.9) state: blocked on the ion ABI

Building the tests against `platform/mt6735-k4.9/graphics_ion.h` fails: the
header declares the kernel compat layer's struct view, but the M5c 32-bit
userspace passes differently-sized structs, and the two disagree in real
ways (the kernel compat layer mis-reads several commands from 32-bit
userspace on this kernel).  `M5C-ION-FINDINGS.md` holds the full evidence:
the blob-verified userspace sizes (ion_sys_data 92, ion_mm_data 72 with the
union at offset 4, ion_mm_sf_buf_info 68, ion_mm_buf_debug_info 36,
ion_allocation_data 20), the five kernel-compat vs userspace disagreements,
and the proposed platform-driven asserts.  What the emulator should model
— the userspace layout, or the kernel's mis-reads — is an open design
decision; until it is made, the M5c verdict for this component is blocked,
not differing.
