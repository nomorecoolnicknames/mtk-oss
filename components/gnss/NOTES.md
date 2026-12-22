# NOTES — gnss: the open mnld and the chip stream

State of each closed file this component deals with, what is proven and how,
and what a recording outdoors would still settle.  No phone is attached: nothing
here says "works on the phone".

## State of each blob

| Blob | State | Why |
|---|---|---|
| `xbin/mnld` | **replaced** | `src/mnld/` does what the recording shows the stock daemon doing: power-on handshake, NVRAM and calibration reads, `/dev/gps`, three numeric ioctls, three termios probes, the start-up frame, the engine download, the engine start burst, one frame group per chip epoch with its NMEA write and `state` read, and the shutdown.  The frame payloads are built as libmnl builds them (`SPEC.md` §7.2).  It decodes the measurement and navigation frames and computes its own GPS fix (`SPEC.md` §10).  Install it with `MTKOSS_COMPONENTS := ... gnss`. |
| `lib/libmnl.so` | **keep closed** | The navigation engine.  This component does not load it and does not export its symbols; the daemon reads the engine image and two tables out of it at run time (offsets and hashes in `gnss.conf`), and the differential tests call it to check the codec and the transmitted frames byte for byte.  Replacing it means replacing the measurement and ephemeris math inside it, which is the point of `ephemeris.c`/`pvt.c` — but that is not a drop-in library yet. |
| `lib/hw/gps.<platform>.so`, `bin/mtk_agpsd`, `bin/slpd`, `bin/wifi2agps` | not this stream | Owned by `components/gps`; the daemon talks to the HAL socket only. |
| kernel `/dev/stpgps` driver, WMT/STP | unchanged | Specified in `SPEC.md` §1; no kernel edits. |
| legacy `gps.c` driver (sysfs + `/dev/gps`) | **built on this phone**, unchanged | The recording and the kernel config settle it (`SPEC.md` §1.6): `CONFIG_MTK_GPS_SUPPORT=y` selects `MTK_GPS`.  The daemon uses its `pwrctl`, `state` and `/dev/gps`. |

## What is proven, and how

Proven by execution, in `tests/`, on a host without a phone:

1. **The codec matches the blob.**  Encoder, deframer and payload obfuscation
   are compared with the stock `libmnl.so` functions called by address under
   `run32`; the bytes and the per-byte return values are identical, including
   escapes, zero-length payloads and the recorded start-up vector.
2. **Every byte of a real session decodes.**  The recorded cold session's
   `/dev/stpgps` traffic (121757 bytes AP -> chip, 125344 bytes chip -> AP) and
   the warm session's (73990 / 24340) decode with zero bytes outside frames and
   zero checksum failures (`NOTES-recording.md` §1).  That also proves the
   splitter, because the receive deframer cannot decode the large
   AP -> chip frames.
3. **The daemon sends the recorded structure.**  Under the emulated chip the
   frames it writes -- ids, order and payload sizes -- are exactly
   `tests/mnld_tx_expected.txt`, which is the recording's structure.  The NMEA
   sentence set and order are the recording's.  The order of its device
   operations (power-on before the chip device, chip before NMEA device, NMEA
   before the first frame, stop frame before power-down, `state` off last, the
   three ioctls in the order 11/10/9 with the values 3/0/1) is checked against
   the recording.
4. **The frames are the stock library's.**  `tests/mnld_diff.sh` runs the
   stock `mnld` + `libmnl.so` and the open daemon under the emulator with the
   same synthetic NVRAM record, chip (id `0x0321`) and date.  The 70 frames
   from `0x08`/106 through the download, the burst and the first cycle to
   the first `0x08`/2 are byte for byte the same, except the `0x01`/17 time
   field, which agrees within 3 s; `0x08`/106 is also the same for five
   other TCXO frequencies and LNA modes.  The download split (two halves for
   a chunk with 14 or more escaped bytes) and the fragment count follow from
   the image, as in `func_521c`.
5. **The emulated kernel answers what the real one answers.**  Each answer the
   test shim gives is cited against the kernel source in `AUDIT.md` §8, and one
   of them found a real defect: the three numeric ioctls return their value as
   the syscall's return code, not through the parameter, so the daemon had to
   read the return value.

