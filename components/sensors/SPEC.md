# sensors.<platform>.so — specification

Blob under study: the stock `sensors.mt6737t.so` from the Ctyon CT07 (MT6737T)
firmware. Line references to `device-ct07` and `ct07_*defconfig` are that
phone's device tree and kernel configuration; they are evidence, not
requirements. `arch/arm64` is the kernel the phone runs; `arch/arm` carries the
same device-tree and sensor blocks.

Stock binary: ARM EABI5, mixed ARM/Thumb-2, `.note.android.ident` API 23,
DT_NEEDED `liblog libcutils libutils libc++ libdl libc libm`. Sections:
`.plt` 0x7cbc..0x8de0, `.text` 0x8de0..0x17e1c, `.rodata` 0x187b8..0x1cd78,
`.data` 0x1f000..0x1f0d4, `.bss` 0x1f0d8..0x1f0f1. Addresses below are the
even/Thumb labels printed by disassembly (the `.dynsym` value has the Thumb
bit set).

This is MediaTek's generic multi-sensor HAL. It contains classes for
accelerometer, magnetometer, ambient light, proximity, gyroscope, pressure,
temperature, humidity, step counter, pedometer, heart rate, tilt, wake/glance
gesture, pickup, face-down, shake, in-pocket, PDR, activity and several fused
rotation/gravity vectors. **On this board exactly one sensor is advertised and
reachable: the mir3da accelerometer** (see §2).

## 1. Exported interface

| symbol | address | note |
|---|---|---|
| `HMI` (`HAL_MODULE_INFO_SYM`) | `.data` 0x1f004 | `struct sensors_module_t`, 136 bytes |
| `open_sensors` | 0x15fd4 | `HMI.common.methods->open` |
| `get_sensors_list` | 0x15f88 | `HMI.get_sensors_list` |
| `sSensorList` | `.data` 0x1f090 | one `sensor_t`, 68 bytes |

`HMI` fields:

| off | field | value | evidence |
|---|---|---|---|
| 0x00 | `tag` | `0x48574d54` = `HARDWARE_MODULE_TAG` | `.data` 0x1f004 |
| 0x04 | `module_api_version` | 1 | `.data` 0x1f008 |
| 0x06 | `hal_api_version` | 0 | `.data` 0x1f008 |
| 0x08 | `id` | `"sensors"` | `.data` 0x1f00c |
| 0x0c | `name` | `"MTK SENSORS Module"` | `.data` 0x1f010 |
| 0x10 | `author` | `"Mediatek"` | `.data` 0x1f014 |
| 0x14 | `methods` | `{ open = open_sensors }` | `.data` 0x1f018, 0x1f08c |
| 0x18 | `dso` | 0 | `.data` 0x1f01c |
| 0x80 | `get_sensors_list` | `get_sensors_list` | `.data` 0x1f084 |

`get_sensors_list` returns **1** and sets `*list` to `sSensorList`
(`blob 0x15f88`). The replacement returns the same list extracted from the
stock binary at build/test time (see §2 and §10); module metadata is the same.

## 2. Sensor list — one accelerometer

`sensor_t` at `.data` 0x1f090 is 68 bytes (the Android 11 layout, also the
layout the blob was built against):

| off | field | stock value |
|---|---|---|
| 0x00 | `name` | `"ACCELEROMETER"` |
| 0x04 | `vendor` | `"MTK"` |
| 0x08 | `version` | 3 |
| 0x0c | `handle` | 1 |
| 0x10 | `type` | 1 (`SENSOR_TYPE_ACCELEROMETER`) |
| 0x14 | `maxRange` | 32.0f (`0x42000000`) |
| 0x18 | `resolution` | 0.00390625f (`0x3b800000`) |
| 0x1c | `power` | 0.13f (`0x3e051eb8`) |
| 0x20 | `minDelay` | 10000 µs |
| 0x24 | `fifoReservedEventCount` | 0 |
| 0x28 | `fifoMaxEventCount` | 0 |
| 0x2c | `stringType` | NULL |
| 0x30 | `requiredPermission` | NULL |
| 0x34 | `maxDelay` | 1000000 |
| 0x38 | `flags` | 0 |
| 0x3c | `reserved[0..1]` | 0, 0 |

