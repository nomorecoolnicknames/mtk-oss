# devices/meizu-m5c — Meizu M5c (MT6737M, vendor kernel 4.9)

Per-phone values for the mtk-oss components on the M5c. The platform is
`mt6737m` on `platform/mt6735-k4.9` (selected by `MTKOSS_KERNEL_DEFAULT_mt6737m`
in `platform/platforms.mk`).

Only keys that differ from the platform defaults are set; a missing file
means the platform defaults apply.

## Where the stock bytes come from

The phone's stock firmware is Flyme 6. The Meizu M5c vendor tree
(`android_vendor_meizu_m5c/proprietary/`, named as the blob source by the
lineage-20 m5c trees) is a **curated** set, not a raw dump:

- a plain file is what the LOS/lineage-20 trees install in that slot. Where
  the phone's own blob was replaced, the replacement came from another
  Meizu device or a source build — the maintainer's lane notes record, for
  example, `bin/mtk_agpsd` replaced by the m681 blob (md5 `904f35cb…`, the
  phone's own kept as `mtk_agpsd.flyme-icu55`, md5 `c84a4c56…`) because the
  original needs ICU 55 symbols that LOS 14.1 does not have;
- a `.flyme-*` file is the phone's own original Flyme blob, kept as a
  backup next to the replacement.

So "the M5c stock file" has two meanings and each component says which one
its differential test uses: the phone's own original blob, or the file the
target image installs. For most slots the two are the same file (no
`.flyme-*` backup exists). The slots where they differ:

| slot | phone's own original | what the target image installs |
|---|---|---|
| `lib/hw/gps.mt6737m.so` | `gps.mt6737m.so.flyme-m2016` (`f35bfca6…`) | a build of the MTK `gps_hal` source drop (no blob; see `components/gps/SPEC.md` §10) |
| `xbin/mnld` | `mnld.flyme-m2016` (`d4bdef56…`) | plain `mnld` (`84b49bcf…`) |
| `lib/libmnl.so` | `libmnl.so.flyme-m2016` (`1ee654c8…`) | plain `libmnl.so` (`67cfe376…`) |
| `bin/mtk_agpsd` | `mtk_agpsd.flyme-icu55` (`c84a4c56…`) | m681 blob (`904f35cb…`); not started on the target |
| `bin/ccci_fsd` | `ccci_fsd.flyme-legacy` (`24fc1f7d…`) | m681 blob (`72e475d2…`) in the lineage-20 tree; the LOS 14.1 tree keeps the phone's own |
| `bin/meta_tst` | unknown — the two vendor trees carry different bytes (`df4fbb27…` vs `9c513472…`) and no backup name says which is the phone's own | follows the tree |
| `lib/hw/hwcomposer.mt6737m.so` | plain blob (`65d17b90…`) | no blob — the device builds `forge_hwc.c` under that module name |
| `bin/md_ctrl` | plain blob (`2a37883e…`) | nothing — deliberately not shipped (see below) |

## The test sysroot

`MTKOSS_SYSROOT` is built on the LOS 14.1 m5c build output — the only
complete, runnable system tree for this phone — as a symlink forest, with
the component slots below replaced so the differential tests run against
the intended bytes:

| slot | bytes in the sysroot | why |
|---|---|---|
| `lib/hw/gps.mt6737m.so` (+ `lib64`) | the phone's own `gps.mt6737m.so.flyme-m2016` | the gps suite compares against the phone's own HAL; the source build the LOS output had there is documented in `components/gps/SPEC.md` §10 |
| `lib/hw/hwcomposer.mt6737m.so` (+ `lib64`) | the phone's own blob | the LOS output had a build of the device tree's `forge_hwc.c` |
| `bin/md_ctrl` | the phone's own blob | the LOS output had a build of the device tree's `md_ctrl` source |
| `lib/libion.so`, `lib/libfs_mgr.so` (+ `lib64`) | the vendor-set blobs | the LOS output had AOSP builds; the lineage-20 target also ships these stock builds (A13 builds `libfs_mgr` static-only and has no `libion`) |
| `vendor/lib/libavformat.so` (+ `lib64`) | the vendor-set blob | the LOS output had its own build |
| `etc/agps_profiles_conf2.xml` | the vendor-set file | the LOS output had a device-tree edit |

Every other component-relevant file in the sysroot was verified
byte-identical (md5) to the vendor set: all other `lib/hw/*.mt6737m.so`
HALs (`gralloc`, `memtrack`, `sensors`, `lights`, `audio.primary`,
`radio.fm`), `bin/wmt_loader`, `bin/muxreport`, `bin/ccci_mdinit`,
`bin/fuelgauged`, `bin/thermal_manager`, `bin/nvram_daemon`,
`bin/wifi2agps`, `lib/libnvram*.so`, `lib/libcustom_nvram.so`,
`lib/libccci_util.so`, `lib/libfmcust.so`, `lib/libbluetooth_mtk*.so`, the
graphics libraries (`libion_mtk`, `libgralloc_extra`, `libui_ext`,
`libged`, `libgpu_aux`), the FM firmware and cust files, and the
`etc/.tp/` thermal tables. The sysroot keeps the vendor set's plain
`bin/mtk_agpsd`, `xbin/mnld` and `lib/libmnl.so`, the phone's own
`bin/ccci_fsd` (`24fc1f7d…` — the LOS 14.1 tree kept it active where the
lineage-20 tree installs the m681 blob), and the LOS 14.1 tree's
`bin/meta_tst` (`9c513472…`); no suite executes those binaries.

Left as the LOS 14.1 output has them, because they are AOSP modules the
target builds from its own AOSP source rather than MTK blobs:
`lib/hw/gralloc.default.so`, `lib/libaudio-resampler.so`,
`lib/librilutils.so` (+ `lib64` each). `etc/audio_device.xml` is the device
tree's configs version — identical in the LOS 14.1 and lineage-20 device
trees, and the version the target installs.

## What the lineage-20 target image does in these slots

The lineage-20 m5c tree (the Android 13 bring-up this port feeds) documents
its choices in the header of its vendor tree's `m5c-vendor-blobs.mk`:

- **hwcomposer** — the device builds `forge_hwc.c` under the module name
  `hwcomposer.mt6737m`. With the stock blob shipped as well, SurfaceFlinger
  died in `GameDetector::LayersStrategy`
  (`getPrivateHandleInfo err(fffffff9)`) and the boot ended on a black
  screen.
- **md_ctrl** — neither the blob nor a replacement is shipped. The stock
  blob hits a FORTIFY abort in `__write_chk` on N and later; init respawned
  it until a watchdog reboot. LTE data and voice registration work without
  it. Verdict for the M5c: **delete**.
- **gps** — the target builds `gps.mt6737m` from the MTK `gps_hal` source
  drop carried in its vendor tree (`src/` identical to the LOS 14.1 device
  tree copy; only the `Android.mk` wiring differs), with the plain
  `mnld`/`libmnl`. The phone's own HAL is the same build family as the CT07
  stock HAL — same size, same string table except the module-name string,
  same `/data/gps_mnl/hal2mnld` + `mnld2hal` socket pair — so the gps
  component's differential suite runs against it; what a port to the
  target's source-built module would take is mapped in
  `components/gps/SPEC.md` §10.
