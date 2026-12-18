# Ctyon CT07 fuel-gauge values

This directory holds the Ctyon CT07's run-time fuel-gauge configuration and
its test fixture:

- `fgauge.conf` lists only the keys that differ from the MT6735 platform
  defaults in `platform/mt6735-k3.18/fgauge_kernel.h`. On CT07 that is
  `kmsg_writable = true`; `has_netlink_fgd` and `has_daemon_attrs` stay at
  their defaults (`false`) because `ct07_go_defconfig:330` sets
  `CONFIG_MTK_SMART_BATTERY=y` and leaves `CONFIG_MTK_HAFG_20` unset, so
  `battery_meter_fg_20.c` is not built.
- `fixtures/phone.tmpl` is the emulated device tree the differential tests
  use. It is rendered from the platform ABI and `fgauge.conf` (or the platform
  defaults when no configuration file is present).

All keys, their defaults and how to find their values on a phone are
documented in `components/fgauge/CONFIG.md`.

How to find the same values on another phone:

- **Kernel configuration**: read the phone's `arch/arm/configs/<defconfig>` or
  `arch/arm64/configs/<defconfig>` and `drivers/power/mediatek/Makefile:7-11`.
  `CONFIG_MTK_HAFG_20=y` builds `battery_meter_fg_20.c`, whose probe creates
  the `NETLINK_FGD` socket (`battery_meter_fg_20.c:4298`) and the
  `FG_daemon_log_level` / `FG_daemon_disable` attributes (`:3205-3206`). If
  that option is set, then `has_netlink_fgd` and `has_daemon_attrs` are
  `true`, the stock pair is live and this no-op replacement must not be used.
- **`/dev/kmsg` permissions**: read the phone's `init.*.rc` and
  `ueventd.*.rc` for `chmod`/`chown` on `/dev/kmsg` and for the `fuelgauged`
  service's uid. The kernel creates `/dev/kmsg` 0644 root:root
  (`drivers/char/mem.c:842`); set `kmsg_writable = true` only if the service
  can write it.
- **Init wiring**: read the phone's `rootdir/init.*.rc` for the `fuelgauged`
  service, the `on charger` trigger and any writes to
  `/sys/devices/platform/battery_meter/FG_daemon_log_level` or
  `FG_daemon_disable`. Those writes fail with `ENOENT` when HAFG_20 is not
  built.
- **Stock library**: the phone's `system/lib/libfgauge.so` is read at test time
  (or from `MTKOSS_fgauge_STOCK_LIB` at build time) by
  `tools/fgauge-extract.py`; nothing from it is stored here.

Copy this directory for another phone, edit `fgauge.conf` and the fixture
template, and run `components/fgauge/tests/run.sh`.