The table is data that exists only inside the stock binary. It is not stored
in this repository: `tools/sensors-extract.py` reads the ELF symbol
`sSensorList` (and the strings its fields point to) from
`$MTKOSS_SYSROOT/system/lib/hw/sensors.<platform>.so` and emits
`sensors_list.h` at build/test time. The component starts from that generated
list; the replacement source has no copy of the vendor fields.

The kernel confirms that only an accelerometer driver is built:
`arch/arm64/configs/ct07_go_defconfig:225-232` sets
`CONFIG_CUSTOM_KERNEL_ACCELEROMETER=y` and `CONFIG_MTK_MIR3DA=y`, and disables
ALSPS, gyroscope and magnetometer (`CONFIG_CUSTOM_KERNEL_ALSPS is not set`,
`CONFIG_CUSTOM_KERNEL_GYROSCOPE is not set`,
`CONFIG_CUSTOM_KERNEL_MAGNETOMETER is not set`).

## 3. Device structure

`open_sensors` (0x15fd4) logs and returns the device structure. Measured with
the probe in `tests/harness.c` (and recorded in the test output):

| off | field | value |
|---|---|---|
| 0x00 | `common.tag` | `0x48574454` = `HARDWARE_DEVICE_TAG` |
| 0x04 | `common.version` | **`0x01000001`** = `SENSORS_DEVICE_API_VERSION_1_0` |
| 0x08 | `common.module` | the `sensors_module_t *` argument |
| 0x3c | `common.close` | 0x93cc |
| 0x40 | `activate` | 0x951c, `Sensors::activate` dispatcher |
| 0x44 | `setDelay` | 0x95d0, `Sensors::setDelay` |
| 0x48 | `poll` | 0x9950, `Sensors::poll` |
| 0x4c | `batch` | 0x96c8 |
| 0x50 | `flush` | 0x977c |

The version is `HARDWARE_MAKE_API_VERSION_2(1, 0, 1)`
(`hardware/libhardware/include/hardware/sensors.h:35-40`,
`hardware.h:40-41`, `SENSORS_HEADER_VERSION = 1`), i.e. API **1.0**, not 0.1.
The device table has six pointers: `activate`, `setDelay`, `poll`, `batch` and
`flush`. The Meizu M5c Nougat blob (kernel line 4.9) declares the same table
with **`common.version` = `0x01030001` = `SENSORS_DEVICE_API_VERSION_1_3`**
(device thunks at 0x94e4 close, 0x9634 activate, 0x96e8 setDelay, 0x97e0
batch, 0x9894 flush, 0x9a68 poll; each subtracts 1 from the handle and
tail-calls the `sensors_poll_context_t` member: 0x94f8, 0x963c, 0x96f0,
0x97ec, 0x989c). Both blobs fill `batch` and `flush`; `inject_sensor_data`,
`register_direct_channel` and `config_direct_report` are NULL in both.

The declared version is per-phone blob behaviour, not a kernel property, so
the replacement takes it from the `device_api_version` key in `sensors.conf`
(CONFIG.md) with the platform default `SENSORS_DEVICE_API_VERSION_DEFAULT`
(`platform/mt6735-k3.18/sensors_kernel.h`: 0x01000001, the CT07 blob;
`platform/mt6735-k4.9/sensors_kernel.h`: 0x01030001, the M5c blob).

**Measured `batch`/`flush` behaviour — identical on both stock blobs**
(probe matrix in `tests/batchprobe.c`, differentially tested by
`tests/run.sh` case `batchflush` against each platform's stock module; the
emulated world is the accelerometer fixture, so listed-but-unmodelled
handles show their no-sensor behaviour):

