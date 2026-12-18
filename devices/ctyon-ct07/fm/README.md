# Ctyon CT07 FM values

This phone is an MT6737T with a MediaTek 3.18 kernel, a 32-bit userspace and
an MT6625L combo chip whose FM part is driven as MT6627.  The files here hold
the phone-specific part of the FM replacement and its test world:

* `fm.conf` - run-time keys from `components/fm/CONFIG.md`; every value on
  this phone equals the MT6735 platform default, and the file lists them so
  another phone has a complete starting point.
* `test_world.conf` - the property value, `/dev/fm` chip-id answer and
  de-sense RSSI threshold the differential test shim serves
  (`components/fm/CONFIG.md`, "Test-world values").
* the tests read this phone's kernel tree from `$MTKOSS_KERNEL_SRC`
  (github.com/nomorecoolnicknames/android_kernel_ctyon_ct07, branch ct07-go-arm64) to locate `drivers/misc/mediatek/fmradio` and check the emulated kernel's
  answers against the source.

The stock `libfmcust.so` property/chip mapping table and de-sense channel
record table are not stored here: they exist only inside the phone's
`system/lib/libfmcust.so`, so `tools/fm-extract.py` reads them from
`$MTKOSS_SYSROOT` (or from `MTKOSS_fm_STOCK_LIB` in `BoardConfig.mk`) at
build/test time.  FM audio routing is not a device value here; see
`components/fm/AUDIO.md` for the request to the audio component.

## Another phone

1. Pull its `system/lib/libfmcust.so` and `system/lib/libfmjni.so` and point
   `MTKOSS_SYSROOT` at its system tree (or name the stock customer library in
   `BoardConfig.mk` as `MTKOSS_fm_STOCK_LIB`).  `tools/fm-extract.py` reads
   the property/chip table and de-sense records from its own
   `CUST_get_cfg`; check that the generated header lists its values.
2. Read its `getprop persist.mtk.wcn.combo.chipid` (or the WMT loader's
   property name from the stock `libfmcust.so` strings) and put the property
   name in `chipid_property` and the value in `test_world.conf` `chipid`.
3. Read the customer constants of its stock `libfmcust.so` (band, low/high
   band, seek space, scan limit, seek level, scan sort, short antenna
   support, RSSI threshold): these are the fields listed in
   `components/fm/CONFIG.md`; write a phone's overrides into its `fm.conf`.
4. Read its kernel defconfig and `/system/etc/fmr/mt6627_fm_cust.cfg` for
   the de-sense RSSI threshold (and `/proc/fm` / `/dev/fm` existence).  The
   FM node is created by `wmt_loader`'s module-init ioctl, not at boot;
   check `CONFIG_MTK_FM=y`, `CONFIG_MTK_FM_CHIP="MT6625_FM"` and that the
   `/dev/fm` permissions grant gid `media` (or the app's access rule).
5. Copy this directory, edit `fm.conf` and `fixtures/test_world.conf`,
   point `MTKOSS_KERNEL_SRC` at the phone's kernel, then run `components/fm/tests/run.sh`.  FM audio routing
   follows `components/fm/AUDIO.md` and the audio component's own tests.
