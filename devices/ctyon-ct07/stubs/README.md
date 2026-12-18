# Ctyon CT07 stub-library values and test world

This phone is an MT6737T with a MediaTek 3.18 kernel and a 32-bit userspace.
Its kernel defconfig sets `CONFIG_MTK_AEE_FEATURE=y`
(`ct07_go_defconfig:277`), which builds the AED driver (the `MTK_AEE_AED`
option defaults to `y`, `aee/Kconfig:12-14`), so the misc devices `/dev/aed0`
and `/dev/aed1` and the `/proc/aed` entries exist. `CONFIG_MTK_AEE_MRDUMP`
is a bool that defaults to `n` (`aee/Kconfig:40-42`) and is not set in the
defconfig, so the `mrdump` module and `/sys/module/mrdump/version` do not
exist. `CONFIG_MTK_BOOT` defaults to `y`, so the boot-mode attribute exists
and reads `0` (normal boot). The kernel sets `CONFIG_ANDROID_BINDER_IPC=y`
and `CONFIG_ANDROID_BINDER_DEVICES="binder,hwbinder,vndbinder"`
(`ct07_go_defconfig:421-422`), so `/dev/binder` exists on the phone; binder
IPC is not modelled by the emulator test.

Everything here is run-time configuration or test-world data:

* `stubs.conf` - this phone's values for the keys in
  `components/stubs/CONFIG.md`. Both CT07 values equal the
  `platform/mt6735-k3.18/stubs_kernel.h` defaults, so the file only records
  that and sets no overrides.
* `fixtures/phone.tmpl` - the kernel nodes of this board for the library
  test, rendered with the platform ABI paths.
* `fixtures/daemons.tmpl` - the two kernel nodes the dead daemons
  (`batterywarning` and `spm_loader`, see `components/stubs/REMOVED.md`)
  open.
* The imported-symbol tables are not stored here or in the component: they
  live inside the phone's own binaries and are generated from
  `$MTKOSS_SYSROOT` at test time by `tools/stubs-extract.py`.

## Another phone

1. Point `MTKOSS_SYSROOT` at its system tree so `tools/stubs-extract.py`
   computes the symbols its binaries import from `libaed.so`, `libmrdump.so`
   and `libperfservicenative.so`. If a library exports a symbol the image
   imports that our stub does not, add it before shipping the stub.
2. Read its kernel defconfig for `CONFIG_MTK_AEE_FEATURE`,
   `CONFIG_MTK_AEE_AED`, `CONFIG_MTK_AEE_IPANIC`, `CONFIG_MTK_AEE_MRDUMP`
   and `CONFIG_MTK_BOOT`, then check with a root shell for `/dev/aed0`,
   `/dev/aed1`, `/proc/aed/current-ee-coredump`,
   `/proc/aed/reboot-reason`, `/sys/module/mrdump/version` and
   `/sys/class/BOOT/BOOT/boot/boot_mode`. Put the nodes it has in its
   `fixtures/phone.tmpl`; a phone with `CONFIG_MTK_AEE_MRDUMP=y` has
   `/sys/module/mrdump/version` (contents `MRDUMP04\n`) and the
   `/sys/module/mrdump/parameters/*` attributes.
3. Check `/dev/binder`; `CONFIG_ANDROID_BINDER_DEVICES` names the binder misc
   devices (`drivers/staging/android/binder.c:144,5843-5851,5921-5922`).
   The emulator does not model binder transactions, so stock
   `libperfservicenative` cannot be exercised there.
4. Run `getprop persist.mtk.aee.mode` on the phone. The stock
   `aee_get_mode()` reads that property (default `"0"`) and maps it; on CT07
   it is unset and the measured answer is 4. Set `aee_mode` in `stubs.conf`
   if the property is set and the stock returns another value (measure the
   stock library on that phone or inspect its mapping). `aee_customer_built`
   is also measured on the stock library and defaults to 1.
5. Read the phone's kernel config for `CONFIG_MTK_SMART_BATTERY` and
   `CONFIG_ARCH_MT6735` before using `fixtures/daemons.tmpl`: the
   `BatteryNotify` attribute exists with the battery driver
   (`battery_common.c:4495,4702`) and `/dev/spm` exists on an MT6735-family
   SPM v1 build (`base/power/Makefile:14`, `spm_v1/mt_spm.c:671-705`).