| call | kernel writes | return |
|---|---|---|
| `batch(1, 0, 20 ms, 0)` | `accdelay [20000000]`, `accbatch [0]` | 0 |
| `batch(1, 0, 20 ms, 100 ms)` | `accbatch [1]` (no `accdelay`) | -1 |
| `batch(1, DRY_RUN, 20 ms, 0)` | none | 0 |
| `batch(1, DRY_RUN, 20 ms, 100 ms)` | none | -1 |
| `batch(1, WAKE_UPON_FIFO_FULL, 20 ms, 0)` | `accdelay [20000000]`, `accbatch [0]` | 0 |
| `batch(1, 0, 0, 0)` | `accdelay [0]`, `accbatch [0]` | 0 |
| `batch(1, 0, -5, 0)` | `accdelay [-5]` (raw), `accbatch [0]` | 0 |
| `batch(1, 0, 20 ms, -5)` | `accbatch [1]` | -1 |
| `batch(99 or 0, …)` (unlisted handle) | none | 0 |
| `batch(listed non-accel, …)` | none (no such sensor in this world) | 0 |
| `flush(any handle)` | none, never `accflush` | 0 |
| `setDelay(99, …)` (unlisted handle) | none | 0 |

The shape comes from the stock context (`sensors_poll_context_t::batch`, M5c
blob 0x96f0): a handle outside its sensor list logs and returns 0; with
latency 0 and no dry-run flag it applies the period through its setDelay path
first (result ignored); it then calls the sensor's `batch`, which writes
`accbatch` "1" when a max report latency was requested and "0" otherwise,
skipping both writes for a dry run (`SENSORS_BATCH_DRY_RUN` = 1, the only
flag bit that changes behaviour); finally it forwards to the common batch
sensor, which has no control attribute because **no driver on either kernel
line calls `batch_driver_add`** (M5c: `batchsen/batch.c:963-986,1023-1041`,
`batch_init_list` stays empty; CT07: same conclusion, devices/ctyon-ct07/
sensors/fixtures/phonetree.tmpl), so that forward returns -1 whenever a
latency was requested and 0 otherwise. `flush` (M5c blob 0x97ec) returns the
common batch sensor's result — 0 — for every handle and writes nothing; the
kernel's `accflush` store handler is a no-op anyway (accel.c,
`acc_store_flush`). The stock context also pokes an internal wake pipe after
`flush`; that write is invisible to callers and not modelled (AUDIT.md).

Consequence for the images: the wrapper that loads a legacy sensors module is
`sensors@1.0-impl`, and it aborts unless the HAL advertises at least API 1.3
(`hardware/interfaces/sensors/1.0/default/Sensors.cpp:98`). The CT07 Android 11
image ships no sensors HAL service because its stock module is API 1.0
(`device-ct07/device.mk:104-105`), so neither the blob nor this replacement is
loaded there. The M5c LineageOS 20 tree does ship
`android.hardware.sensors@1.0-impl` + `1.0-service` with the stock blob
(`device/meizu/m5c/device.mk:326-327`, `manifest.xml`), which is why the Meizu
blob declares API 1.3: on that image the framework really calls
`batch`/`flush`, and the replacement implements them (§3 matrix) so that
declaring 1.3 is safe.

## 4. Kernel interface

Two independent kernel interfaces exist in this kernel:

**(a) Legacy hwmsen.** `/sys/class/misc/hwmsensor/hwmsensordevnum` then
`/dev/hwmsensor` (`drivers/misc/mediatek/hwmon/hwmsen/hwmsen_dev.c`: attributes
`:982-987`, misc registration `:1293-1296`, attribute creation `:1303`;
device name in `hwmsensor.h:124-125`). It is built because
`CONFIG_MTK_SENSOR_SUPPORT=y` (`ct07_go_defconfig:184`). The stock module
probes it before using interface (b).

**(b) "Sensor standard" accelerometer.** `drivers/misc/mediatek/accelerometer/accel.c`:

