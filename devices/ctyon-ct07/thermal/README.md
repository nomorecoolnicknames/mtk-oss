# Ctyon CT07 thermal values

This phone is an MT6737T with a MediaTek 3.18 kernel and a 32-bit userspace.
The kernel config enables `CONFIG_THERMAL=y` (`ct07_go_defconfig:335`),
`CONFIG_MTK_THERMAL_PA_VIA_ATCMD=y` (`:278`) and `CONFIG_MTK_COMBO_WIFI=y`
(`:263`) with `CONFIG_MTK_PLATFORM="mt6735"` (`:178`).

Nodes the kernel creates on this board:

* `/proc/driver/thermal/clsd_pid` - `mtk_cooler_shutdown.c:374`;
* `/proc/driver/thermal/clwmt_pid` - `mtk_ts_wmt.c:1688`;
* `/proc/driver/thermal/mdm_sw`, `mdm_value`, `mdm_timeout`, `mdm_mdinfo`,
  `mdm_mdinfoex`, `mdm_mdinfoex_thre` - `mtk_ts_pa_thput.c:536-559`.

Nodes the stock programs look for but this kernel does not create:

* `clmutt_tm_pid` and `clmutt_tmd_pid` are behind `FEATURE_MUTT_V2` and
  `FEATURE_THERMAL_DIAG`, both 0 in `mt6735/inc/mt_cooler_setting.h:9,13`;
* `tm_3Gpid` and `/proc/amddulthro/tm_pid` belong to coolers not built for
  mt6735 (`common/coolers/Makefile:22,30`);
* `/sys/kernel/ccci/version` is never created by the 3.18 CCCI driver
  (`ccci_core.c:364-367`, `port_kernel.c:3335-3341`).

What this directory contains:

* `thermal.conf` - the CT07's run-time values. They are all the platform
  defaults in `platform/mt6735-k3.18/thermal_kernel.h` (`wlan_iface = wlan0`,
  `ccemni_iface = ccemni0`, `mdinfoex_thre = 60000,62000,64000,`), so the file
  only carries comments; a phone that differs lists only its differing keys.
  Key documentation is in `components/thermal/CONFIG.md`.
* `fixtures/board.tmpl` - which proc and sysfs nodes this board exposes and
  whether they are writable by the daemons' uid (`system`). Paths themselves
  are kernel ABI and live in `platform/mt6735-k3.18/thermal_kernel.h`; the
  interface names and threshold are filled from `thermal.conf` or the platform
  defaults.
* The stock binaries' CCCI device-node table is data that exists only inside
  `bin/thermal`; `tools/thermal-extract.py` reads the file named by
  `MTKOSS_thermal_CCCI_PORTS` in `BoardConfig.mk` (or `$MTKOSS_SYSROOT` in the
  tests) at build/test time and no copy is stored here.

## Another phone

1. Pull its `system/bin/thermal`, `thermald` and `thermal_manager`, plus
   `system/lib/libmtcloader.so` and `/etc/.tp` if the image has them. Point
   `MTKOSS_SYSROOT` at its system tree for tests, and name the stock
   `system/bin/thermal` in `BoardConfig.mk` as `MTKOSS_thermal_CCCI_PORTS`.
2. Read its kernel config for `CONFIG_THERMAL`, `CONFIG_MTK_THERMAL_PA_VIA_ATCMD`
   and `CONFIG_MTK_COMBO_WIFI`, and the thermal/cooler Makefiles for which
   coolers are built. Check the feature flags in
   `mt6735/inc/mt_cooler_setting.h` for the conditional mutt proc nodes.
3. On the booted phone list `/proc/driver/thermal`, `/proc/amddulthro` and
   `/sys/kernel/ccci`; that settles which nodes exist. Record ownership and
   mode from the `proc_create()`/`proc_set_user()` calls: the pid files are
   group-writable by `system`, while `mdm_mdinfoex_thre` and sysfs
   `operstate` are read-only (0444).
4. List `/sys/class/net` for the `wlan*` and `ccemni*` interfaces present and
   write the differing ones to its `thermal.conf` (`wlan_iface`,
   `ccemni_iface`); read `mdm_mdinfoex_thre` for the threshold line. Copy
   `fixtures/board.tmpl`, add or remove lines to match the node list from
   step 3, and pass the phone's directory through `MTKOSS_DEVICE`.
5. If its kernel has no `CONFIG_MTK_THERMAL_PA_VIA_ATCMD`, remove the `mdm_*`
   lines; if it has no `CONFIG_MTK_COMBO_WIFI`, remove `clwmt_pid`.
