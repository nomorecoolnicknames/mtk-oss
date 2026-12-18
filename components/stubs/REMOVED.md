# Daemons a port can drop: what refers to them

The stock image ships ten small daemons in the small-HAL stream (see
`SPEC.md` and the component list); this list is the evidence a port needs to
remove the dead ones: for every daemon, the `init` lines that mention it, the
properties it sets or reads, the devices and sockets it touches, and who else
in the image refers to those. Without that list a removal can leave `init`
retrying a missing binary, a trigger with nothing behind it, or a client
waiting for a service that no longer starts.

`thermal`, `thermald`, `thermal_manager` and `fuelgauged` have their own
components (`components/thermal/`, `components/fgauge/`); the five
`stubs`-stream daemons tested here are `batterywarning`, `spm_loader`,
`ged_srv`, `gas_srv` and `pq`, plus `msensord` (not replaced by the sensors
component either). All ten are listed because their init/property/device
references overlap.

Everything below is read out of the phone's `rootdir/*.rc` files and the
stock blobs under `system/`, except where a run is named. The image is the
phone's LineageOS 16 system tree; the LineageOS 18.1 tree is built from the
same device tree, so the rc files are the same ones.

## How a service starts, and what "gone" means

`init` starts a service block in three ways: `class_start <class>` at boot
(only for services **without** `disabled`), a `start <name>` in an `on ...`
trigger, or `ctl.start` / `setprop ctl.start <name>` from another program. A
service with `disabled` never starts on its own.

The relevant consequences of a missing binary are:

* a service that `init` tries to start and cannot `exec` logs one failure; a
  plain service is restarted, a `oneshot` service is marked disabled after its
  first exit (`system/core/init/service.cpp:301-306`), and only `critical` or
  APEX-updatable processes have a crash limit at all (four times in four
  minutes, `service.cpp:318-340`);
* no service in this device tree is marked `critical`, so a failed start cannot
  abort into the bootloader or reboot the phone (`grep -rn critical
  rootdir/*.rc` finds nothing);
* a service whose class starts at boot should lose its whole block, not just its
  binary, so that the failed `exec` does not appear in every boot log;
* a trigger that starts a removed daemon must be removed with it, or `init` logs
  a failed start every time the trigger fires.

No program in the image waits for any of these daemons by name: `init.svc.<name>`
for all of them appears nowhere under `system/` (`grep -rl "init.svc.<name>"`
over `bin lib xbin etc` returns nothing), and no `on property:init.svc.*`
trigger in the device tree names one of them (the two such triggers are for
`wmtLoader` and `gsm0710muxd`).

| daemon | rc | starts at boot | properties | devices / sockets | dropped from rc |
|---|---|---|---|---|---|
| `thermal` | `rootdir/init.mt6735.rc:1096` | yes, `class main` | none | `/proc/driver/thermal/*_pid`, `SIGIO`, `/dev/ccci2_*` | yes |
| `thermald` | `rootdir/init.mt6735.rc:1101` | yes, `class main` | none | `/proc/driver/thermal/{clmutt_tmd_pid,clsd_pid}`, `SIGIO`, binder `activity` | yes |
| `thermal_manager` | `rootdir/init.mt6735.rc:1091` | yes, `class main`, `oneshot` | `property_get`/`property_set` (names live in the absent `libmtcloader.so`) | `/system/lib/libmtcloader.so` (absent), `/etc/.tp/thermal.conf` (absent) | yes |
| `fuelgauged` | `rootdir/init.mt6735.rc:1106`, `start fuelgauged` at `:47` (`on charger`) | yes, `class main` + charger | none of its own; the rc writes `FG_daemon_log_level`/`FG_daemon_disable` | netlink protocol 26 (`NETLINK_FGD`), `/dev/kmsg` | yes, trigger included |
| `msensord` | `rootdir/init.mt6735.rc:963` | no, `disabled oneshot` | sets `ctl.start`/`ctl.stop`, reads `init.svc.%s` | `/sys/bus/platform/drivers/msensor/daemon{,2}` (absent) | yes |
| `batterywarning` | `rootdir/init.mt6735.rc:1132` | no, `disabled` | none | `/sys/devices/platform/mt-battery/BatteryNotify` (read-only) | yes |
| `spm_loader` | **no rc line at all** | no | none | `/dev/spm` | nothing to drop |
| `ged_srv` | `rootdir/init.mt6735.rc:788` | no, `disabled class core` | writes `persist.mtk.sf.fps.upper_bound` | `/d/ged/hal/*`, `/proc/ged`, binder to `surfaceflinger` (it is a client, it publishes nothing) | yes |
| `gas_srv` | `rootdir/init.mt6735.rc:798`, `start gas_srv` at `:796` (`on property:sys.boot_completed=1`) | **yes**, through that trigger | publishes binder `GasService` | binder `GasService`, client `lib/libgas.so` | yes, trigger included |
| `pq` | `rootdir/init.mt6735.rc:815` | no, `disabled` | publishes binder `PQService` | binder `PQService`, clients `lib/libpqservice.so`, `lib/libdpframework.so` | yes |