| object | kernel source |
|---|---|
| misc device `m_acc_misc`, no control ioctl; sysfs only | `accel.c:550-552`, `hwmsensor.h:130`, `drivers/char/misc.c:208-209` |
| `/sys/class/misc/m_acc_misc/accactive` (rw, prints `acc_data.vender_div`) | `accel.c:596`, show `:337-346`, store `:320-327` |
| `.../accdelay`, `.../accbatch`, `.../accflush`, `.../accenablenodata`, `.../accdevnum` | `accel.c:595-600`, group `:602-610`, `:656-658` |
| `/dev/input/event<N>`, N from `accdevnum`; input device `m_acc_input` | `accel.c:560-592`, `accel.c:390-402`, evdev name `drivers/input/evdev.c:1188` |
| sample stream: `ABS_X/Y/Z`, `ABS_WHEEL` (status), `REL_X` (ready), `REL_HWHEEL`/`REL_DIAL` (timestamp halves), `SYN_REPORT` | `accel.c:666-680`, `accelerometer/inc/accel.h:40-46`, `include/uapi/linux/input.h:182-185,805-830` |

The ABI values (paths, event codes, the 16-byte `input_event` layout, the
mir3da divisor 1000 and status 2) are in
`platform/mt6735-k3.18/sensors_kernel.h`, with the kernel file and line for
each. The accelerometer driver registers `vender_div = 1000`
(`mir3da_cust.c:1602`) and reports `SENSOR_STATUS_ACCURACY_MEDIUM` = 2
(`mir3da_cust.c:1435`, `hwmsen_dev.h:25`).

How the stock module probes: it tries (a) first, then reads `m_acc_misc/accdevnum`
and opens `/dev/input/event<N>`, then probes the whole `m_*_misc` family
(`m_batch_misc`, `m_la_misc`, `m_rv_misc`, `m_grv_misc`, `m_grav_misc`,
`m_gmrv_misc`, ...). Those other drivers are not built on this kernel, so
their opens fail with `ENOENT`; `m_batch_misc` in particular never appears
because `batch_probe()` gives up when no driver has called
`batch_driver_add()` (`hwmon/batchsen/batch.c:1037-1041,1117-1119`). The
replacement uses only interface (b) and does not probe the absent drivers
(§9).

The input core drops an `EV_ABS` event whose value equals the last value for
that code (`drivers/input/input.c:241-248`) and an `EV_REL` event with value
zero (`:314-316`). The test event stream (`tests/mkevents.py`) models those
drops, so a still phone queues no axis after the first sample.

## 5. Control operations

`enable`/`AccelerationSensor::enable(int en)` (0xa910):

```
ALOGD("Accel ACC enable: handle:%d, en:%d", handle, en)
strcpy(buf_path, "<misc>/accactive")
fd = open(path, O_RDWR)
if (fd < 0) { ALOGD("Accel no ACC enable control attr"); return -1; }
mEnabled = en
buf = en ? "1" : "0"
if (en) mTimeStamp = getTimestamp() + 350000000      /* 0x14dc9380 = 350 ms */
write(fd, buf, 2)                                    /* digit + NUL */
close(fd)
```

Evidence: blob 0xa911-0xa9d0; the 350 ms constant is the literal pair
`0x14dc9380` loaded at 0xa990/0xa994. The kernel `acc_store_active` uses
`strncmp(buf, "1", 1)` / `"0"` (`accel.c:320-327`), so the embedded NUL is
harmless. The 350 ms window drops every sample whose `SYN_REPORT` is processed
within that time after `enable()` (`blob 0xaf1e-0xaf24`).

`setDelay`/`AccelerationSensor::setDelay(int handle, int64_t ns)` (0xa76c):
formats the value as decimal (no newline, no NUL; `snprintf` + `strlen`) and
writes it to `<misc>/accdelay` opened `O_RDWR` (`accel.c:597`). The kernel
accepts decimal text (`accel.c:364-379`); its show handler returns 0 bytes
(`accel.c:382-388`).

`batch` (0xa830) and `flush` (0xa9f8) exist in the stock blob and are measured
in §3; the framework never calls them for API 1.0.

