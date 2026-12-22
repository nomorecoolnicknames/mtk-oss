# gps

Open replacement for the closed MediaTek legacy GPS HAL
`gps.<platform>.so` (module name `gps.$(TARGET_BOARD_PLATFORM)`, installed to
`/system/lib/hw`).  It is the `gps.h` proxy half of the GPS stack on
MT6735/MT6737 phones with a 3.18 kernel:

- `src/gps_hal.c` - the `hw_module_t`/`gps_device_t` object, the eight
  extension interface tables, lifecycle, the epoll state thread and the codec
  socket;
- `src/proto.c` - mnld message encoding/decoding and callback conversion;
- `src/nmea.c` - the NMEA parser and location/sv callback emission;
- `src/gps_config.c` - run-time configuration from `/vendor/etc/mtkoss/gps.conf`.

The position engine is not here and stays closed: `mnld`, `libmnl.so`,
`mtk_agpsd`, `slpd` and `wifi2agps` are not replaced.  **The HAL needs
`mnld` running.** It sends commands to the AF_UNIX datagram socket
`/data/gps_mnl/hal2mnld` and receives mnld's messages on
`/data/gps_mnl/mnld2hal` (both overridable in `gps.conf`, see `CONFIG.md`);
it also binds `/data/misc/codec_sock`.  It reads NMEA from `/dev/gps`, which
the kernel driver exposes as a loopback buffer; which process writes it on a
real phone is not proven here (SPEC.md §7).  `libmnl.so` is the engine and
owns `/dev/stpgps`.  Removing `mtk_agpsd`, `slpd` and `wifi2agps` drops
SUPL/AGPS/WiFi aiding but leaves standalone fixes through `mnld`/`libmnl`
working.

`SPEC.md` has the merged specification (interfaces, structures, kernel
evidence, mnld protocol, NMEA quirks, emulated-test audit, deliberate
differences and unknowns).  Kernel ABI, protocol constants and platform
defaults are in `platform/mt6735-k3.18/gps*.h`; per-phone values are in
`CONFIG.md` and `devices/<vendor>-<device>/gps/`.  The stock HAL's known
combo-chip id table is generated from the phone's own binary by
`tools/gps-extract.py`, never committed.

## Enable

Add `gps` to the device's `MTKOSS_COMPONENTS` and include the common make
file:

```make
# device.mk
MTKOSS_PLATFORM   := mt6737t
MTKOSS_COMPONENTS += gps
include hardware/mtk-oss/mtk-oss.mk
```

`component.mk` adds `gps.$(MTKOSS_PLATFORM)` to the image and lists
`lib/hw/gps.$(MTKOSS_PLATFORM).so` under `MTKOSS_gps_REPLACES`, so the stock
blob can be left out of the proprietary file list.  The module is built only
when this component is listed, links only AOSP `libcutils`/`liblog` and the
static `libmtkoss_config`, and has no 32-bit-only code (it follows the target
userspace architecture).  No module with the name `gps.<platform>` was found
in the Android 11 tree (the tree has `gps.cutf` and `gps.conf` instead), so
no collision guard is needed.

In `BoardConfig.mk` name the phone's stock HAL for the build-time chip table,
or keep `MTKOSS_SYSROOT` pointing at the phone's system tree:

```make
MTKOSS_gps_STOCK_MODULE := $(LOCAL_PATH)/proprietary/system/lib/hw/gps.$(TARGET_BOARD_PLATFORM).so
```

If neither is set, `components/gps/Android.mk` skips the module quietly.
Put only per-phone overrides in `$(MTKOSS_CONFIG)/gps/gps.conf`; the reference
phone's values equal the platform defaults and need no keys.  Keep `mnld`,
`libmnl.so` and (if AGPS is wanted) `mtk_agpsd`/`slpd`/`wifi2agps` from the
vendor blobs, together with their init services and `/data/gps_mnl`,
`/data/misc/gps` permissions.

## Test

```sh
export MTKOSS_TREE=/path/to/android11-tree
export MTKOSS_OUT=/path/to/out
export MTKOSS_SYSROOT=/path/to/phone-root
export MTKOSS_PLATFORM=mt6737t
source tools/emu/env.sh
components/gps/tests/run.sh /tmp/gps-test
```

`tests/run.sh <outdir>` builds everything first (the generated chip-id
header, the replacement with the device `gps.conf` and with no config, an
override build, the `/dev/gps` + property shim, the differential driver and
the answer probe), checks the kernel/emulated answers, runs the stock module
and the replacement over the same API/socket/NMEA/mnld scenarios, and exits
non-zero on any difference.  The replacement is compiled with
`-DMTKOSS_CONFIG_DIR=$OUT/config`, where `devices/${MTKOSS_DEVICE}/gps/*.conf`
is installed; one case runs with an empty configuration directory to prove
the platform defaults reproduce the stock behaviour, and one case overrides
all path keys to prove the configuration is read.  Logs and traces stay
under `<outdir>`; nothing is written into the repository.

## Known differences and unknowns

Deliberate differences with reasons are listed in `SPEC.md` under
"Deliberate differences": accepting Android 11's 48-byte `GpsCallbacks`
required by `gnss@1.0`, zeroing uninitialised padding/ipaddr bytes in
messages `0x47`/`0xe8`, NUL-terminating NMEA strings one byte past the
reported length, omitting the EPO network downloader/xtra thread, leaving
mnld `0x76` measurement payloads unconverted, and emitting no
`__xlog_buf_printf` log lines.

Unknowns are in `SPEC.md` §7: who writes NMEA into `/dev/gps` on the phone,
the exact `0xe7` sender fields, the `0x76` measurement conversion, the EPO
download protocol and the `/data/misc/codec_sock` consumer beyond commands
1/2.  No phone run is claimed: the differential suite proves byte parity
with the stock blob in emulation, not real positioning or SELinux.

## M5c (mt6735-k4.9): the phone's own HAL is this design; the target tree builds another generation

The phone's own stock `gps.mt6737m.so` (the Flyme blob, kept in the vendor
set as `gps.mt6737m.so.flyme-m2016` and carried by the M5c test sysroot —
see `devices/meizu-m5c/README.md`) **is** this design: the same build family
as the CT07 stock HAL (same size, same string table but the module-name
string, same exports at the same addresses, same `/data/gps_mnl/hal2mnld` +
`mnld2hal` socket pair). The differential suite runs against it and passes;
the only observed difference was the stock's own uninitialised-stack bytes
in the `0x46` inject_time message, masked in the comparison (SPEC.md
"Deliberate differences" item 2).

The module the LOS 14.1 build output and the lineage-20 target install in
that slot is a **different generation**: built from the MTK `gps_hal` source
drop, a pure RPC client for the newer mnld (exported `hal2mnl_*` stubs, no
file or property imports, marshalled `[u32 1][u32 cmd][args]` messages on
the `mtk_hal2mnl`/`mtk_mnl2hal` sockets, exactly 48-byte `GpsCallbacks`).
One source cannot serve both generations — the wire protocols and the
division of labour between HAL and mnld differ (SPEC.md §10 has the full
evidence and the mapped command/event tables). A port to that module would
be a new RPC-client implementation; `tests/run.sh` detects the generation
by content and stops with a message instead of printing misleading diffs.
Deploying on the target also means choosing the mnld generation (SPEC.md
§10.7) — unknown here, no phone run claimed. The k4.9 kernel GPS driver
itself matches the platform header (the suite's kernel audit passes on the
M5c tree).