6. **The measurement path reads the chip's fields as libmnl does.**  The
   stock dispatcher and parser (`0x95c4`, `0x7b40`) are fed random `0x29` and
   `0x28` payloads and every field `chip_meas_decode` returns is found in the
   engine's records; the stock transmit-time function `0x34170`, the
   sync-level function `0x345f4` and the word parity check `0x83d14` give the
   same results as `src/` on thousands of random inputs
   (`tests/test_meas.c`).
7. **Frames of a made-up sky give the made-up position.**  `tests/sky.c`
   builds the frames a chip would send for a made-up receiver and 24 made-up
   orbits (obfuscated as the chip does).  Decoding them, building the
   ephemerides from the navigation words and solving gives the position within
   1 m, the receive time within 10 ns, and every transmit time within 20 ps, at
   three places and times (including the end of a week); with fewer than four
   satellites, without ephemerides or without code lock there is no fix.  The
   daemon test runs the same sky through the emulated chip and checks the GGA
   and RMC sentences.
8. **The stock engine forms the same pseudoranges.**  Outside the test suite,
   the whole stock engine (`mnld` + `libmnl.so` under the emulator) was fed
   the same kind of made-up sky; 385 pseudoranges read in it with a debugger
   agree with `(t_rx - t_tx) * c` from the decoded fields within 0.5 mm
   (`SPEC.md` §10.4).  The engine itself did not produce a fix in that run, so
   its position output was not compared.
9. **The recording agrees, by counts.**  With the receive obfuscation undone,
   every recorded `0x29` block has a valid system byte, every `0x28` tick is
   1000 ms after the last, and every cycle's `0x2c` repeats it
   (`NOTES-recording.md` §3.5).  No recorded value is used or reproduced.

