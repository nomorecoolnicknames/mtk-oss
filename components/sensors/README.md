# sensors

Open replacement for MediaTek's generic sensors HAL
(`sensors.<platform>.so`) on MT6735/MT6737 phones with the 3.18 kernel. On
the reference phone the only sensor driver built is the mir3da accelerometer,
so this component implements the accelerometer through the `m_acc_misc` sysfs
attributes and its evdev input device.

- `SPEC.md` — the stock module's interface, kernel ABI, data path, deliberate
  differences and unknowns.
- `CONFIG.md` — the per-phone `sensors.conf` keys and the build-time
  `BoardConfig.mk` variable.
- `sensors.c` — the replacement (module API 1, HAL API 0, device API 1.0).
- `tests/` — differential tests: `run.sh` builds everything and compares the
  stock binary with this source over the same emulated kernel.

Kernel ABI values and platform defaults are in
`platform/mt6735-k3.18/sensors_kernel.h`; phone configuration and test
fixtures are in `devices/<vendor>-<device>/sensors/`. The advertised
`sensor_t` list is extracted from the user's own stock
`sensors.<platform>.so` by `tools/sensors-extract.py` at build/test time; no
vendor table is stored in this repository.

## Enable

Add the component to the device's component list and include the common make
file:

```make
# device.mk
MTKOSS_COMPONENTS += sensors
```

`components/sensors/component.mk` supplies `MTKOSS_sensors_PACKAGES`
(`sensors.$(MTKOSS_PLATFORM)`) and `MTKOSS_sensors_REPLACES`
(`lib/hw/sensors.$(MTKOSS_PLATFORM).so`) to `mtk-oss.mk`, so the device does
not list the module or drop the stock file by hand. The module links only
AOSP `liblog` and the static `libmtkoss_config`; it has no dependency on
another mtk-oss component.

The extractor needs the phone's stock `sensors.<platform>.so`. Name it in
`BoardConfig.mk` as `MTKOSS_sensors_STOCK_MODULE` (or keep `MTKOSS_SYSROOT`
pointing at the phone system tree, which is the fallback). Per-phone values
such as the input event numbers go in `devices/<vendor>-<device>/sensors/
sensors.conf` (installed to `/vendor/etc/mtkoss/sensors.conf` when
`MTKOSS_CONFIG` names the device config directory); every key and its default
is in `CONFIG.md`. A phone whose values match the platform defaults needs only
comments in `sensors.conf`.

## Test

```sh
export MTKOSS_TREE=/path/to/android11-tree
export MTKOSS_OUT=/path/to/out
export MTKOSS_SYSROOT=/path/to/phone-root
export MTKOSS_PLATFORM=mt6737t
source tools/emu/env.sh
components/sensors/tests/run.sh /tmp/sensors-test
```

`tests/run.sh <outdir>` builds the replacement and every test artifact, checks
the emulator's answers against the kernel ABI, runs the stock module and the
replacement over the same virtual sensor stack and event streams, and exits
non-zero on any difference. The replacement is compiled with the configuration
path pointing at a test directory containing `devices/${MTKOSS_DEVICE}/
sensors/*.conf`, and a no-configuration module built with an empty directory
is checked against the stock module to prove the platform defaults reproduce
the reference phone's behaviour. Logs and traces stay under `<outdir>`.

## Known differences and unknowns

- The replacement does not probe absent/unused sensor drivers, does not
  implement `batch`/`flush` (API 1.0 never calls them), does not reproduce the
  stock module's leak on a second open, and guards a zero divisor from
  `accactive`; all are listed in `SPEC.md` §9.
- The stock module and this replacement advertise API 1.0, while Android 11's
  `sensors@1.0-impl` requires API ≥ 1.3; the current image ships no sensors
  service, so neither is loaded until a service and version bump are added
  (`SPEC.md` §3, §11).
- The hwmsen data path (ioctl on `/dev/hwmsensor`), a signal during a blocking
  read, and `batch`/`flush` return values are not differential-tested; see
  `SPEC.md` §11.
