# sensors configuration

The sensors HAL reads per-phone values at run time from
`/vendor/etc/mtkoss/sensors.conf` (installed by `mtk-oss.mk` from the device's
`MTKOSS_CONFIG` tree with `mtkoss_config_load("sensors")`). A missing file or
key gives the platform default in `platform/mt6735-k3.18/sensors_kernel.h`.
The reference Ctyon CT07 values all equal those defaults, so its
`devices/ctyon-ct07/sensors/sensors.conf` only documents that.

## Runtime keys

| key | type | default | meaning | how to find it on a phone |
|---|---|---|---|---|
| `accel_event_num` | int | `2` (`SENSORS_DEFAULT_ACCEL_EVENT_NUM`) | Input event number for `/dev/input/event<N>`. Normally the HAL reads `/sys/class/misc/m_acc_misc/accdevnum`; an explicit key overrides that attribute, and the default is used if the attribute is unreadable. | `cat /sys/class/misc/m_acc_misc/accdevnum` after boot; the kernel prints the registered input device number (`accel.c:390-402`). |
| `enable_ignore_ms` | int | `350` | Time in milliseconds after `activate(1)` during which samples are dropped (the stock HAL's 350 ms start-up window, `SPEC.md` §5). | Match the stock module's behaviour; its constant is 350 ms. Lower only if a phone's framework expects samples sooner. |

## Values used by the differential test fixtures

The HAL itself takes the divisor and status from the kernel (`accactive` and
the input stream), and does not probe the legacy hwmsen nodes. These keys let
the test world model a phone when its kernel driver or probe order differs;
`tests/mkfixtures.py` and `tests/mkevents.py` read them from the device's
`sensors.conf` and fall back to the same platform defaults.

| key | type | default | meaning | how to find it on a phone |
|---|---|---|---|---|
| `hwmsen_devnum` | int | `3` (`SENSORS_DEFAULT_HWMSEN_DEVNUM`) | Event number printed by `hwmsensor/hwmsensordevnum` for the test `phonetree` fixture. | `cat /sys/class/misc/hwmsensor/hwmsensordevnum` (`hwmsen_dev.c:987`). |
| `hwmsen_event_num` | int | `3` (`SENSORS_DEFAULT_HWMSEN_EVENT_NUM`) | Input event number of the legacy hwmsen input device in the test `phonetree` fixture. | Kernel probe order; the hwmsen device registers after the accelerometer on this board (`hwmsen_dev.c:1293-1303`). |
| `accel_divisor` | int | `1000` (`SENSORS_ACC_DIVISOR`) | Initial text in the test fixture's `accactive` attribute. | `cat /sys/class/misc/m_acc_misc/accactive`; the driver reports `vender_div` (`accel.c:337-346`, e.g. `mir3da_cust.c:1602` for mir3da). |
| `accel_status` | int | `2` (`SENSORS_ACC_STATUS_MEDIUM`) | Status byte the test event stream reports on `ABS_WHEEL`. | The driver's `SENSOR_STATUS_ACCURACY_*` value (`mir3da_cust.c:1435`, `hwmsen_dev.h:25`). |

## Build-time variable (`BoardConfig.mk`)

The advertised `sensor_t` list exists only inside the phone's stock HAL and is
generated at build time by `tools/sensors-extract.py`. The device names the
stock module in `BoardConfig.mk`:

```make
MTKOSS_sensors_STOCK_MODULE := $(LOCAL_PATH)/proprietary/system/lib/hw/sensors.$(TARGET_BOARD_PLATFORM).so
```

If the variable is unset, `components/sensors/Android.mk` falls back to
`$(MTKOSS_SYSROOT)/system/lib/hw/sensors.$(TARGET_BOARD_PLATFORM).so`. The
generated `sensors_list.h` is written to the build intermediates and is never
committed.