Proven by reading only (the blob's disassembly, cited in `SPEC.md`): the
`0x14..0x4d` payload maps, the frame builder/serialiser and the HAL message
handlers.

Not proven: that the phone boots and fixes.  The transmitted frames are the
stock library's for the same inputs, but what most of their fields mean to
the chip is not known, the per-satellite fields stay empty because the daemon
does not run libmnl's tracking state, and whether the chip then tracks has
not been seen.  The measurement units are the
ones libmnl applies; that the real chip, with satellites in view, fills them so
(and sends `0x2a`/`0x2b` navigation words the way libmnl reads them) has not
been seen: the recording is indoors, where no channel reaches the
synchronisation level a pseudorange needs.

## How to build

In an Android 11 tree, with mtk-oss wired in as usual:

```make
MTKOSS_PLATFORM   := mt6737t
MTKOSS_COMPONENTS := gnss gps
include hardware/mtk-oss/mtk-oss.mk
```

That defines `libgnss_oss` (static: codec, ephemeris, PVT), `mnld` (installed
to `/system/xbin`) and `mnldcheck` (a test helper).  The daemon needs
`libmtkoss_config`, `liblog` and `libcutils`.

Without the tree, for the tests:

```
source tools/emu/env.sh          # sets ARMCC, RUN32 and the sysroot
$ARMCC components/gnss/src/chip_stream.c components/gnss/src/ephemeris.c \
    components/gnss/src/pvt.c components/gnss/src/gnss_fix.c components/gnss/src/mnld/*.c \
    common/config/mtkoss_config.c -Icomponents/gnss/src -Icomponents/gnss/src/mnld \
    -Icommon/config -o /tmp/mnld -llog -lm
```

## How to run the tests

```
source tools/emu/env.sh
components/gnss/tests/run.sh /tmp/out-gnss
```

`tests/run.sh` calls `tests/run_codec.sh` (codec/ephemeris/PVT, the
measurement path against the stock functions, the made-up sky),
`tests/mnld.sh` (the daemon against the emulated chip, then again with the
emulated chip tracking the made-up sky) and `tests/mnld_diff.sh` (the
daemon's frames against the stock `mnld` + `libmnl.so` from
`MTKOSS_SYSROOT`, both on `tests/stock_shim.c`).  They need `python3` for
the world setup and the checks, and no phone.

## What is only read in the disassembly

- the payload maps of command ids `0x14..0x4d` and their destination offsets;
- what the fields of the transmitted frames mean to the chip (`SPEC.md`
  §7.2 has where each byte comes from, not why);
- the meanings of the source addresses the stock daemon passes to its
  builders;
- the HAL message handlers on the stock side of the sockets (the replacement
  only needs the ids and sizes, which the recording gives).

## What a recording outdoors with satellites would settle

1. That the real chip's `0x29` fields carry what libmnl reads from them
   (`SPEC.md` §10.3) once channels are synchronised, and that `0x2a`/`0x2b`
   carry the navigation words in the format of §10.5.  The daemon log line
   `epoch tick=... channels=... usable=... fix=...` shows it directly.
2. Whether the fix is right: compare the daemon's GGA with the stock daemon's
   at the same place (two runs, one per daemon).  The receive-time choice and
   the missing smoothing can make it noisier than the stock one, not biased.
3. What `0x37`, `0x3b`, `0x41`, `0x4b`, `0x4d` carry in a session with
   navigation data (none appear indoors).
4. Whether the chip tracks with the empty per-satellite fields of `0x01`/17
   (the recording indoors never shows them filled, so it has not been seen
   either way).

## Risks on the first boot

1. **Library version.**  The image and the tables are read from
   `/system/lib/libmnl.so` and checked by hash.  A different library version
   fails the check: the download is skipped and the table fields of
   `0x08`/106 are zero (logged as `hash ... does not match` and
   `config frame: clock fields missing`).  The chip will then stay silent.
2. **Chip id.**  Read from `persist.mtk.wcn.combo.chipid` (or `chip.id`).
   `0x0321`, `0x0335` and `0x0337` are listed (SPEC.md §7.4); only `0x0321` has
   run on a phone.  For another chip no image is downloaded and the log says so.
3. **The HAL may not talk.**  The daemon binds `/data/gps_mnl/hal2mnld` and
   `mnld2hal`; if the running HAL expects the stock daemon's exact message set
   and timing, callbacks may not fire.  The daemon accepts both HAL encodings
   (one-byte codes and id-first messages), and sends a status message on init,
   start and stop.  Aiding messages are logged, not applied, so AGPS-assisted
   starts will not happen.
4. **First fix needs broadcast ephemerides.**  There is no aiding: the daemon
   needs subframes 1-3 of at least four satellites from `0x2b` (about 30 s
   with a clear sky), and nothing is cached across sessions.  If the real
   chip does not send `0x2b` as libmnl reads it, there is no fix at all, and
   the log shows `usable=` channels without `fix=1`.
5. **The cached data files are not rewritten.**  A phone that alternates
   between the stock daemon and this one keeps the stock files; the reverse
   (stock daemon after this one) sees files older than it expects.  Delete-aid
   requests truncate them.
6. **The binary name may differ.**  The stock blob is `xbin/mnld` in the
   phone's Android 6 tree, but the recorded process calls itself `mnld.real`,
   so the LineageOS init service may exec `/system/bin/mnld.real`.  Check the
   service definition before flashing: if it names `mnld.real`, install the
   module under that name (`LOCAL_MODULE := mnld.real`, `bin/mnld.real` in
   `component.mk`), otherwise the stock binary keeps running.
7. **`pwrctl`/`state` power sequencing.**  The daemon writes `"2"` then `"0"`
   around the session; if the legacy driver's power callback is what the combo
   chip needs to be up, the order here is the one the recording shows, but no
   hardware was observed.

## How to go back to the stock blob

Remove `gnss` from `MTKOSS_COMPONENTS` (and from `MTKOSS_BUILD_COMPONENTS`) and
rebuild: `mtk-oss.mk` stops installing `mnld` and stops listing `xbin/mnld` as
replaced, so the vendor blob is copied again.  Nothing else on the phone is
modified by this component: the socket paths, the cached files and the sysfs
values it writes are the ones the stock daemon writes too.  The stock
`libmnl.so` was never touched and is not needed by the replacement, so no file
has to be restored from a backup.
