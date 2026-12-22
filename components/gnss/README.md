# gnss

Open replacement for the closed navigation engine of the MT6735/MT6737 + MT6625L
combination: the daemon `mnld` (module `mnld`, installed to `/system/xbin/mnld`)
and the chip-stream codec it needs.  It is the other half of the GPS stack from
`components/gps`: that one is the HAL, this one owns `/dev/stpgps`, talks to the
engine, writes the NMEA the HAL reads and answers the two sockets.

- `src/chip_stream.c` - the wire format on `/dev/stpgps`: encoder, the stock
  receive deframer, a splitter for either direction, byte stuffing, checksum,
  the payload-obfuscation helper and the receive-command decoder for ids
  `0x14..0x4d`;
- `src/ephemeris.c` - GPS L1 C/A subframe and ephemeris decoder, and the
  satellite position/clock computation;
- `src/pvt.c` - weighted least-squares PVT from pseudoranges;
- `src/gnss_fix.c` - one epoch of measurement blocks to a checked position;
- `src/mnld/` - the daemon: `mnld_main.c` (the order of operations and the 1 Hz
  loop), `mnld_chip.c` (device, ioctls, termios probe, frames, engine download,
  receive dispatch), `mnld_hal.c` (the HAL sockets), `mnld_nmea.c` (the sentence
  writer).

What is replaced and what is not: `xbin/mnld` is replaced.  `lib/libmnl.so`
(the closed engine library the stock daemon links against) is **not** replaced:
its functions are the object of the differential tests and the source of the
payload maps, not something the replacement loads.  `mtk_agpsd`, `slpd` and
`wifi2agps` stay closed and are not used by this daemon (`components/gps`
documents what they do).

`SPEC.md` is the contract: kernel ABI of `/dev/stpgps` and of the legacy
`/sys/class/gpsdrv/gps/*` attributes, the frame format, the receive payload
maps, the real start-up/cycle/shutdown order, the NMEA and socket protocols,
and the deliberate differences of the replacement.  `NOTES-recording.md` reports
what a recording of the stock daemon on the phone contains, with counts, and
`AUDIT.md` checks every answer the test's emulated kernel gives against the
kernel source.

## State

The daemon brings the chip up and down as the recording shows and sends the
frames the stock `libmnl.so` sends: the start-up configuration from the NVRAM
TCXO frequency and LNA mode, the engine download split as libmnl splits it,
the engine start burst and one cycle group per chip epoch, rebuilt from the
library's builders and equal byte for byte to the stock code's output under
the emulator (time field within 3 s; `SPEC.md` §7.2).  The image and two
tables are read from the phone's `libmnl.so` at run time.  It decodes
everything the chip sends back and serves the HAL.  It decodes the per-channel measurement blocks and the broadcast
navigation words with the field map and units libmnl uses (proven against the
stock functions), forms pseudoranges the way libmnl does, and writes a GPS fix
to GGA/GSA/GSV/RMC when the solution passes its checks; otherwise "no fix".
Proven in the emulator only: no run on the phone has shown that the chip
tracks with these frames, fills the measurement fields so, or that the phone
fixes.  See `NOTES.md`
and `SPEC.md` §10.

## Enable

Add `gnss` to the device's `MTKOSS_COMPONENTS` (and to
`MTKOSS_BUILD_COMPONENTS` in `BoardConfig.mk` if the vendor tree still has the
stock `mnld` prebuilt) and include the common make file:

```make
MTKOSS_PLATFORM   := mt6737t
MTKOSS_COMPONENTS := lights sensors nvram ccci gnss
include hardware/mtk-oss/mtk-oss.mk
```

`mtk-oss.mk` then installs `mnld`, copies `devices/<vendor>-<device>/gnss/gnss.conf`
to `/vendor/etc/mtkoss/gnss.conf` and lists `xbin/mnld` in
`MTKOSS_REPLACED_FILES` so the stock binary is left out of the image.

## Logs

With `log.verbose = 1` the daemon logs to stderr and to logcat (tag `mnld`).
`log.file` adds a file, emptied when it passes `log.file_max` bytes (1 MiB by
default).  Once a second it writes `epoch tick=... channels=... usable=...
fix=...`: how many channels the chip reports, how many are locked well enough
for a pseudorange, and whether a fix was solved.

## Tests

```
source tools/emu/env.sh
components/gnss/tests/run.sh /tmp/out-gnss
```

`tests/run_codec.sh` compares the codec, deframer and obfuscator byte for byte
with the stock `libmnl.so` under `run32`, checks the measurement and
navigation-word decoders against the stock functions, runs the synthetic
ephemeris/PVT vectors and solves a made-up sky (`tests/sky.c`).  `tests/mnld.sh` runs the daemon under `run32` against an emulated
`/dev/stpgps` (`tests/mnld_shim.c`) that answers every frame, and compares the
frames it sends, the NMEA sentences and the order of its device operations with
what the recording of the stock daemon shows; a second run makes the emulated
chip track the made-up sky and checks the position in the NMEA.
`tests/mnld_diff.sh` runs the stock `mnld` + `libmnl.so` and the daemon on the
same emulated chip (`tests/stock_shim.c`) for every chip id the platform lists,
with synthetic NVRAM records, and compares the frames they send byte for byte;
it also checks that an unknown library or chip gets no download.  The codec test
calls libmnl functions by address and is skipped for a build other than the
Android 6 one.  Tests need the phone's system
tree for `mnld` and `libmnl.so`; they do not need a phone.