## Per daemon

### `bin/thermal` — `rootdir/init.mt6735.rc:1096`

```
service thermal /system/bin/thermal
    class main
    user system
    group system
```

No `disabled`, so `class_start main` starts it at boot; no trigger, no `start`
line, no property (its strings contain no `property_get`/`property_set`). It
opens `/proc/driver/thermal/<n>_pid` and writes its own pid, then waits in
`sigwait`/`SIGIO`. The pid files exist because `mtk_thermal_monitor.c:2510`
creates `/proc/driver/thermal` and the coolers create the entries under it
(`mtk_cooler_shutdown.c:374`, `common/coolers/mtk_cooler_mutt.c:181`). With the
daemon gone nothing writes those pids, the kernel-side counters stay 0, and
`clmutt_send_tmd_signal()` (`mtk_cooler_mutt.c:117`) has no task to signal. It
never had one on this board anyway: no thermal zone binds `mtk-cl-mutt` by
default (see `components/thermal/SPEC.md` section 5).

Removal: whole block; the device tree drops the service and its binary.

### `bin/thermald` — `rootdir/init.mt6735.rc:1101`

Same shape as `bin/thermal`; writes `/proc/driver/thermal/clmutt_tmd_pid` and
`clsd_pid`, wakes on `SIGIO`, and (per its disassembly) broadcasts
`android.intent.action.THERMAL_WARNING` / `THERMAL_DIAG` through the binder
`activity` service. No property of its own, no socket. Both the pid files and
the broadcasts are inert here: no zone binds the coolers, and no package in the
image registers those intent actions (`components/thermal/SPEC.md` section 4).

### `bin/thermal_manager` — `rootdir/init.mt6735.rc:1091`

`oneshot`; `class main` would start it once. It cannot work: it `dlopen`s
`/system/lib/libmtcloader.so` and reads `/etc/.tp/thermal.conf`, and neither
exists in the tree. It is the only member of this group that would have used
properties (`property_get`/`property_set` are in its symbol table), and the names
are inside the missing `libmtcloader.so`, so they are unknown — stated as unknown
in `components/thermal/SPEC.md` section 6. With it gone no policy is loaded,
which is already the case today (measured: exit status 255 after one failed
open).

### `bin/fuelgauged` + `lib/libfgauge.so` — `rootdir/init.mt6735.rc:1106`, `:47`

```
on charger
    ...
    start fuelgauged
```
and the `class main` block at 1106.  It has no property of its own and no socket
other than netlink protocol 26, which this kernel never creates (only
`battery_meter_fg_20.c` does, under `CONFIG_MTK_HAFG_20`, which is off). The two
`write` lines the rc sends to `/sys/devices/platform/battery_meter/`
(`:36`, `:41`, `:46`) target attributes that only `battery_meter_fg_20.c`
creates, so `init`'s writes fail there with or without the daemon — they are
harmless (`init` logs and continues) but belong to the same dead feature.
Nothing reads `FG_daemon_log_level` except that driver.

Removal: both blocks/triggers and the binary
(`components/fgauge/patches/0001-drop-fuelgauged.patch`).

### `bin/msensord` — `rootdir/init.mt6735.rc:963`

```
service msensord /system/bin/msensord
    class main
    oneshot
    disabled
```

Never started by `init` (nothing `start`s it; the stock firmware started it from
the alsps driver's `msensor` platform attribute, which this kernel does not
register — `ct07_defconfig:231` disables ALSPS). It is the only daemon here that
uses properties *on purpose*: it reads `init.svc.%s` and calls `ctl.start` /
`ctl.stop` for the service named by the driver attribute. Nothing else reads
`init.svc.msensord`. Removing the block as well as the binary is what keeps the
boot log clean if a future kernel ever registers the attribute.

### `bin/batterywarning` — `rootdir/init.mt6735.rc:1132`

```
service batterywarning /system/bin/batterywarning
    class main
    disabled
    user shell
    group shell
```

