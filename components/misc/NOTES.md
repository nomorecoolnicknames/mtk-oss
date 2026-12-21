# NOTES — misc: verdicts for the blobs no other component owns

State of each closed file of the oss-misc stream, what is proven and how.
No phone is attached: nothing here says "works on the phone".  The evidence
cited is from static scans of the phone's LineageOS 16 system tree (the
LineageOS 18.1 image is built from the same device tree and ships the same
blobs per `proprietary-files.txt`); `tests/run.sh` re-runs the scans.

## Verdict table

| Blob | Verdict | Evidence |
|---|---|---|
| `bin/nvram_daemon`, `bin/nvram_agent_binder` | **replaced** | `components/nvram` builds both from source and already lists them in `MTKOSS_nvram_PACKAGES`/`_REPLACES` (the stream description was written against an older main). Differential tests in `components/nvram/tests/`. |
| `lib/libhwm.so` | **replaced** | `components/nvram/src/libhwm/hwm.c`, differential test `tests/run_hwm.sh` (full suite 180 PASS, 0 FAIL). See `components/nvram/NOTES.md`. |
| `lib/libfile_op.so` | **still closed** | Only `FileOp_RecoveryData` is live (called by `nvram_daemon` at every boot); its clean-boot branch restores identity-bearing records (`BT_Addr`, `WIFI`) from a raw-partition layout never compared with a real partition. Full analysis: `components/nvram/SPEC.md` "libfile_op". |
| `lib/libfgauge.so` | **delete** (owned by `components/fgauge`) | The kernel has no `CONFIG_MTK_HAFG_20`, so the `NETLINK_FGD` socket the library needs does not exist; the open `fuelgauged` is a no-op and `components/fgauge/patches/0001-drop-fuelgauged.patch` removes both blobs and the service. Not duplicated here. |
| `lib/libmtk_drvb.so` | **still closed** | Still `NEEDED` by 26 stock libraries that ship on Android 11: `libMtkOmx{AdpcmDec,AdpcmEnc,AlacDec,FlacDec,GsmDec,Mp3Dec,VorbisEnc}.so`, `liba3m.so`, `libamr_wrap.so`, `libaudiodcrflt.so`, `libawb_wrap.so`, `libbessound_hd_mtk.so`, `libbessurround_mtk.so`, `libblisrc.so`, `libblisrc32.so`, `libcvsd_mtk.so`, `libdngop.so`, `libmsbc_mtk.so`, `libmtklimiter.so`, `libmtkshifter.so`, `libmtksqlite3_android.so`, `libtimestretch.so`, `libtouchfilter.so`, `libvcodec_utility.so`, `libvcodecdrv.so` (kept by `components/vdec` for the non-H.264 codecs and the camera's `libdpframework`), plus `mobile_log_d` (disabled service). The open `ccci_mdinit` dropped its own reference. Settles when the media/audio streams replace those libraries. |
| `bin/mtk_agpsd`, `bin/slpd`, `bin/wifi2agps` | **conditional delete** | Started by rc (`init.mt6735.rc` class main, sockets `agpsd/agpsd2/agpsd3`). The open `mnld` (`components/gnss`) accepts the AGPS message ids 0x7D-0x89 and logs them without applying; the owner reports the phone fixes without AGPS. Precondition: the open gnss/gps parts installed **and** the device tree drops the three rc blocks and `etc/agps_profiles_conf2.xml` / `etc/slp_conf`. Not in `REPLACES`. No replacement code sends positions anywhere. |
| `bin/terservice`, `lib/libterservice.so` | **conditional delete** | No client anywhere: no `NEEDED` user, no dex/string reference to `com.mediatek.telephony.TerService` in any jar/apk, no AOSP 11 framework reference. But rc starts it (`init.modem.rc`, class core oneshot). Precondition: drop that rc block. Not in `REPLACES`. |
| `bin/gas_srv`, `lib/libgas.so` | **delete** (owned by `components/stubs`) | `gas_srv` is a disabled rc service and listed in `components/stubs/REMOVED.md`; the open `hwcomposer` has no libgas reference. Not duplicated here. |
| `lib/librilmtk.so` | **still closed** | It is a whole `libril`; the open `mtk-ril` (`components/ril`) dlsyms hooks from it (`onSmsReady`, `bootupGetIccid`) — see `components/ril/SPEC.md` §13, which keeps it. |
| `lib/librpcril.so` | **delete** | In `REPLACES`. `NEEDED` by nothing; the `rpcril` string appears only in the file itself. (It also has a `TARGET_LD_SHIM_LIBS` entry in the device tree's `BoardConfig.mk` — inert once the file is gone, but the entry should be dropped with it; see Findings.) |
| `lib/librpc.so` | **delete** | In `REPLACES`. `NEEDED` by nothing; string only in itself. (It imports `libc2kutils`/`libccci_util`, which says nothing about who loads it.) |
| `lib/libc2kutils.so` | **conditional delete** | Users: stock `audio.primary` (replaced when the open audio part is enabled), `librpcril`/`librpc` (deleted by this component), and the manual factory tools `bin/ctclient`, `bin/cmddumper`, which still ship and are started by no rc. Precondition: open audio installed, and ctclient/cmddumper removed or accepted broken. Not in `REPLACES`. |
| `lib/libradio.so` (+ `lib/libradioservice.so`) | **delete** | In `REPLACES`. The pair is self-contained: `libradio.so` is `NEEDED` only by `libradioservice.so`, and `libradioservice.so` by nothing; no dlopen string, no rc service. The M-era publisher (stock `libandroid_servers.so` in system_server) does not exist on AOSP 11; AOSP 11 `RadioManager` binds the broadcastradio HAL and the A11 FMRadio app opens `/dev/fm` directly. `libradio_metadata.so` does not ship on A11. |
| `bin/mdlogger` | **conditional delete** | rc service disabled; the open `ccci_mdinit` starts only `emdlogger1` (`platform/mt6735-k3.18/ccci_framework.h:58-61`); the MTKLogger app is absent. Precondition: open ccci (mdinit) installed so nothing starts it. Not in `REPLACES`. |
| `bin/emdlogger1` | **still closed** | Started on every modem-ready boot by the **open** `ccci_mdinit` (`ccci_mdinit.c:699-707`, exception path `:786-787`). It reads `/data/mdlog/mdlog1_config` and `/system/etc/mtklog-config.prop`; both absent → default mode, logging off. Modem logging must stay off, and replacing the daemon means reimplementing the modem log protocol — not this round. |
| `bin/downloader` | **delete** | In `REPLACES`. External-modem USB flasher (`/dev/ttyACM%d`, `downloader_da_6261`); no rc service, no caller; the phone has no external modem. |
| `bin/sn` | **still closed** | Started at boot (class late_start oneshot). Writes `/sys/class/android_usb/android0/iSerial` — the USB serial is identity data, which this project never reimplements; deleting it changes the serial hosts see, so that is the owner's decision, not a verdict we can make for them. |
| `bin/rtt` | **delete** | In `REPLACES`. Manual CLI tool (getopt/atoi pid) importing `rtt_dump_*` from `libaed.so`; no automatic caller, not started by any rc. The open stub `libaed` (`components/stubs`) already no-ops `rtt_dump_*`. |
| `xbin/bwrite` | **delete** | In `REPLACES`. Ctyon factory tool ("bird write": remounts /system rw, writes `ro.bird.*` props, backs up `last_imei`); no service class → never auto-started, no `ctl.start` anywhere. |
| `bin/resize_ext4` | **delete** | In `REPLACES`. No live caller on Android 11: AOSP 11 fs_mgr execs `/system/bin/resize2fs` for the fstab `resize` flag (`system/core/fs_mgr/fs_mgr.cpp:82,559-596`), not this binary; the stock Android 9 `libfs_mgr.so` that does exec it (string `/system/bin/resize_ext4` in the L16 tree) ships on A11 only renamed to `libfs_mtk.so`, a name nothing `NEEDED`s, and the one shipping file that `NEEDED`s `libfs_mgr.so` is the stock `libnvram.so`, which `components/nvram` replaces. The device tree's `TARGET_LD_SHIM_LIBS` entry for it is inert once the file is gone (see Findings). |
| `lib/libbluetooth_mtk_pure.so` | **conditional delete** | `NEEDED` only by the stock `audio.primary`; strings in `libbluetooth_hw_test.so` (→ `bin/autobt`, not started) and `libbluetoothem_mtk.so` (→ `libbluetooth_relayer.so` → nothing). Precondition: open audio installed (`components/audio` handles BT via `android.hardware.bluetooth.audio`). Not in `REPLACES`. |
| `lib/libwapi.so` | **delete** | In `REPLACES`. No `NEEDED` entry, no string reference anywhere (the `libchrome` hit is a "swapinfo" false positive); AOSP `wpa_supplicant_8` has `CONFIG_WAPI_INTERFACE` commented out and the device tree has no WAPI config. |
| `lib/hw/memtrack.mt6737t.so` | **replaced** (already) | `components/graphics` `REPLACES` already includes `lib/hw/memtrack.$(PLATFORM).so`; nothing to add. |
| `lib/hw/camera.mt6737t.so` | **report only** | HAL1 module loaded by `cameraserver` via `hw_get_module` under the `ro.hardware` variant; the A11 device tree installs `android.hardware.camera.provider@2.4-service` and its `device.mk` notes Snap uses the Camera1 API this module provides. Owned by `components/camera` (in progress, `REPLACES` empty). |

## Findings outside the stream list

- `bin/ppl_agent` ships in the A11 image (`proprietary-files.txt`) and is the
  third `NEEDED` user of `libfile_op.so` (imports `FileOp_BackupToBinRegionForDM`),
  but no rc service, sepolicy entry or `ctl.start` starts it in either tree.
  Delete candidate for a future round; not touched here because it is outside
  this stream's list.
- `bin/ctclient`, `bin/cmddumper` (C2K factory client / modem log dump) ship,
  are started by no rc, and are the remaining `libc2kutils.so` users — see the
  conditional verdict above.
- The device tree's `TARGET_LD_SHIM_LIBS` (`BoardConfig.mk`) carries entries
  for files this component deletes (`/system/bin/resize_ext4`,
  `/system/lib/librpcril.so`).  A shim for a library that is never loaded is
  inert at runtime, but the entries should be dropped in the same device-tree
  change that enables `misc`, together with the rc blocks of the conditional
  deletes.

## How to go back

Remove `misc` from `MTKOSS_COMPONENTS`; the vendor makefile then copies the
stock blobs again.  No file is modified in place — deletion is only the
absence of a blob from the image.
