# Graphics values for the Ctyon CT07

`graphics.conf` holds only the keys that differ from the platform defaults.
Every key and its default is documented in `components/graphics/CONFIG.md`.

On this phone the stock memtrack HAL lists ION clients through `/d/ion/clients/`
(`/d` is the debugfs mount alias) while the platform default is the canonical
`/sys/kernel/debug/ion/clients/`; that is the single override here. The GPU
debugfs path `/sys/kernel/debug/mali0/gpu_memory` and the test-board panel and
memory values are the platform defaults, so they are not repeated.

How to find the values for another phone:

- Search the strings and disassembly of its own stock
  `memtrack.<platform>.so` for debugfs paths; mount debugfs and check the
  actual directory names (`ls /sys/kernel/debug`, `/d` symlink). Set
  `memtrack_gpu_memory`, `memtrack_ion_clients_dir` and
  `memtrack_ion_clients_log_path` only where they differ.
- Read the panel geometry from its device tree or
  `/sys/class/graphics/fb0`; the test emulator only needs the real values so
  stock and replacement see the same world. RAM size is the board's
  `totalram_pages`; the tests only use a value well below every plausible
  half-memory limit. Set `fb_*` and `ram_bytes` only where they differ.
- The stock `libgpu_aux.so` answer table is not stored here or in the
  component: `tools/graphics-aux-table.py` extracts it at build/test time from
  the path named by `MTKOSS_graphics_GPU_AUX_LIB` in `BoardConfig.mk` (see
  `components/graphics/CONFIG.md`).

If a phone has no `libged`, `libgpu_aux` or `libui_ext`, leave those modules
out of the device package.
