# NVRAM values for the Ctyon CT07

This phone is an MT6737T with a MediaTek 3.18 kernel and a 32-bit userspace.
The files here are the phone's run-time configuration and the test-world
fixtures:

* `nvram.conf` - keys that differ from the MT6735 platform defaults
  (`components/nvram/CONFIG.md`).  This phone sets `sensor_nodes` because its
  kernel builds only the mir3da accelerometer node.
* `fixtures/testworld.env` - partition sizes and the fstab fixture name for the
  NVRAM differential tests.  The test world also reads `nvram.conf`.
* `fixtures/fstab.mt6735` - the fstab the stock library parses from
  `/data/nvram/fstab.<ro.hardware>`; it maps `/nvram`, `/misc`, `/proinfo` and
  `/nvdata` to `mmcblk0p2`, `p6`, `p1` and `p18`.

The userspace mount points and `/data/nvram` layout are platform values in
`platform/mt6735-k3.18/nvram_platform.h`.  The NVRAM record table and its
default bytes live only inside the phone's stock `libcustom_nvram.so` and are
generated at build/test time by `tools/nvram-extract-defaults.py` from
`$MTKOSS_SYSROOT` (or `MTKOSS_nvram_STOCK_LIB` in BoardConfig.mk).

## Another phone

1. Copy `nvram.conf` and list only the keys that differ from the platform
   defaults in `components/nvram/CONFIG.md` (for example `sensor_nodes`).
2. Pull `system/lib/libcustom_nvram.so` from that phone's root filesystem and
   point `MTKOSS_SYSROOT` (tests) or `MTKOSS_nvram_STOCK_LIB` (build) at it.
   The extractor reads the 49-entry common table, 25-entry custom table,
   default blobs and BT defaults straight from that binary.
3. Copy its `/data/nvram/fstab.<ro.hardware>` (or the partition table from
   `/proc/dumchar_info`) into the device's fixtures and set the partition sizes
   and fstab name in `fixtures/testworld.env`.
4. Check its kernel defconfig and DTS for the sensor nodes
   (`/dev/gsensor`, `/dev/gyroscope`, `/dev/als_ps`) and set `sensor_nodes`.
   Here `ct07_go_defconfig:225-229` enables only the mir3da accelerometer
   (`/dev/gsensor`).
5. Read `getprop persist.mtk.wcn.combo.chipid`, `getprop ro.hardware` and
   `/sys/class/BOOT/BOOT/boot/boot_mode` on the phone for the remaining
   `nvram.conf` keys.