Unknown handle: `activate` returns 0 and changes nothing; `setDelay` returns
`-EINVAL`. The replacement keeps those returns.

## 6. Data path

`readEvents(sensors_event_t *data, int count)` (0xaea4):

1. `count <= 0` returns `-EINVAL`.
2. Locks the sensor mutex.
3. Calls `mInputReader.fill(mDataFd)`: one `read(fd, mHead, mFreeSpace * 16)`
   on the blocking evdev fd. A negative result returns `-errno`; a short
   record returns `-EINVAL` (`0x9a0a`, `0x9a60`).
4. For each buffered `input_event`, `readEvent` calls `processEvent(type, code,
   value)` for `EV_ABS`/`EV_REL`. For `EV_SYN`, if enabled and
   `elapsedRealtimeNano() >= mTimeStamp`, it fills the pending event, copies
   `0x68` bytes (`sizeof(sensors_event_t)`) into the caller's array, clears
   only the timestamp field (`this+0x1060`) for the next sample, and stops if
   `count` events have been produced.
5. Returns the number of events. `fill()` is called once per `readEvents` (with
   further reads only after the first batch has been drained), so one poll
   returns what one read delivered, not necessarily `count` samples.

`processEvent` (0xada0):

| code | action |
|---|---|
| `ABS_X` (0) | `x = (float)value / (float)mDiv` |
| `ABS_Y` (1) | same for `y` |
| `ABS_Z` (2) | same for `z` |
| `ABS_WHEEL` (8) | `status = (uint8_t)value` - one `strb` at `this+0x1074`, the `int8_t acceleration.status` |
| other `EV_ABS` | `ALOGE` unhandled |
| `REL_X` (0) | ignored (data-ready marker); other `REL_X` values are only the ready marker |
| `REL_HWHEEL` (6) | `timestamp = (timestamp & 0xffffffff) \| (value << 32)` |
| `REL_DIAL` (7) | `timestamp = (timestamp & ~0xffffffff) \| (uint32_t)value` |
| other `EV_REL` | `ALOGE` |

The emitted event carries `version = sizeof(sensors_event_t) = 104`, `sensor =
handle (1)`, `type = accelerometer (1)`, the axes kept from the last values,
the driver timestamp from `REL_HWHEEL`/`REL_DIAL` (`acc_data_report`'s `nt`,
`accel.c:666-680`), or `elapsedRealtimeNano()` only when the sample carried no
stamp. The pending event template is initialised at constructor time
(`0xaafc`) with the data union zeroed; the driver timestamp is in the sample
event, not the SYN clock.

The divisor: at open time the stock constructor opens
`/sys/class/misc/m_acc_misc/accactive` `O_RDWR`, reads up to 63 bytes and
`sscanf`s `"%d"` into `mDiv` (`0xac72`, result ignored), logging `"Accel read
div buf(%s), mdiv %d"`. `mDiv` defaults to 1. On this kernel the attribute
prints `vender_div = 1000` (`accel.c:337-346`, `mir3da_cust.c:1602`), so
milli-g values from mir3da are published as `raw / 1000` = g. The field is
documented as m/s², but changing the scale would change the stock phone's
behaviour; this tree reproduces the stock scale.

`poll` (the v0 `Sensors::poll` around 0x9950) loops on the sensor's
`readEvents`; the observable rule tested here is that a call returns the
complete queued stream up to `count`, does not wait for `count` events when
the device has less ready, and waits (blocking read) when the queue is empty.
The replacement implements that with one blocking read per batch and a
zero-timeout `poll()` between reads.

## 7. `msensord` (not part of this component)

`system/bin/msensord` is a dead launcher for the legacy `msensor` platform
driver: it watches `/sys/bus/platform/drivers/msensor/daemon` and `daemon2`
and starts an init service named by their contents through `init.svc.%s`.
That platform driver is only registered with the ALSPS driver, which is
disabled on this board (`ct07_defconfig:227-231`), so the attributes never
appear and the program exits. It is not replaced by this component.

## 8. Device values and test world

