# SPDX-License-Identifier: Apache-2.0
# AUDIT.md: components/drvb — every answer the emulated kernel gives,
# checked against the running kernel source.

The differential test runs both libraries under `run32` with
`tests/drvb_shim.c` preloaded.  The shim is the "emulated kernel"; this
audit checks that each answer it gives is one the real kernel would
give, with file:line.  Kernel references are to the running kernel
source (`$MTKOSS_KERNEL_SRC`).

## 1. `/sys/bus/platform/drivers/dev_info/dev_info`

Shim answer: a u32 little-endian record count followed by that many u32
entries (`devinfo` / `entry` / `devinfo48` scenario directives), read up
to 260 bytes per open.

Kernel truth:

* `drivers/misc/mediatek/devinfo/devinfosys.c:29-38` — `devinfo_show()`
  writes `output[0] = devinfo_get_size()`, then `output[i+1] =
  get_devinfo_with_index(i)` for `i < output[0]`, and returns
  `(output[0] + 1) * sizeof(unsigned int)` bytes.  Exactly the shim's
  record format.
* `devinfosys.c:18-27,41` — the platform driver is named `"dev_info"`
  and `DRIVER_ATTR(dev_info, 0444, devinfo_show, NULL)` creates the
  attribute, so the node path is
  `/sys/bus/platform/drivers/dev_info/dev_info`, mode 0444 (read-only —
  the shim only ever answers `O_RDONLY` opens; a write would get
  `-EACCES` from the real kernel, which no decoded code path attempts).
* `drivers/misc/mediatek/devinfo/mt6735/devinfo.h:19` —
  `#define DEVINFO_MAX_SIZE 50`: the real record count is at most 50.
  The shim's scenarios use counts 20 and 48, both within the bound.
* `drivers/misc/mediatek/devinfo/devinfo.c:40-52` —
  `get_devinfo_with_index()` returns `0xFFFFFFFF` for an out-of-range
  index, but `devinfo_show` only iterates `i < count`, so a real record
  never contains out-of-range entries; the count word is authoritative,
  which is what both libraries rely on for the 0x1011 status.

What the shim cannot know: the real phone's entry *values* (entries 3,
20, 47).  The scenarios use synthetic values; SPEC.md §12 lists this as
an open risk.  The record *format* is kernel-verified; the values are
not.

## 2. `/sys/devices/system/cpu/online`

Shim answer: the scenario file declares `file /sys/devices/system/cpu/online
302d330a` ("0-3\n"); undeclared, the shim answers ENOENT.

Kernel truth: `drivers/base/cpu.c:205-215` — `show_cpus_attr()` formats
the mask with `cpulist_scnprintf` plus a trailing newline;
`drivers/base/cpu.c:221-225` registers `online` against
`cpu_online_mask`.  A 4-CPU MT6737T with all CPUs online reads "0-3\n".
This read is bionic start-up (`sysconf(_SC_NPROCESSORS_ONLN)`), not the
library's; it is declared in every scenario so both runs see identical
traffic.  Answering ENOENT for it would also be kernel-plausible (a
kernel without CONFIG_HOTPLUG_CPU sysfs) — either way both libraries see
the same answer, so the comparison is unaffected.

## 3. `/sys/disp/dbg4`

Shim answer: absent (ENOENT) unless the scenario declares it; when
declared, the declared bytes, and an empty file reads as 0 bytes.

Kernel truth:

* `drivers/misc/mediatek/video/mt6735/dispsys/ddp_drv.c:887` —
  `kobject_init_and_add(&kdispobj, &disp_kobj_ktype, NULL, "disp")`
  creates `/sys/disp`; `ddp_drv.c:105-131` gives it default attributes
  `dbg1`..`dbg4`, mode `S_IRUGO` (0444, read-only).
* `ddp_drv.c:88-101` — `disp_kobj_show()` dispatches `"dbg4"` to
  `ddp_dump_lcm_param_to_buf(0, buffer)`.
* `drivers/misc/mediatek/video/mt6735/dispsys/ddp_debug.c:1081-1091` —
  `ddp_dump_lcm_param_to_buf(start_module, addr)` fills `addr[0] =
  primary_display_get_width()`, `addr[1] = primary_display_get_height()`
  **only when `start_module == 3`**; the caller passes **0**, so `cnt`
  stays 0 and the show returns **0 bytes**.

Consequence, verified against the source: on the real phone
`/sys/disp/dbg4` exists but reads empty.  `disp_only_chk` then takes its
EOF path — the seeded `buf[0] = '0'` gives v0 = 48, v8 = 0, which passes
the 600/1024 bounds, so the check returns 0 on this phone.  The shim's
`dispempty` scenario reproduces exactly this kernel behaviour; the
`dispok`/`dispfail` scenarios exercise branches the real kernel would
not reach on this phone (they exist to pin the decoded algorithm, and
are marked as such in `tests/compare.py`).

Had the caller passed 3, the node would return two `unsigned long`
(arm64: 8-byte) values — width at offset 0, height at offset 8, exactly
the offsets `disp_only_chk` reads as u32le — which is what the 600/1024
bounds mean: a panel-width/height check that rejects tablet-sized
panels (SPEC.md §7.6).

## 4. Property `ro.mtk_hardware_enhance_ver`

Shim answer: the scenario's `prop` value, else the caller's default
("0"), logged on every `property_get`.

Kernel/device truth: this is not a kernel interface but a userspace
property.  Neither the stock `build.prop` nor the Android 11 device
tree (`$MTKOSS_DEVICE_TREE`, grep over `system.prop`,
`*.mk`, `*.rc`) defines `ro.mtk_hardware_enhance_ver`, so on a real
boot the property is absent and `property_get(..., "0")` returns the
default "0" — the shim's no-`prop` scenarios match that.  The `prop ...=2`
scenarios exercise the tablet branch the stock firmware could reach on
other devices; on this phone `atoi("0") != 2` skips it.

## 5. ENOENT for undeclared `/sys` and `/proc` paths

Shim answer: any open under `/sys` or `/proc` that the scenario does not
declare gets `ENOENT`, and the host's own `/sys`/`/proc` is never
consulted (qemu `-L` would otherwise pass absolute host paths through).

Truth: the real kernel returns ENOENT for any sysfs node that does not
exist; the shim's blocklist is a superset behaviour (it also blocks
nodes that DO exist on the host but not in the emulated world), which is
the point — no host state may leak into a run.  Every path the library
opens is either declared in the scenario (sections 1-3) or deliberately
absent; both libraries receive identical answers, so the comparison
remains valid.

## 6. Log lines and `property_get` interposition

The shim interposes `__android_log_print` and `property_get` and logs
them.  These are liblog/libcutils interfaces, not kernel ones; the
audit point is that both libraries' calls reach the same interposer
(LD_PRELOAD order), which the passing differential test demonstrates
line by line.

## 7. What the emulation deliberately does NOT prove

* Real devinfo entry values on the phone (section 1).
* `read()` returning -1 on the devinfo node (status 0x1005): the shim
  cannot fail a read on an emulated file; the mapping is from the
  disassembly (SPEC.md §6.1) and is marked as such.
* Short devinfo reads: the stock blob reads uninitialised stack there;
  the open one returns zeros (documented divergence, SPEC.md §6.1).  No
  test scenario relies on it.
* The stock `sha1` return value (its stack canary) is nondeterministic
  per process; the tests compare digest outputs only (SPEC.md §8).
