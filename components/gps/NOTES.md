# State of the GPS replacement

What is open in this component, what is not, and what to do if a phone
misbehaves with it. The evidence behind each claim is in `SPEC.md`.

**Nothing here has been run on a phone.** The CT07 tests prove that the
replacement agrees with the stock HAL where it can be measured under
emulation, and that the emulated `/dev/gps` and property answers match the
kernel source. They cannot prove real positioning.

## Per blob

| stock file | CT07 (mt6735-k3.18) | M5c (mt6735-k4.9) |
|---|---|---|
| `lib/hw/gps.<platform>.so` | **replaced** — differential suite passes (all scenarios byte-identical; deliberate differences in `SPEC.md` "Deliberate differences") | **replaced** against the phone's own stock HAL — the Flyme blob is the same build family as the CT07 one (same size, same string table but the module name, same exports at the same addresses; `SPEC.md` §10) and the differential suite passes against it. The lineage-20 target image instead builds a different-generation module from the MTK `gps_hal` source drop in that slot; replacing *that* needs the RPC-client port mapped in `SPEC.md` §10 (not done) |
| `xbin/mnld` | **kept closed** — transport/glue; the replacement speaks its socket protocol (`SPEC.md` §5) | **kept closed** — the target installs the plain (newer-generation) `mnld`, which is additionally the position engine itself (owns `/dev/gps`, NMEA, fixes, AGPS); the phone's own `mnld.flyme-m2016` is the generation-A peer. Which generation to deploy with the replacement on the target is an open question (`SPEC.md` §10.7) |
| `lib/libmnl.so` | **kept closed** — the position engine | **kept closed** — same role inside mnld (plain newer-generation build on the target; phone's own kept as `.flyme-m2016`) |
| `bin/mtk_agpsd` | **keep closed** recommended (SUPL/AGPS aiding; deletable with its init service if not wanted) | **kept closed** — the target installs the m681 blob and does not start it; not on the standalone-fix path |
| `bin/wifi2agps` | **keep closed** recommended (WiFi aiding collector for agpsd) | **kept closed** — same |
| `bin/slpd` | **keep closed** recommended (SUPL transport for agpsd) | **kept closed** — present in the M5c tree, same role |

## Platform state

- **mt6735-k3.18 (CT07)**: reference platform; the suite passes and its
  output is byte-identical across the round-2 changes (the only run.sh
  change, a pinned silent stdin, restored determinism: the stock HAL epolls
  fd 0, and an always-readable stdin such as /dev/null made its reader
  thread exit early — see the commit "gps: give the test runs a stdin that
  never becomes readable").
- **mt6735-k4.9 (M5c)**: the k4.9 kernel GPS driver matches the platform
  header (the suite's kernel audit passes on the M5c tree), and the
  differential suite passes against the phone's own stock HAL (the Flyme
  blob, carried by the M5c sysroot — see `devices/meizu-m5c/README.md`).
  The one observed behavioural difference was the stock's own
  uninitialised-stack bytes in the `0x46` inject_time message, masked in
  the comparison ("Deliberate differences" item 2). The module the
  lineage-20 target builds from the MTK `gps_hal` source drop is a
  different generation (RPC client for the newer mnld); its mapped
  protocol (outgoing commands, incoming event ids, framing, sockets,
  callback contract) is in `SPEC.md` §10. Missing for a port to that
  module: the per-event payload layouts and the callback-argument
  conversions, then the RPC-client implementation itself.

## Build and test

See `README.md` ("Enable", "Test"). The suite needs no phone and no network;
it exits non-zero on any difference, and stops with exit 2 (not a diff) when
the stock module is the RPC-stub generation built from the MTK `gps_hal`
source drop (the module the LOS/lineage-20 trees install, not the phone's
own HAL).

## Risks on the first boot

- The replacement needs `mnld` running with its init service and the
  `/data/gps_mnl`, `/data/misc/gps` directories and permissions (`SPEC.md`
  §7.2); without mnld there are no fixes.
- The stock HAL epolls fd 0; on a phone this is the framework's stdin and
  behaves, but any wrapper that gives the HAL an always-readable stdin
  (e.g. /dev/null) kills its reader thread — the same effect the test
  harness originally hit.
- No SELinux policy for the replacement module has been written or tested.
- On the M5c lineage-20 target, the gps slot is built from the MTK
  `gps_hal` source drop and the target installs the newer-generation plain
  `mnld`/`libmnl.so`. Dropping the replacement in there without also
  choosing the mnld generation (the phone's own `.flyme-m2016` pair vs the
  plain pair) leaves the HAL and mnld speaking different protocols —
  `SPEC.md` §10.7. Which pair works on the 4.9 kernel / Android 13 is
  unknown; no phone run is claimed.

## Going back to the blob

Drop `gps` from `MTKOSS_COMPONENTS` (or remove `gps.$(MTKOSS_PLATFORM)` from
the image) and keep the stock `lib/hw/gps.<platform>.so` in the proprietary
file list; `component.mk` lists it under `MTKOSS_gps_REPLACES` so the two
never ship together.
