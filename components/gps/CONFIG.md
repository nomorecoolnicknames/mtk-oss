# GPS configuration

The GPS HAL is built once for the MT6735/MT6737 platform family. Values that
can differ between phones are read at run time from
`/vendor/etc/mtkoss/gps.conf` with `mtkoss_config_load("gps")`; a missing file
or key gives the platform default in
`platform/mt6735-k3.18/gps_defaults.h` (which uses the protocol defaults in
`gps_mnld.h`). The syntax is `key = value`, one key per line; `#` starts a
comment; keys are case-sensitive and later lines win
(`common/config/mtkoss_config.h`). Paths may be absolute.

Only keys whose phone value differs from the default need to be written.
`devices/ctyon-ct07/gps/gps.conf` therefore contains only comments: every
value on the reference phone equals the platform default.  `mtk-oss.mk` copies
`$(MTKOSS_CONFIG)/gps/*.conf` to `/vendor/etc/mtkoss/`; absent
`MTKOSS_CONFIG` it uses `devices/$(MTKOSS_DEVICE)/gps/`.

## Runtime keys

| Key | Type | Default | Meaning | How to find it on a phone |
|---|---|---|---|---|
| `mnld_control_socket` | string (path) | `/data/gps_mnl/hal2mnld` | Filesystem AF_UNIX datagram socket the HAL sends commands to; `mnld` binds it (SPEC.md §4.1, §5.1). A missing mnld leaves the HAL without fixes. | `strings system/lib/hw/gps.<platform>.so` and `strings system/xbin/mnld` contain both `/data/gps_mnl/` names; check the init service for `mkdir /data/gps_mnl` and mnld's bind path. |
| `mnld_event_socket` | string (path) | `/data/gps_mnl/mnld2hal` | Datagram socket the HAL unlinks, binds, chmods 0660 and chowns to `inet_gid`; mnld sends its messages here (SPEC.md §4.1, §5.2). | Same as `mnld_control_socket`; the HAL binds this side, so the path is in the HAL's string table. |
| `codec_socket` | string (path) | `/data/misc/codec_sock` | Stream listening socket the HAL binds with mode 0770 and `inet_gid`; commands 1 and 2 are a debug/codec side channel (SPEC.md §4.1, §4.3). | `strings system/lib/hw/gps.<platform>.so`; peer consumer is closed and the path is fixed in the stock HAL. |
| `location_file` | string (path) | `/data/misc/gps/LOCATION.DAT` | 32-byte location record written by `inject_location` and the NMEA fix path, read and replayed as message `0x47` on mnld request `0x49` (SPEC.md §4.2, §5.2). | `strings` of the stock HAL; `ls -l /data/misc/gps` on the phone; the directory is created by init as 0770 gps:system. |
| `gps_conf_file` | string (path) | `/data/misc/gps.conf` | Optional key/value file read at init for `GNSS_MODE`; only used by the stock HAL's mode bookkeeping, not sent to mnld (SPEC.md §4.2). | `strings` of the stock HAL; the file is optional and normally absent on the reference phone. |
| `epo_file` | string (path) | `/data/misc/gps/EPOHAL.DAT` | EPO-helper file unlinked when mnld answers `0x36` (EPO update ok) and both internal EPO flags are zero (SPEC.md §5.2). EPO downloading itself is not implemented. | `strings system/lib/hw/gps.<platform>.so`; `ls /data/misc/gps` after an EPO update. |
| `inet_gid` | integer | `3003` (`AID_INET`) | Group id passed to `chown` for `mnld_event_socket` and `codec_socket`; an Android constant, configurable for unusual privilege layouts (SPEC.md §4.1). | `grep AID_INET system/core/libcutils/include/private/android_filesystem_config.h` in the Android tree; `id` / init service groups on the phone. |
| `chipid_poll_count` | integer | `21` | Number of `property_get` attempts for the combo-chip id during `init` before giving up on the known-chip check (SPEC.md §3.1). | Disassemble the init property loop in the stock HAL, or observe how long init waits when the property is not set. |
| `chipid_poll_interval_ms` | integer | `200` | Milliseconds slept between those attempts. | Same as `chipid_poll_count`; the stock loop's usleep argument. |
| `chipid_min_length` | integer | `5` | The loop stops and compares against the chip table only when the returned property length is greater than this value; `0x6735` has length 6 on a real property service (SPEC.md §3.1). | Same disassembly of the stock property loop; `getprop persist.mtk.wcn.combo.chipid` shows the value and length. |

## Values that are not run-time keys

The device node `/dev/gps`, kernel buffer and read/poll/ioctl behaviour are in
`platform/mt6735-k3.18/gps_kernel.h` (kernel citations in the comments). The
mnld message ids, encodings, payload sizes and default endpoints are in
`platform/mt6735-k3.18/gps_mnld.h`. The MediaTek framework property names
`persist.mtk.wcn.combo.chipid`, `persist.radio.mnl.prop` (byte 6 enables the
`0x40` location forward), `debug.gpsdbglog.enable`, and the `GNSS_MODE` key are
in `platform/mt6735-k3.18/gps_framework.h`. NMEA parser constants and the
legacy `GnssSvStatus.size = 0x1808` are in
`platform/mt6735-k3.18/gps_nmea.h`.

## Build-time table from the phone's stock binary

One table exists only inside the closed `system/lib/hw/gps.<platform>.so`: the
list of combo-chip property values the stock HAL accepts. It is never
committed. `tools/gps-extract.py` finds the `property_get` loop, resolves the
`strcmp` arguments via the PLT and PC-relative literals, and generates
`gps_stock_generated.h` (`gps_stock_chipid_table[]`,
`GPS_STOCK_CHIPID_COUNT`) into the build/test output directory.

A device names its stock HAL in `BoardConfig.mk`:

```make
MTKOSS_gps_STOCK_MODULE := $(LOCAL_PATH)/proprietary/system/lib/hw/gps.$(TARGET_BOARD_PLATFORM).so
```

If the variable is unset, `components/gps/Android.mk` falls back to
`$(MTKOSS_SYSROOT)/system/lib/hw/gps.$(TARGET_BOARD_PLATFORM).so`. If neither
is available the module is skipped quietly, so the build never stops for a
missing stock input. The tests always extract from the stock module under
`$MTKOSS_SYSROOT` (unless `MTKOSS_gps_STOCK_MODULE` is exported).

## Test-world values

The differential shim in `components/gps/tests/sim.c` models the emulated
answers, not run-time configuration:

| Item | Reference value | Source |
|---|---|---|
| `/dev/gps` | pipe; `open(O_RDONLY)` returns a read end; nonblocking empty read gives `EAGAIN`; written NMEA is drained on read | kernel `drivers/misc/mediatek/connectivity/gps/gps.c:777-840` |
| `persist.mtk.wcn.combo.chipid` | `0x6735`, return length **6** (strlen) | `system/core/libcutils/properties.cpp:114-124` returns `__system_property_get` length; WMT publishes this value on the reference phone |
| `persist.radio.mnl.prop` | `000`, return length 3 | test value; byte 6 of the value is NUL, so the stock `byte - '0' != 0` rule still sends `0x40` (SPEC.md §5.4) |
| data paths | `/data/gps_mnl/*`, `/data/misc/gps/*`, `/data/misc/codec_sock` redirected into a per-run directory | init creates `/data/gps_mnl` and `/data/misc/gps`; tests cannot write `/data` unprivileged |
| kernel source | `$MTKOSS_KERNEL_SRC` (the phone kernel tree); override with `KERNEL_GPS_SRC` | used by `tests/run.sh check_world` |