`disabled`, so it only ever ran when something started it by name; nothing does.
Its one input is `/sys/devices/platform/mt-battery/BatteryNotify`
(`drivers/power/mediatek/battery_common.c` creates it, `:4495`, `:4702`),
read-only; it has no property and no socket. Its receiver is MTK's
BatteryWarning app, which is not in the image. The emulated run confirms it
makes no kernel write or ioctl; the read path on a valid `BatteryNotify` value
was not observed (SPEC.md section 8).

### `bin/spm_loader`

No rc line anywhere in the device tree (`grep -rn spm_loader rootdir init`
finds nothing), no property, no socket; its only input is `/dev/spm`, the
character device `spm_v1/mt_spm.c:671-705` creates (name at `:69-70`), whose
read handler returns 0 bytes (`:648-654`). There is nothing to remove but the
binary and its `proprietary-files.txt` line.

### `bin/ged_srv` — `rootdir/init.mt6735.rc:788`

```
service ged_srv /system/bin/ged_srv
    class core
    user system
    group system
    disabled
```

`disabled`; nothing `start`s it. It is a *client* (`GED DVFS Service` is a
thread name): it looks up `surfaceflinger` through the default service manager
and writes the frame-rate bound to `/d/ged/hal/fps_upper_bound` and
`persist.mtk.sf.fps.upper_bound`. It publishes no binder service, so no other
program can be waiting for it. `lib/libged.so` (kept) is linked by
`hwcomposer.mt6737t.so` and `libGLES_mali.so` and works through `/proc/ged` and
`/d/ged/*` directly, without this daemon. In the emulator it exits 1 trying to
open the unmodelled `/dev/binder`; on the phone the kernel does create binder
devices (`ct07_go_defconfig:421-422`), and the daemon stays unused because it
is `disabled`.

### `bin/gas_srv` — `rootdir/init.mt6735.rc:798` + `:796`

```
on property:sys.boot_completed=1
    start gas_srv

service gas_srv /system/bin/gas_srv
    class core
    user system
    group system
    disabled
```

This is the one that *does* start on every boot: `disabled` keeps it out of
`class_start`, and the `on property:sys.boot_completed=1` trigger starts it once
the boot completed. It publishes binder service `GasService`, whose only client
in the image is `lib/libgas.so` (second stage of `hwcomposer.mt6737t.so`, GPU app
spectator hints). `libgas.so`'s error path logs (`GAS Bp: sendAppInfo(%d,%d,%d)`)
and returns; it does not wait for the service to appear. The trigger has to go
with the daemon, otherwise `init` logs a failed start on every boot. In the
emulator it exits 1 at the unmodelled `/dev/binder` open; its no-kernel-write
result is still valid, and the on-phone service path is listed as open below.

### `bin/pq` — `rootdir/init.mt6735.rc:815`

```
service pq /system/bin/pq
    disabled
    class main
    user system
    group system graphics
```

`disabled`, and no trigger, `start` line or `ctl.start` for it exists in the
device tree or the image, so `PQService` is never published — today, with the
blob present, exactly as after the removal. Its clients are
`lib/libpqservice.so` (which `lib/libdpframework.so` needs, and `hwcomposer`
loads `libdpframework`) and that library's `PQService not published, waiting...`
path; whatever that path does is unchanged by deleting a daemon that never ran.
Measured in the emulator: `libdpframework.so` cannot even be `dlopen`ed against
the tree, because `lib/libvcodecdrv.so` refers to `__pthread_gettid`, which this
`libc.so` does not export — the same failure was measured for `bin/pq`. What
the emulator says about the phone's ability to load the display stack is not a
statement about the phone; it is a reason to leave the PQ *libraries* alone and
to keep the removal limited to the daemon and its rc block.

## What is left running, and in which order

After these removals, the still-started members of the affected classes are:

* `class main`: `servicemanager`, `debuggerd`, ..., and no longer `thermal`,
  `thermald`, `thermal_manager`, `fuelgauged`;
* `class core`: no longer `ged_srv`, `gas_srv` (and `gas_srv`'s `on
  property:sys.boot_completed=1` trigger is gone with it);
* nothing in the boot sequence waits for any of them, so boot order is
  unchanged.

## Open

* What `libpqservice.so`'s "not published, waiting..." path does when
  `libdpframework.so` *can* be loaded (a phone, or a LineageOS 18.1 `libc.so`):
  unknown, and unreachable here because that library does not load in this
  sandbox.
* `thermal_manager`'s property names: inside the absent `libmtcloader.so`.
* `gas_srv` and `ged_srv` against the real binder service manager and client
  code on a phone: the emulator does not model binder, so only their
  no-kernel-write behaviour was measured.
* `batterywarning` with a valid `BatteryNotify` value: the read path was not
  observed and its receiver is not in the image.
