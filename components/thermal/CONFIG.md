# thermal configuration

Per-phone values live in `/vendor/etc/mtkoss/thermal.conf` and are read with
`mtkoss_config_load("thermal")` (`common/config/mtkoss_config.h`). The file is
optional: a missing file or key gives the platform default in
`platform/mt6735-k3.18/thermal_kernel.h`. Lines are `key = value`; blanks around
key and value are dropped and later lines win.

## Keys

| key | type | platform default | meaning | how to find it on a phone |
|---|---|---|---|---|
| `wlan_iface` | string | `wlan0` (`THERMAL_DEFAULT_WLAN_IFACE`) | WLAN interface whose `/sys/class/net/<iface>/operstate` is checked before throttling (`SPEC.md` §4.4). The stock `bin/thermal` scans `wlan0..2`; this chooses the first name it should consider. | `ls /sys/class/net` and pick the `wlan*` interface the phone brings up. |
| `ccemni_iface` | string | `ccemni0` (`THERMAL_DEFAULT_CCEMNI_IFACE`) | CCCI network interface whose `operstate` is checked and which `ifc_set_throttle()` throttles (`SPEC.md` §4.4). The stock daemon scans `ccemni0..3`. | `ls /sys/class/net` and pick the `ccemni*` interface (the kernel creates the CCCI net devices). |
| `mdinfoex_thre` | string | `60000,62000,64000,` (`THERMAL_DEFAULT_MDINFOEX_THRE`) | Synthetic line read from `/proc/driver/thermal/mdm_mdinfoex_thre`: three comma-separated numbers with a trailing comma, as `mtk_ts_pa_thput.c:559` prints them (`SPEC.md` §4.1, §8). Used by the differential test fixture. | `cat /proc/driver/thermal/mdm_mdinfoex_thre` on a booted phone with the modem up. |

The reference phone's values are the platform defaults, so
`devices/ctyon-ct07/thermal/thermal.conf` only carries comments; another phone
writes only the keys that differ.

## Build-time data from the stock binary

The CCCI port table exists only inside the stock `bin/thermal`; it is never
committed. Name that file in the device's `BoardConfig.mk`:

```make
MTKOSS_thermal_CCCI_PORTS := $(LOCAL_PATH)/proprietary/system/bin/thermal
```

`tools/thermal-extract.py` reads it (or, for the emulation tests,
`$MTKOSS_SYSROOT/system/bin/thermal` when the variable is unset) and generates
`thermal_ccci_ports.h` under the build/test output directory. The component
itself does not ship a daemon that consumes the table; the test checks its
shape (`SPEC.md` §8).

## Optional kernel nodes

Which `/proc/driver/thermal/*_pid` files exist is a kernel configuration
property, not a run-time key: `clsd_pid` and `clwmt_pid` come from
`CONFIG_THERMAL`/`CONFIG_MTK_COMBO_WIFI`, the `mdm_*` attributes from
`CONFIG_MTK_THERMAL_PA_VIA_ATCMD`, and the mutt/3G/amddulthro pid files are
absent from the MT6735 build (`platform/mt6735-k3.18/thermal_kernel.h` and
`devices/ctyon-ct07/thermal/README.md`).
