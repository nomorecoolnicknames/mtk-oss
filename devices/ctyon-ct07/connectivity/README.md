# Ctyon CT07 connectivity values

The connectivity component builds once for the MT6735/MT6737 platform.
Kernel ABI values (nodes, ioctls, layouts), MediaTek framework property names,
Android AIDs, chip-family aliases, the SOC chip-id list, patch prefixes and the
default patch folder live in `platform/mt6735-k3.18/connectivity*.h`.  The only
run-time configuration key is documented in
`components/connectivity/CONFIG.md`; this phone uses the platform defaults, so
`connectivity.conf` has no active overrides.

Tables that exist only inside the stock binaries are not stored here: the
build extracts the loader's accepted chip-id list from the file named by
`MTKOSS_connectivity_WMT_LOADER` and the Bluetooth placeholder addresses from
the file named by `MTKOSS_connectivity_BT_LIB` in `BoardConfig.mk` (see
`components/connectivity/CONFIG.md`).  In the tests those two files come from
`$MTKOSS_SYSROOT/system/bin/wmt_loader` and
`$MTKOSS_SYSROOT/system/lib/libbluetooth_mtk.so`.

## Another phone

1. Point `MTKOSS_connectivity_WMT_LOADER` and `MTKOSS_connectivity_BT_LIB` at
   that phone's stock `system/bin/wmt_loader` and
   `system/lib/libbluetooth_mtk.so`.
2. Check the phone's `init.*.rc` for how `6620_launcher` is launched.  If it
   passes a `-p` folder different from `/etc/firmware` and you also want the
   launcher default to match, set `patch_folder` in
   `connectivity.conf`; otherwise leave the default.
3. Compare the phone's properties and kernel nodes against
   `platform/mt6735-k3.18/connectivity*.h`; nodes are listed with the kernel
   file and line that create them.  The differential tests under
   `components/connectivity/tests` compare against the stock binaries in
   `$MTKOSS_SYSROOT`.