Value that can differ between phones is run-time configuration in
`devices/ctyon-ct07/sensors/sensors.conf`; every key, type, default and how to
find it on a phone is documented in `CONFIG.md`. All reference CT07 values
(accelerometer event 2, hwmsen device/event 3, mir3da divisor 1000, status 2)
equal the platform defaults in `platform/mt6735-k3.18/sensors_kernel.h`, so
the file only carries comments. The HAL reads `accel_event_num` and
`enable_ignore_ms` from `/vendor/etc/mtkoss/sensors.conf`; the other keys seed
the test-world fixtures.

The test-world files in `devices/ctyon-ct07/sensors/` are:

* `fixtures/accelerometer.tmpl`: the `m_acc_misc` attributes, `accdevnum`, the
  character device and the accelerometer evdev stream. `accactive` contains
  `accel_divisor` (the mir3da value 1000).
* `fixtures/phonetree.tmpl`: the same plus the legacy hwmsen device and its
  input event (`CONFIG_MTK_SENSOR_SUPPORT=y`); the batch misc nodes are absent.
* `README.md`: how another phone finds its own values.

Kernel paths, event codes and layouts are not stored there; they are in
`platform/mt6735-k3.18/sensors_kernel.h`. Templates are rendered at build/test
time by `tests/mkfixtures.py` from the platform header and the device's
`sensors.conf`, so the ABI paths and device values appear in exactly one
place.

## 9. Deliberate differences

The replacement matches the stock binary on the tested events, return values,
sysfs writes and input bytes. These differences are intentional:

* **Positive divisor guard.** The stock `sscanf`s `accactive` straight into
  `mDiv` without checking it. A literal `0` in that attribute would divide by
  zero and publish `inf`/`nan`; the replacement applies the parsed divisor only
  when `div > 0`, keeping the constructor default 1 otherwise. On the phone
  the kernel reports 1000, so the output is unchanged. Reason: finite sensor
  data / data integrity.
* **No probing of unbuilt sensor drivers.** The stock HAL probes the legacy
  hwmsen stack and the whole `m_*_misc` family at open and on every fallback.
  On this kernel only the accelerometer and hwmsen devices exist; the
  replacement talks only to the accelerometer's `m_acc_misc` and evdev nodes.
  The control path, events, returns and writes on the accelerometer are
  identical. Reason: do not open/issue ioctls to absent or unused drivers.
* **Unmodelled sensors keep their stock fallback chains.** The stock HAL runs
  a per-sensor chain (own `m_*_misc` device, then the legacy hwmsen stack,
  then the common batch sensor) for every listed handle. The replacement
  serves only the accelerometer: `activate` returns 0, `batch`/`flush`
  return 0 with no writes, and `setDelay` returns -EINVAL for a listed
  non-accelerometer handle, where the stock chain in a world without that
  sensor measured -25 (both stock blobs, accelerometer fixture) and would
  write the sensor's own attributes in a world where it exists. On the CT07
  phone the stock module advertises only the accelerometer, so nothing is
  lost; on the M5c it advertises ten sensors and nine of them have no data
  path in the replacement (NOTES.md verdict "partly"). Reason: scope — the
  component replaces the accelerometer of the "sensor standard" interface.
* **The stock wake pipe is not modelled.** After `flush` the stock context
  writes one byte to an internal pipe that interrupts its own `poll`; the
  replacement's `poll` waits on the evdev fd directly, so no pipe is needed
  and no caller-visible behaviour changes (AUDIT.md).
* **No leak on repeated open.** The stock module keeps a poll-context pointer
  in `.bss 0x1f0d8` without clearing it, leaking it on a second open. The
  replacement frees its device in `close()` and does not retain the pointer.
  Reason: memory safety; no caller-visible behaviour changes on a normal HAL
  lifecycle.
* **Event-number fallback from configuration.** If the kernel's `accdevnum`
  attribute cannot be read the replacement uses `accel_event_num` (platform
  default 2) instead of failing open; an explicit `sensors.conf` key also
  overrides the attribute. When the attribute exists and no key is set, the
  replacement reads it exactly like the stock module.
