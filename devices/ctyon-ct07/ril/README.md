# RIL values for the Ctyon CT07

This phone is an MT6737T with a MediaTek 3.18 kernel, a 32-bit userspace and
one modem (MD1).  The files here hold the phone-specific part of the RIL
replacement and its test world:

* `ril.conf` - run-time keys from `components/ril/CONFIG.md`; every key on
  this phone uses the MT6735 platform default.
* `props.txt` - the Android property table the test shim serves while both the
  stock RIL and the replacement run.  It contains the properties the device
  build sets and those the modem daemons publish before `rild` starts.

The channel node paths are not stored here: they exist inside the phone's
stock `mtk-ril.so`, so `tools/ril-extract-stock.py` reads them from the stock
binary at build or test time (named by `MTKOSS_ril_STOCK_LIB` in
`BoardConfig.mk`, or `$MTKOSS_SYSROOT/system/lib/mtk-ril.so` in the tests).
This directory holds no C headers; the component includes only `platform/` and
`common/config/` headers.

## Another phone

1. Pull its `system/lib/mtk-ril.so` and expose its system tree as
   `MTKOSS_SYSROOT` (or point `MTKOSS_ril_STOCK_LIB` at the file);
   `tools/ril-extract-stock.py` reads the `/dev/radio/*` channel table from
   that binary.
2. Put only the values that differ from the platform defaults into the
   phone's `ril.conf` (see `components/ril/CONFIG.md`): `channel_count` is the
   number of nodes its `gsm0710muxd` creates (two sets of six on CT07),
   `logical_modem_uuid` and `radio_capability_rat` come from the stock RIL's
   radio-capability reply or radio HAL configuration.
3. Copy the phone's build properties and the boot-time properties its modem
   daemons publish into a `props.txt` test fixture; the MediaTek property
   names read by `getIaCache()` are shared family values in
   `platform/mt6735-k3.18/ril_framework.h`.
4. Check `init.*.rc` for the `rild`/`rild2`/`rild-debug` sockets and the
   `/dev/radio` ownership; no other RIL-specific nodes exist on this family.
