# Ctyon CT07 sensor values

This phone is an MT6737T with a MediaTek 3.18 kernel and a 32-bit userspace.
Its kernel defconfig builds only the mir3da accelerometer
(`CONFIG_MTK_MIR3DA=y`, `CONFIG_CUSTOM_KERNEL_ACCELEROMETER=y`,
`ct07_go_defconfig:225-226`; ALSPS, gyroscope and magnetometer are off at
`:227-231`) and the legacy hwmsen stack (`CONFIG_MTK_SENSOR_SUPPORT=y`,
`:184`).

Everything here is run-time configuration or test-world data:

* `sensors.conf` - this phone's values for the keys in
  `components/sensors/CONFIG.md`. All CT07 values equal the
  `platform/mt6735-k3.18/sensors_kernel.h` defaults, so the file only records
  that and sets no overrides.
* `fixtures/accelerometer.tmpl` and `fixtures/phonetree.tmpl` - which device
  nodes and attributes exist on this board. The paths themselves are kernel
  ABI and live in `platform/mt6735-k3.18/sensors_kernel.h`; the event numbers
  and initial divisor are filled from `sensors.conf` with the platform
  defaults as fallback.
* The one-entry `sensor_t` list is not stored here or in the component: it
  lives inside the stock `sensors.<platform>.so` and is generated from the
  module named by `MTKOSS_sensors_STOCK_MODULE` in `BoardConfig.mk` (or from
  `$MTKOSS_SYSROOT`) at build/test time by `tools/sensors-extract.py`.

## Another phone

1. Pull its `system/lib/hw/sensors.<platform>.so` and either point
   `MTKOSS_SYSROOT` at its system tree or name the file in `BoardConfig.mk`
   as `MTKOSS_sensors_STOCK_MODULE`; `tools/sensors-extract.py` reads
   `sSensorList` and emits `sensors_list.h` with every advertised sensor.
2. Read its kernel config and DTS for which sensor drivers are built and which
   misc/sysfs nodes they register. A board with different sensor classes needs
   that list considered before using this accelerometer-only replacement.
3. Read the board's `/sys/class/misc/m_acc_misc/accdevnum` and
   `/sys/class/misc/hwmsensor/hwmsensordevnum` (or its kernel probe order) and
   write `accel_event_num`, `hwmsen_devnum` and `hwmsen_event_num` in its
   `sensors.conf` only where they differ from the defaults in `CONFIG.md`.
4. `accactive` holds the vendor divisor from the accelerometer driver
   (`mir3da_cust.c:1602` reports 1000; `acc_show_active`, `accel.c:337-346`).
   Put a different value in `accel_divisor` for its test fixture, and the
   status value in `accel_status`, only if they differ from the defaults.
   `acc_data_report` supplies the input event codes in
   `platform/mt6735-k3.18/sensors_kernel.h`.
5. If its kernel has no `CONFIG_MTK_SENSOR_SUPPORT`, remove the hwmsen entries
   from `fixtures/phonetree.tmpl`; if a batch driver calls
   `batch_driver_add()`, add the `m_batch_misc` attributes and input event.