* **Tunable enable window.** `enable_ignore_ms` in `sensors.conf` defaults to
  the stock 350 ms; without an override the window and return values are
  identical to the stock module.
* **Log text is not identical.** The replacement logs the control operations
  and errors it performs but does not reproduce every stock debug line or the
  probe messages of absent drivers. Log text is not part of the HAL ABI and is
  not compared by the differential test.

## 10. Build-time generated data and tests

`tools/sensors-extract.py` reads `sSensorList` from the user's stock
`sensors.<platform>.so` - named by `MTKOSS_sensors_STOCK_MODULE` in the
device's `BoardConfig.mk`, or found under `$MTKOSS_SYSROOT` in the tests - and
emits the sensor list used by the component; no vendor table or blob bytes are
committed. The test build uses the same extractor and generates the event
streams and fixtures under its output directory from the device's
`sensors.conf` and the platform defaults. No stock-run logs or traces are
committed.

`tests/run.sh <outdir>` builds the replacement with `MTKOSS_CONFIG_DIR`
pointing at a test directory containing `devices/<device>/sensors/*.conf`,
plus a second module compiled with an empty configuration directory, the
emulator, harness, answer probe, event streams and fixtures, then:

* checks the emulator's own answers (`tests/answers.c` against the kernel ABI:
  `ENOENT` for missing device paths, `EACCES` for read-only attributes, `fd`
  for writable ones, `write()` count, `access()` modes, `-ENOTTY` for an
  unmodelled ioctl, `POLLIN|POLLOUT|...` on text attributes, a real evdev
  pipe returning all queued bytes in one read and polling empty afterwards);
* runs the stock module and the replacement in seven cases: `still`, `oneaxis`,
  `moving`, `burst` (`count=8`, six queued samples), `gate` (poll inside the
  350 ms enable window), `phonetree` (accelerometer plus legacy hwmsen nodes),
  and `reenable` (off/on between still samples);
* compares every `sensors_event_t` field (including the int8 `status` and
  timestamp), return values, sysfs writes and the bytes consumed from the
  accelerometer evdev stream;
* runs the no-configuration module on the `still` world and checks that the
  platform defaults reproduce the stock module's events, return values, sysfs
  writes and consumed input bytes;
* verifies that the stock and replacement both produce no event inside the
  enable window and that the replacement writes the control attributes.

It exits non-zero on any difference. Log text and the stock's probes of
drivers this kernel does not build are excluded for the reasons in §9.

## 11. Unknowns

* The hwmsen data path (`HWM_IO_GET_SENSORS_DATA` on `/dev/hwmsensor` and its
  input event) is present on the phone but its return structure is not
  modelled; the emulator answers that ioctl ENOTTY while the kernel handles
  it (hwmsen_dev.c:1210, `HWM_IO_GET_SENSORS_DATA` =
  `_IOWR(0x91, 0x07, struct hwm_trans_data)`, hwmsensor.h:301) — see
  AUDIT.md. Only the accelerometer control path is compared in `phonetree`.
* `read()` on a fixture `chr` entry answers `EAGAIN`; a real misc device
  opened blocking would block. No test relies on that answer.
* A signal arriving during a blocking `readEvents` (the `-errno` path) is not
  exercised; tests end by an alarm after the queued samples are drained.
* The write-failure paths of `batch` are unknown: with `accdelay` or
  `accbatch` missing, the stock context falls back to the hwmsen chain and
  the return values were not measured (both kernels always build the
  attributes with `m_acc_misc`, accel.c:596-599, so the case needs a kernel
  without the accelerometer driver to settle it). The replacement ignores
  the write results, like the stock context ignores its setDelay result.
* How `sensors_poll_context_t` gates `readEvents` on the halfword at
  descriptor+0x7a (`0x985a`, `0x97c4`) was not measured; the observable
  `count=8`/`count=16` polling behaviour matches the stock module in the tests.
