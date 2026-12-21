# sensors: audit of the emulated kernel answers

The differential tests run the stock module and the replacement inside
`qemu-arm` with `tests/emu.c` preloaded. No device node exists in this
environment, so every answer the emulator gives is a claim about a kernel —
and a harness that answers what the kernel would never answer proves nothing.
This file checks each answer against the kernel source of both supported
lines: 3.18 (Ctyon CT07, `$MTKOSS_KERNEL_SRC`) and 4.9 (Meizu M5c). Line
numbers are given per tree where they differ; `accel.c` means
`drivers/misc/mediatek/accelerometer/accel.c`, `hwmsen_dev.c` means
`drivers/misc/mediatek/hwmon/hwmsen/hwmsen_dev.c`.

## sysfs attribute files (fixture `rw`/`ro` entries)

| emulator does | kernel does | verdict |
|---|---|---|
| `open` of a listed attribute succeeds O_RDONLY and, for `rw`, O_RDWR; unlisted paths under /sys, /dev, /data, /proc answer ENOENT | the attributes exist because the accelerometer driver is built and registers `m_acc_misc` with its attribute group (k4.9 accel.c:545-553, :632-658; k3.18 same driver family, mir3da variant); the attribute set is accel.c:596-599 in both trees (k4.9 platform header cites :595-600). Paths with no fixture line model drivers that are not built or not probed in the test world — each fixture template cites the defconfig lines that decide this (devices/*/sensors/fixtures/*.tmpl) | matches by construction; the citations were re-checked against both defconfigs for this round (M5c: `m5c_defconfig:1393-1394` legacy stack, `:1450` mc3410-new; CT07: `ct07_go_defconfig`) |
| read of `accactive` returns the fixture text | `acc_show_active` prints `vender_div` as `%d\n` (k4.9 accel.c, `acc_show_active`; k3.18 same) | matches in shape; the fixture omits the trailing newline, which no consumer depends on (both modules parse with `atoi`/`sscanf`) |
| read of `accdevnum` returns the fixture number | `acc_show_devnum` prints the registered input device number (accel.c:390-402) | matches in shape; the number itself is probe-order dependent and comes from the device `sensors.conf` (CONFIG.md) |
| read of `accdelay` returns the fixture text | `acc_show_delay` returns **0 bytes** ("not support now", k3.18 accel.c:382; k4.9 same handler) | **divergence, unexercised**: no compared path reads `accdelay` (all observed opens are O_RDWR followed by write+close). If a future test reads it, the fixture must answer EOF, not text |
| write to an `rw` attribute always returns `count` and appends to the fixture content | every store handler returns `count` unconditionally, even on unparseable input: `acc_store_active` (strncmp "1"/"0", else error log), `acc_store_delay` (kstrtoll base 10; on failure logs and still returns count), `acc_store_batch` (first char only), `acc_store_flush` (no-op) — all in accel.c, both trees | the return value matches. **Append vs replace is a divergence**: a real sysfs store replaces the value, the emulator appends. No compared path reads an attribute back after writing it (verified in every trace: writes are followed by CLOSE, never READ), so the divergence cannot mask a difference in the compared outputs |
| write values used by the tests: `accactive` "1"/"0", `accdelay` decimal (including "-5" and "0"), `accbatch` "0"/"1" | `acc_store_active` accepts leading "1"/"0"; `acc_store_delay` parses "-5" and "0" with kstrtoll base 10 and calls the driver's set_delay; `acc_store_batch` switches on the first char | matches. What the chip driver does with a negative delay is driver-specific and not modelled; the write answer itself is what the kernel gives |
| `access(path, W_OK)` on an `ro` entry answers EACCES; on missing paths ENOENT | `access(2)` checks the inode permission bits; the attributes are `S_IWUSR\|S_IRUGO` (accel.c:596-599) | matches in shape; on the phone the HAL's user can write them (the stock module does in production), which the `rw` fixture models |
| `poll` on a text attribute always reports ready | kernfs/sysfs files always poll ready (`DEFAULT_POLLMASK`) | matches |
| `ioctl` on a text attribute answers ENOTTY | sysfs attribute files have no ioctl handler; `vfs_ioctl` returns ENOTTY (fs/ioctl.c) | matches (exercised by the `answers` probe) |

## evdev input devices (fixture `ev` entries)

| emulator does | kernel does | verdict |
|---|---|---|
| `open` queues the fixture's event bytes into a pipe; `read` returns them; `poll` reports the pipe's readiness | a real evdev node returns whole `input_event` records and polls ready when events are queued (drivers/input/evdev.c) | matches in shape. **Event size**: the fixture streams are 16-byte records, the compat layout a 32-bit process gets from the aarch64 k4.9 kernel (`drivers/input/input-compat.h:20-25,:56-59`; k3.18 is 32-bit natively) — cited in `platform/mt6735-k4.9/sensors_kernel.h` |
| a `read` may return a partial record at the tail of the pipe | real evdev returns EINVAL when the buffer is not a multiple of the event size | **divergence, not observed**: every read in every compared trace is a multiple of 16 bytes (want/got pairs in the traces: 1024/112, 512/256, 128/128, 112/112, 64/64, 16/16). The replacement's short-read check (`n % 16` → -EINVAL) never fired in a compared run |
| `ioctl` on an evdev fd answers ENOTTY | real evdev implements the EVIOC* family | **divergence, unexercised**: no compared path issues an ioctl on an input device (traces contain ioctls only on /dev/hwmsensor and on a sysfs file, see below) |
| a second `open` of the same evdev path answers EBUSY | real evdev allows several opens | **divergence, unexercised**: no test opens the same input node twice |

## character devices (fixture `chr` entries: /dev/m_acc_misc, /dev/hwmsensor)

| emulator does | kernel does | verdict |
|---|---|---|
| `read` answers EAGAIN | `hwmsen_fops` has no `.read` handler (k4.9 hwmsen_dev.c:1261-1267), so a real read returns EINVAL; `m_acc_misc` likewise has no read path in accel.c | **divergence, unexercised**: no compared path reads a `chr` fd (all observed READs target /dev/input/event*) |
| `ioctl` on /dev/hwmsensor answers ENOTTY for every request | the kernel **handles** the HWM_IO* family: `hwmsen_unlocked_ioctl` (k4.9 hwmsen_dev.c:1158, switch at :1177; k3.18 :1197 area) including `HWM_IO_GET_SENSORS_DATA` = `_IOWR(0x91, 0x07, struct hwm_trans_data)` (hwmsensor.h:285,:301; request 0xc4689107) | **known divergence, exercised**: the stock module issues `HWM_IO_GET_SENSORS_DATA` in the `phonetree` scenario (trace: `IOCTL /dev/hwmsensor req=c4689107 => ENOTTY`) and the emulator refuses it. Consequence, stated plainly: the `phonetree` comparison proves stock == replacement *in a world where that ioctl fails*. On a phone, where it succeeds, the stock module would obtain hwmsen data for the sensors backed by the legacy stack and could publish events the replacement does not model (SPEC.md §9, §11). On the CT07 this is moot — its stock module advertises only the accelerometer; on the M5c it is part of the "partly" verdict in NOTES.md. Modeling the ioctl faithfully would require implementing the legacy hwmsen data path in the replacement, which is out of this component's scope |

## everything else

- **Non-fixture fds pass through to the real implementation** (pipes, the
  trace file, the stock module's internal wake pipe). The stock context's
  post-`flush` wake-pipe byte therefore reaches a real pipe and appears in no
  trace; the replacement has no pipe. Invisible to every compared output
  (SPEC.md §3).
- **`__android_log_print` is interposed** to record LOG lines. Not a kernel
  answer; log text is deliberately not compared (SPEC.md §9).
- **Missing paths outside /dev, /sys, /data, /proc pass through to the host
  filesystem.** No fixture path lives outside those prefixes, so no host file
  can leak into the test world.
- The `answers` probe (`tests/answers.c`, expectations in `tests/run.sh`)
  pins the emulator's own contract — ENOENT/EACCES/ENOTTY/EAGAIN shapes —
  and is checked on every run before any comparison.

## What this audit does not cover

- The fixture worlds model a phone on which only the accelerometer (plus, in
  `phonetree`, the legacy hwmsen device nodes) exists. On the real M5c the
  other chip drivers (AKM09912, STK3X1X) are built (`m5c_defconfig`) and their
  `m_*_misc` devices exist; the stock module would drive them and the
  replacement does not. That is a scope decision (SPEC.md §9), not an
  emulator answer, and it is why the M5c verdict is "partly".
- Permission details (which user may write the attributes on the phone) are
  modeled as "the HAL may write them", matching the stock module's production
  behaviour; ueventd rules were not audited.
