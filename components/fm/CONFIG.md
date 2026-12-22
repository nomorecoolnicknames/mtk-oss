# FM configuration

Per-phone customer values are read at run time by `libfmcust.so` with
`mtkoss_config_load("fm")` from `/vendor/etc/mtkoss/fm.conf` (or from the
directory compiled in with `-DMTKOSS_CONFIG_DIR=...` in tests).  A missing
file or key gives the platform default in
`platform/mt6735-k3.18/fm_defaults.h`.  Keys are `key = value`, one per line;
integers accept decimal or `0x` hexadecimal and booleans accept
`1`/`true`/`yes`/`on` and `0`/`false`/`no`/`off`.

The reference phone's file is `devices/ctyon-ct07/fm/fm.conf`; its values
equal the platform defaults.

## Runtime keys

| Key | Type | Default | Meaning | How to find it on a phone |
|---|---|---|---|---|
| `chipid_property` | string | `persist.mtk.wcn.combo.chipid` | Android property whose value selects the FM chip through the stock property table (e.g. `0x0321` -> `0x6627`). | `getprop \| grep -i 'wcn\|chipid'` on the booted phone; the stock `libfmcust.so` string table contains the property name too. |
| `band` | int | stock library | Customer band code used in every power-up/tune/seek ioctl: `1` UE 87.5–108 MHz, `2` Japan 76–90 MHz, `3` Japan wide 76–108 MHz, `4` special. | Read the stock `libfmcust.so` constant (`CUST_get_cfg`) or the phone's region; the kernel accepts the codes in `inc/fm_config.h:11-16`. |
| `low_band` | int | stock library | Low band edge in 10 kHz units; `FMR_pwr_up` rejects frequencies outside this range without any ioctl. | Stock `libfmcust.so` `CUST_cfg_ds.low_band`; legal values are 8750 for UE/JapanW, 7600 for Japan. |
| `high_band` | int | stock library | High band edge in 10 kHz units. | Stock `libfmcust.so` `CUST_cfg_ds.high_band`; 10800 for UE/JapanW, 9000 for Japan. |
| `seek_space` | int | stock library | Stock customer field `seek_space`; the JNI policy maps `5` to 50 kHz, `2` to 200 kHz, anything else (including stock `1`) to 100 kHz. | Stock `libfmcust.so` `CUST_cfg_ds.seek_space`. |
| `max_scan_num` | int | stock library | Customer scan channel limit exposed in `CUST_cfg_ds` (the stock JNI scans the whole band). | Stock `libfmcust.so` `CUST_cfg_ds.max_scan_num`. |
| `seek_lev` | int | stock library | Seek threshold field reported in `CUST_cfg_ds.seek_lev`. | Stock `libfmcust.so` `CUST_cfg_ds.seek_lev`. |
| `scan_sort` | int | stock library | Customer scan sort mode: `0` none, `1` ascending RSSI, `2` descending RSSI. | Stock `libfmcust.so` `CUST_cfg_ds.scan_sort`; the reference phone uses none. |
| `short_ana_sup` | bool | stock library | Whether `switchAntenna` is allowed to issue `FM_IOCTL_ANA_SWITCH`; when false the JNI returns `-ERR_UNSUPT_SHORTANA` without an ioctl. | Stock `libfmcust.so` `CUST_cfg_ds.short_ana_sup`; the reference chip supports the short-antenna switch. |
| `rssi_th_l2` | int | stock library | Short-antenna RSSI threshold field reported in `CUST_cfg_ds.rssi_th_l2`. | Stock `libfmcust.so` `CUST_cfg_ds.rssi_th_l2`. |

## Build-time stock tables

A default of "stock library" is the constant the phone's own `CUST_get_cfg`
stores; the build reads it, so the key is needed only to change it. The CT07
and the Meizu M5c differ in one: `short_ana_sup` is 1 on the CT07 and 0 on the
M5c.

Two more tables exist only inside the phone's stock `system/lib/libfmcust.so`:
the 16-row `persist.mtk.wcn.combo.chipid` value -> FM chip-id mapping, and
the severe de-sense channel records (`9600/-107`, `10400/-107`,
`10750/-224` on the reference phone).  `tools/fm-extract.py` disassembles the
stock `CUST_get_cfg` and reads the data records, emitting
`fm_stock_generated.h` under the build/test output directory; neither table
is committed.  A device names its stock library in `BoardConfig.mk`:

```make
MTKOSS_fm_STOCK_LIB := $(LOCAL_PATH)/proprietary/system/lib/libfmcust.so
```

If `MTKOSS_fm_STOCK_LIB` is unset, `components/fm/Android.mk` falls back to
`$(MTKOSS_SYSROOT)/system/lib/libfmcust.so`; the tests always read the stock
library from `$MTKOSS_SYSROOT`.  The generated header requires the
`struct fm_fake_channel` layout from `components/fm/src/fm_cust.h`.

## Test-world values (`test_world.conf`)

`devices/ctyon-ct07/fm/fixtures/test_world.conf` holds the values the emulated
`/dev/fm` shim serves in the differential tests, not configuration read by
the replacement:

| Key | Reference value | Where it comes from |
|---|---|---|
| `chipid` | `0x0321` | Property value the WMT loader/launcher publishes on this phone; maps to FM chip `0x6627`. |
| `fm_chip_id` | `0x6627` | `FM_IOCTL_GETCHIPID` answer; kernel `fm_open()` maps the family WMT chip ids to `0x6627` (`fm_main.c:271-279`). |
| `desense_rssi_th` | `-240` | `/system/etc/fmr/mt6627_fm_cust.cfg` `FM_RX_DESENSE_RSSI_MT6627` overriding the compiled default `-258` (`mt6627_fm_cust_cfg.h:35`). |

## What is not a run-time key

Kernel ABI values (nodes `/dev/fm` and `/proc/fm`, ioctl numbers, structure
layouts, RDS event bits and the de-sense frequency list) are in
`platform/mt6735-k3.18/fm_kernel.h`; the values shared by the MT6735 family
are compiled from there.  The node `/dev/fm` exists only after `wmt_loader`
issues its module-init ioctl; this component does not create it.
