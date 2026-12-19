# NOTES — gnss: the open mnld and the chip stream

State of each closed file this component deals with, what is proven and how,
and what a recording outdoors would still settle.  No phone is attached: nothing
here says "works on the phone".

## State of each blob

| Blob | State | Why |
|---|---|---|
| `xbin/mnld` | **replaced** | `src/mnld/` does what the recording shows the stock daemon doing: power-on handshake, NVRAM and calibration reads, `/dev/gps`, three numeric ioctls, three termios probes, the start-up frame, the engine download, the post-download burst, the 1 Hz frame group with its NMEA write and `state` read, and the shutdown.  Install it with `MTKOSS_COMPONENTS := ... gnss`. |
| `lib/libmnl.so` | **keep closed** | The navigation engine.  This component does not load it and does not export its symbols; the differential tests call it to check the codec byte for byte.  Replacing it means replacing the measurement and ephemeris math inside it, which is the point of `ephemeris.c`/`pvt.c` — but that is not a drop-in library yet. |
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
4. **The emulated kernel answers what the real one answers.**  Each answer the
   test shim gives is cited against the kernel source in `AUDIT.md` §8, and one
   of them found a real defect: the three numeric ioctls return their value as
   the syscall's return code, not through the parameter, so the daemon had to
   read the return value.

Proven by reading only (the blob's disassembly, cited in `SPEC.md`): the
`0x14..0x4d` payload maps, the frame builder/serialiser, the `0x08` start-up
builder and the HAL message handlers.

Not proven: that the phone boots and fixes.  The frames the daemon sends carry
zero-filled payloads where the recording does not reveal the fields
(`SPEC.md` §9.1), so the chip may reject them; and no position is computed
because the measurement units are unknown (`NOTES-recording.md` §10).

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
    components/gnss/src/pvt.c components/gnss/src/mnld/*.c \
    common/config/mtkoss_config.c -Icomponents/gnss/src -Icomponents/gnss/src/mnld \
    -Icommon/config -o /tmp/mnld -llog
```

## How to run the tests

```
source tools/emu/env.sh
components/gnss/tests/run.sh /tmp/out-gnss
```

`tests/run.sh` calls `tests/run_codec.sh` (codec/ephemeris/PVT) and
`tests/mnld.sh` (the daemon against the emulated chip).  The second one needs
`python3` for the world setup and the order checks, and no phone.

## What is only read in the disassembly

- the payload maps of command ids `0x14..0x4d` and their destination offsets;
- the `0x08`/106 start-up builder's field layout (the sizes are known, the
  fields are not);
- the meanings of the source addresses the stock daemon passes to its
  builders;
- the HAL message handlers on the stock side of the sockets (the replacement
  only needs the ids and sizes, which the recording gives).

## What a recording outdoors with satellites would settle

1. The per-channel measurement fields and their units: the `0x29` block's
   layout does not match the static reading even indoors
   (`NOTES-recording.md` §3.5), and only a fix shows what the fields track.
2. Whether the PVT path can be closed: with 1 and a decoded ephemeris, the
   observations for `pvt.c` become computable and the daemon can emit a real
   fix.
3. What `0x37`, `0x3b`, `0x41`, `0x4b`, `0x4d` carry in a session with
   navigation data (none appear indoors).
4. The payload fields of the periodic frames (`0x00`, `0x01`, `0x03`, `0x04`,
   `0x05`, `0x08`, `0x1c`) if the daemon's debug log names them, or a
   disassembly of the builders.

## Risks on the first boot

1. **Zero-filled payloads.**  The chip may ignore or reject the start-up
   configuration frame and the 1 Hz group, so the engine may not produce
   measurements.  Symptom: no chip frames at all after the first writes.  The
   fix is a recording, not a code change.
2. **The engine download is skipped** unless the device names an image
   (`chip.download_file`).  The stock daemon downloads 61440 bytes at every
   start; without them the engine may stay idle.
3. **The HAL may not talk.**  The daemon binds `/data/gps_mnl/hal2mnld` and
   `mnld2hal`; if the running HAL expects the stock daemon's exact message set
   and timing, callbacks may not fire.  The daemon accepts both HAL encodings
   (one-byte codes and id-first messages), and sends a status message on init,
   start and stop.  Aiding messages are logged, not applied, so AGPS-assisted
   starts will not happen.
4. **No position.**  Even with a good sky the daemon reports "no fix", because
   it does not convert measurements into observations yet.  That is a
   limitation, not a regression: the stock daemon does fix.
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
