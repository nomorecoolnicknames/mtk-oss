# RIL configuration

## Run-time configuration

Per-phone values are read with `mtkoss_config_load("ril")` from
`/vendor/etc/mtkoss/ril.conf` (`$MTKOSS_CONFIG/ril/ril.conf` in a device tree,
or `devices/<vendor>-<device>/ril/ril.conf` for the test phones).  A missing
file or key gives the platform default in
`platform/mt6735-k3.18/ril_defaults.h`.  Keys are `key = value`, one per line;
`#` starts a comment, and integers accept decimal or `0x` hexadecimal.

A phone lists in its `ril.conf` only the keys whose value differs from the
platform default.  The reference phone in `devices/ctyon-ct07/ril/` uses the
defaults for every key.

## Keys

| Key | Type | Default | Meaning | How to find it on a phone |
|---|---|---|---|---|
| `channel_count` | int | `12` (`RIL_DEFAULT_CHANNEL_COUNT`) | Number of multiplexer channel nodes the RIL opens at start-up, in the order of the stock channel table.  The reference phone opens two six-node sets (`pttynoti`, `pttycmd1..4`, `atci1` and the `ptty2*` set); a single-set phone opens six. | Count the `/dev/radio/*` nodes `gsm0710muxd` creates on boot (`ls /dev/radio` or the multiplexer's init line) and match their order against the stock RIL's channel table.  Values above the stock table count are clamped to it. |
| `logical_modem_uuid` | string | `modem_sys1_ps1` (`RIL_DEFAULT_LOGICAL_MODEM_UUID`) | Logical-modem UUID placed in every `RIL_RadioCapability` response and in unsolicited response 1042. | Run `RIL_REQUEST_GET_RADIO_CAPABILITY` against the phone's stock `mtk-ril.so` (handler `0x317c8`, SPEC.md §16) or read the phone's radio HAL configuration; the uuid is the `logicalModemUuid` field of that reply. |
| `radio_capability_rat` | int (hex accepted) | `0x00014008` (`RIL_DEFAULT_RADIO_CAPABILITY_RAT`) | Radio-access-technology bitmask in the same `RIL_RadioCapability` reply and unsolicited response 1042 of the first slot. | Read the `rat` field of the stock RIL's `RIL_REQUEST_GET_RADIO_CAPABILITY` reply (SPEC.md §16), or the radio technology list in the phone's modem/radio configuration. |
| `logical_modem_uuid_sim2` | string | `modem_sys1_ps2` (`RIL_DEFAULT_LOGICAL_MODEM_UUID_SIM2`) | Same field as `logical_modem_uuid`, for the second SIM socket. | Ask `RIL_REQUEST_GET_RADIO_CAPABILITY` on the `rild2` socket of the stock RIL; the reference phone answers `modem_sys1_ps2` (the suffix is the slot number). |
| `radio_capability_rat_sim2` | int (hex accepted) | `0x00010000` (`RIL_DEFAULT_RADIO_CAPABILITY_RAT_SIM2`) | Same field as `radio_capability_rat`, for the second SIM socket. | Same request on `rild2`; the reference phone answers GSM only (`0x00010000`), which matches its modem default network mode `ro.telephony.default_network=9,1` (LTE/GSM/UMTS on slot 1, GSM on slot 2). |

## Build-time stock binary

The channel-node paths (`/dev/radio/*`) exist only inside the phone's stock
`system/lib/mtk-ril.so`; no table is committed.  At build time
`tools/ril-extract-stock.py` reads the path table from the file the device
names in `BoardConfig.mk`:

```make
MTKOSS_ril_STOCK_LIB := $(LOCAL_PATH)/proprietary/system/lib/mtk-ril.so
```

The script writes `ril_stock_generated.h` under
`$(TARGET_OUT_INTERMEDIATES)/MTKOSS/ril/`; it is never committed.  In the
differential tests the extractor falls back to
`$MTKOSS_SYSROOT/system/lib/mtk-ril.so` unless `MTKOSS_ril_STOCK_LIB` is set.
`MTKOSS_KERNEL_VERSION` is optional for the platform selection and defaults
to `3.18`.

## What is not a run-time key

Values shared by every phone of the MT6735 family are compiled in from
`platform/mt6735-k3.18/ril*.h`: the binder device and protocol version, CCCI
sysfs names and contents, CCMNI netdev name and socket ioctls, the rild
default device `/dev/ttyC0`, and the MediaTek framework property names
`persist.radio.ia` / `persist.radio.ia-apn` (with kernel citations in the
headers).  Which channel paths exist is data of the stock binary, handled by
the build-time extractor above, not a run-time key.
