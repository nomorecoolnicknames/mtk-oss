# The phone recording: what the stock mnld does

This file reports what one recording of the stock `xbin/mnld` on the CT07
contains: framing, command ids, sizes, the order of operations on the device
nodes and the files, and where the static analysis in `SPEC.md` was wrong.  It
carries counts and structure only: no payload bytes, no timestamps of the
phone's own clock, no position, nothing derived from the cached aiding data.
The recording itself is never committed.

## 0. What the recording is and how it was read

`strace -f -tt -x -s 65536` of the stock daemon from boot, with `read`, `write`,
`pread64`, `pwrite64`, `ioctl`, `lseek`, `openat`, `close`, `sendto`,
`recvfrom`, `sendmsg`, `recvmsg` and `connect`.  Two GPS sessions were started
and stopped through the framework: a cold one and, after it, a warm one.  The
phone stayed indoors, so there is no fix and no tracked satellite.

The trace was parsed into one byte stream per (path, direction, session)
(`trace_parse.py` in the scratch area, not part of this component), then every
byte of the two `/dev/stpgps` streams was decoded with this component's own
codec:

    tools: a small host program that pushes the stream through
           chip_splitter_pop() and chip_decode_message()
    wiring: the same chip_stream.c the tests use

Frames are split across `read()`/`write()` boundaries and both directions are
length-delimited, so the decoder is fed byte streams, not records.

The second half of a strace `<unfinished ...>` line carries the data of the
syscall; joining the two halves before parsing is not optional: without it, 329
reads and 347 writes are missing and the totals are half of what the kernel
actually saw.

## 1. Framing: every byte accounted for

| session | direction | bytes | frames | bytes outside frames | checksum failures |
|---|---|---:|---:|---:|---:|
| cold  | AP -> chip | 121757 | 2143 | 0 | 0 |
| cold  | chip -> AP | 125344 | 2175 | 0 | 0 |
| warm  | AP -> chip | 73990  | 463  | 0 | 0 |
| warm  | chip -> AP | 24340  | 453  | 0 | 0 |

So the frame layout in `SPEC.md` §2.2 holds for the real stream in both
directions: `AA F0`, stuffed `len|type|payload|checksum`, `AA 0F`, with
`len_field = payload_len + 4` and the checksum over the length field, the type
and the payload.  Nothing else is on the wire: no delimiters between frames, no
keep-alive bytes, no retransmissions visible to userspace.

`chip_decoder_t` (the stock receive deframer with its 512-byte ring) cannot
decode the AP -> chip stream: 45 of its frames carry more than 1014 payload
bytes and the ring wraps.  `chip_splitter_t` in the codec is the unbounded
splitter both directions need; the tests cover it.

Reads and writes split frames arbitrarily.  Examples from the cold session:

- the chip -> AP stream arrives in `read()` calls of 512 bytes, and the tail of
  a `0x2c` frame comes back in a second call of 31 or 32 bytes, so a frame is
  regularly cut in two;
- the AP -> chip stream writes one frame per `write()` during the download
  (1412..1423 wire bytes) but coalesces the seven 1 Hz frames into a single
  199-byte `write()`.

## 2. Command ids seen

AP -> chip (cold session; the warm session has the same set with one tenth of
the cycles):

| cmd | payload | count | note |
|---:|---:|---:|---|
| `0x08` | 106 | 1 | start-up configuration, first frame sent |
| `0x0c` | 1402 | 42 | engine download fragments |
| `0x0c` | 702 | 2 | the same download, half-size fragments in the middle |
| `0x0c` | 1242 | 1 | last download fragment |
| `0x05` | 5 | 6 | subcommand; first one right after the download |
| `0x05` | 9 | 1 | first frame of the post-download burst |
| `0x05` | 2 | 299 | once per 1 Hz cycle plus one at stop |
| `0x00` | 4 | 298 | once per cycle, a 32-bit counter |
| `0x01` | 17 | 298 | once per cycle |
| `0x03` | 2 | 298 | once per cycle |
| `0x03` | 94 | 298 | once per cycle |
| `0x04` | 28 | 1 | one-time, in the post-download burst |
| `0x08` | 10 | 298 | once per cycle |
| `0x08` | 4 | 1 | one-time, in the post-download burst |
| `0x08` | 2 | 1 | once per cycle, answered by `0x14`/4 |
| `0x1c` | 0 | 298 | once per cycle: the tick that asks for measurements |

Chip -> AP (cold session):

| cmd | payload | count | note |
|---:|---:|---:|---|
| `0x31` | 10 | 1 | answer to the `0x08`/106 frame |
| `0x32` | 2 | 45 | one per download fragment |
| `0x2c` | 44 | 298 | one per cycle |
| `0x28` | 8 | 297 | one per cycle |
| `0x29` | 57 | 1236 | 3..7 blocks per cycle |
| `0x30` | 57 | 297 | one per cycle |
| `0x14` | 4 | 1 | answer to the `0x08`/2 frame |

The per-cycle count of `0x29` blocks over the 297 cycles of the cold session:
3 blocks in 89 cycles, 4 in 105, 5 in 71, 6 in 30, 7 in 2.  Nothing in the
recording varies with a satellite count, so indoors the engine still produces
measurement blocks; they are not measurements of a tracked satellite.

The warm session repeats this set exactly (58 cycles, the same one-time
frames and the same 45 download fragments).

Ids the codec does not know: none in the chip -> AP direction.  In the
AP -> chip direction every id is outside the recovered receive table
(`SPEC.md` §5.2 covers `0x14..0x4d` from the chip): `0x00`..`0x0c` are below the
range, and `0x1c` is in it but only as an outbound id with an empty payload,
which `SPEC.md` §5.3 already records.  The replacement daemon logs them as
unknown rather than pretending to parse them.

## 3. Where the recording disagrees with the static analysis

### 3.1 Command `0x30` carries 57 bytes, not 61

`SPEC.md` §5.2 said `0x30` has a 61-byte payload; every one of the 297 recorded
frames carries 57.  The disassembly explains the 61: at `libmnl.so:0x9c4c` the
handler loads `movs r7, #61` and sets the destination to `S+0xf80+0xa`; at
`0x9cae` it compares the received length with `r7` and skips the copy when the
payload does not fit.  61 is the size of the destination buffer, not the
length of the frame.

`chip_decode_message()` now treats `0x30` as a variable-length id (0..61 bytes,
`expected_len = 0`) instead of demanding 61, and the differential test drives
the stock dispatcher with 57 bytes and compares the destination bytes, so the
change is checked against the blob rather than against this reading.

### 3.2 The AP -> chip direction carries frames far above the receive cap

`SPEC.md` §2.2 derived a maximum frame size of "just under 512 bytes" from the
deframer ring and noted the 1014-byte validator cap.  That is the *receive*
path.  The recorded AP -> chip stream has 45 frames of 702..1402 payload bytes
(wire 708..1424 bytes): the stock sender checks `length < 0x800`
(`func_9424`), not the receive limits.

The codec keeps `CHIP_MAX_PAYLOAD` for the receive side and adds
`chip_splitter_t` with `CHIP_SPLITTER_PAYLOAD_MAX` for either direction; the
tests include 1402-byte payloads, escapes, and byte-at-a-time feeding.

### 3.3 The legacy sysfs driver is built on this phone

`SPEC.md` §1.6 said `/sys/class/gpsdrv/gps/*` does not exist on the CT07
because `CONFIG_MTK_GPS` is not set.  The recording shows otherwise: all five
attributes (`status`, `pwrctl`, `suspend`, `state`, `pwrsave`) open and accept
writes for the whole session, and the `state` attribute is read once per
second (363 opens).

The kernel sources say the same: `arch/arm64/configs/ct07_go_defconfig:264`
sets `CONFIG_MTK_GPS_SUPPORT=y`, and `connectivity/Kconfig:278-280` makes that
option `select MTK_GPS`, so `connectivity/gps/Makefile:51`
(`obj-$(CONFIG_MTK_GPS) += gps.o`) does build `gps.c`.  The earlier reading
looked for `CONFIG_MTK_GPS` in the config file, where it never appears because
it is selected.

Consequence for this component: the `pwrctl`/`state` writes in §7 are part of
the contract on the CT07, not optional knobs, and the test emulates them.

### 3.4 Two sockets, three encodings

`components/gps/SPEC.md` §5.1 lists one-byte lifecycle codes *and* messages
whose first word is an id, and that is what the recording shows on the HAL
socket: seven single-byte codes (`0x00` twice, `0x03` at each start, `0x02` at
each stop) and eight 1024-byte messages with `0x83` (set id, six times) and
`0x84` (SUPL server, twice) at offset 0.

The `{u32 1, u32 id, u32 arg}` 12-byte form and the 48-byte `0xfc` message are
on a *different* socket, the one to `mtk_agpsd`: it asks for a set id
(`0xe9`) and a reference location (`0xea`), and mnld forwards both to the HAL.
An earlier reading of the trace put these on the HAL socket; they are not.

The replacement daemon accepts both HAL encodings (it has to: the framework's
AGPS calls reach mnld that way) and does not open the AGPS socket (§8.2).

### 3.5 Measurement block `0x29`: the payloads are obfuscated

`SPEC.md` §5.2 has byte 0 as the channel slot (`0..0x24`) and byte 1 as a remap
flag.  Over the 1236 recorded `0x29` blocks, byte 1 takes exactly 32 values
(`2, 10, 18, ... 250`: `2 + 8k`), and byte 0 takes 10 values, none of them a
small slot number in the sense of a satellite index.

Settled (`SPEC.md` §10.1): after the engine download the chip obfuscates every
payload and libmnl undoes it with `0x958e`.  The 32 values `2 + 8k` are exactly
the obfuscated images of 0..31.  After undoing it (counts only; no value of the
recording is reproduced here):

| check | cold session | warm session |
|---|---|---|
| `0x29` blocks with a one-bit system byte (1..32) | 1236 of 1236 | 234 of 234 |
| `0x29` slot values | 10 distinct: eight channel slots below 37, plus 37 and 48 once per cycle (the chip-specific blocks of `0x9908`) | same shape |
| state byte values | 3 distinct (3, 5, 6) | same |
| blocks with a sync level of 10 or more (needed for a pseudorange) | 0 | 0 |
| `0x28` ticks 1000 ms after the previous one | 296 of 296 | 56 of 56 |
| per-cycle `0x2c` whose bytes 0..3 repeat the `0x28` tick | 297 of 297 | 57 of 57 |

Indoors no channel reaches the synchronisation level the engine needs for a
pseudorange, so neither the stock engine nor the replacement can fix on this
recording, which matches its NMEA ("no fix").

## 4. What the daemon does when a start is requested (cold)

The sequence below is the cold session, from the framework's start request to
the first measurement block.  Times are the distance from the chip open, not
wall clock.

1. `open("/sys/class/gpsdrv/gps/pwrctl")`, `write("2")`; the descriptor stays
   open for 340 ms and is then closed.  This is the power-on step.
2. `open("/data/misc/gps/mnl.prop")` and `open("/sbin/mnl.prop")`: both
   `ENOENT` on this phone.
3. `open("/sys/class/BOOT/BOOT/boot/boot_mode")`, read 2 bytes (`"0\n"`:
   normal boot).
4. NVRAM: `APCFG/APRDEB/GPS` is opened, closed, and opened again; libnvram
   scans the record byte by byte, then seeks to offset 52, reads 2 bytes and
   finally reads the 52-byte record.  `APCFG/APRDCL/FILE_VER` is read twice at
   offsets 3774 and 3844 (70 bytes each, then 4 bytes).
5. `open("/data/nvram/md/NVRAM/CALIBRAT/EL6N_000")`, read 16 bytes.
6. `open("/dev/stpgps", O_RDWR|O_LARGEFILE)` (no `O_NONBLOCK`, no read of the
   WMT status first).
7. `ioctl(fd, 11)`, `ioctl(fd, 10)`, `ioctl(fd, 9)` in that order, in this
   order of return values: 3, 0, 1.  These are `COMBO_IOC_CO_CLOCK_FLAG`,
   `COMBO_IOC_RTC_FLAG` and `COMBO_IOC_D1_EFUSE_GET`
   (`stp_chrdev_gps.c:46-51`).  The co-clock flag is 3 on this phone; the D1
   efuse ioctl returns a value, so `CONFIG_ARCH_MT6735` is selected in this
   build.
8. `open("/dev/gps")`.
9. Cached data: `ARC.BIN` (three opens, 4 then 44 then 16 bytes),
   `mtkgps.dat` (28960 bytes), `BEE.BIN` (512 bytes), `cache.dat` (28960
   bytes).  `gps.conf`, `wcn.txt`, `RefLoc.txt`, `heading_fix.txt`,
   `STDTESTIF.BIN`, `EPO.DAT` are tried and missing.
10. `write("/sys/class/gpsdrv/gps/state", "2")`.
11. Three termios probe rounds on `/dev/stpgps`, each `TCGETS`, `TCSETS`,
    `TCFLSH` with `B115200`; all nine calls fail with `ENOTTY` because the STP
    character device has no termios.  Round one comes before the first frame,
    round two before the download, round three after it.
12. First frame: `0x08`/106 (wire 116 bytes).  The chip answers `0x31`/10.
13. Engine download: 45 frames `0x0c`, payload = 2-byte little-endian sequence
    number (1..45) followed by 1402, 702, 702, then 1402-byte blocks and a
    final 1242; 61440 body bytes in total.  Each frame is written on its own
    and answered by a `0x32`/2 frame carrying the same sequence number.
    The source of the 61440 bytes is unknown: they equal neither the
    `mtkgps.dat` nor the `cache.dat` image the daemon read a few milliseconds
    earlier, and no file of that size is opened.  It follows the log line
    "BEE init ok".
14. `0x05`/5 (wire 15 bytes), answered by `0x2c`/44 (54 wire bytes).
15. AGPS: `$PMTK764` to `mnl_to_agps` (41-byte datagram), `mnl_nlp.dat` read
    (48 bytes), a 12-byte message `0x7b` to the same socket.
16. The post-download burst, one 345-byte write: `0x05`/9, five more `0x05`/5,
    `0x00`/4, `0x01`/17, `0x03`/2, `0x03`/94, `0x04`/28, `0x08`/10, `0x08`/4,
    `0x1c`/0, `0x05`/2.
17. First NMEA write to `/dev/gps`: 326 bytes, eight sentences.
18. `BEE.BIN` is now read whole (2.5 MB in 4096-byte blocks, the last two
    short); nothing is written to the chip while this happens.
19. From here the 1 Hz cycle repeats (§6).

## 5. The warm start

The warm session repeats this sequence step for step: the same power-on
handshake, the same NVRAM and calibration reads, the same ioctls with the same
values (3, 0, 1), the same three termios rounds, the same 45-fragment download
of the same 61440 bytes, and the same post-download burst.  The first 60 frames
of the two sessions are identical in id, order and size.

What differs is only how long the session runs (297 cycles against 58) and the
contents of the cached files, which the first session wrote back at its stop.
So the "warm" start is not a lighter start: the engine download happens every
time.

## 6. The 1 Hz cycle

Each cycle, in this order:

1. `read(/dev/stpgps, 512)` returns 477..512 bytes: one `0x28`/8, three to
   seven `0x29`/57, one `0x30`/57.  A second read returns the `0x2c`/44 that
   did not fit.
2. `write(/dev/stpgps)` of the 199-byte group: `0x00`/4, `0x01`/17, `0x03`/2,
   `0x03`/94, `0x08`/10, `0x1c`/0, `0x05`/2.  The write size is 199 or 200
   bytes depending on whether an escape is needed; the group is one write, not
   seven.
3. `write(/dev/gps)` of 326 bytes of NMEA.
4. `open` and `read` of `/sys/class/gpsdrv/gps/state` (1 byte, `"2"`).
5. In some cycles, `0x08`/2 (wire 12) answered by `0x14`/4 (wire 14) right
   after the group.

Nothing else touches the chip between cycles.

## 7. Shutdown

1. `read(/dev/stpgps)` is interrupted by `SIGUSR1`, the daemon's own thread
   teardown signal.
2. `write(/dev/stpgps)` of `0x05`/2 (12 wire bytes).  No answer is read: the
   chip is not asked to confirm the stop.
3. The cached data is written back: `mtkgps.dat` 28960 bytes (28 writes of
   1024 and one of 288), `cache.dat` 28960 bytes (seven writes of 4096 and one
   of 288), `mnl_nlp.dat` 48 bytes.  All three are truncated and rewritten,
   which is why `mtkgps.dat` and `cache.dat` are 28960 bytes at every start.
4. `close("/dev/gps")`, then `close("/dev/stpgps")`.
5. `write(pwrctl, "0")`, `write(state, "0")`.
6. One 1024-byte message `0x41` to `mnld2hal` (the HAL learns the daemon is
   going away and emits its session-end status).
7. One 8-byte message to `mnl_to_agps`.

The warm session's stop has the same shape.

## 8. The two other interfaces

`SPEC.md` §8 documents both in full; what the recording adds:

### 8.1 `/dev/gps`

mnld writes NMEA text to `/dev/gps`; the GPS HAL reads it back.  One write per
second, 326 bytes, always the same eight sentences in this order:

    $GNGGA 69 bytes, $GPGSA 45, $GLGSA 45, $GPGSV 17, $GLGSV 17,
    $GNRMC 71, $GNVTG 39, $GNACCURACY 23   (each including CR LF)

`$GNACCURACY` is MediaTek's own sentence.  With no fix the position fields are
constant placeholders and the status is "no fix"; the sentence set and the field
layout are what the HAL parses (`components/gps`, `nmea.c`).

### 8.2 The HAL and AGPS sockets

- `/data/gps_mnl/mnld2hal`: mnld sends 1024-byte datagrams whose first
  little-endian word is the id; the rest is zero-padded.  Fourteen in the
  recording: `0xe9` (request set id) six times, `0xea` (request reference
  location) six times, and `0x41` (daemon going away) once per session.
- `/data/gps_mnl/hal2mnld`: mnld reads this socket with `read()` into a
  1024-byte buffer.  Seven one-byte lifecycle codes (`0x00` twice before the
  first start, `0x03` at each start, `0x02` at each stop) and eight 1024-byte
  messages with the id in the first word: `0x83` (set id) six times and `0x84`
  (SUPL server) twice.  This is exactly the encoding of
  `components/gps/SPEC.md` §5.1.
- `/data/agps_supl/*`: the AGPS daemon link.  From it, 48-byte messages with
  `0xfc` as the second word every two seconds before a session, and 12-byte
  `{u32 1, u32 id, u32 arg}` messages (`0xe9`, `0xea`) during one.  To it,
  eight-byte and multi-byte messages with ids `0x78`, `0x7b`, `0x84`, `0x96`
  and `0x98` (including the `$PMTK764` capability query) and one `$PMTK010,001`
  notice to the HAL.  The replacement daemon does not open this socket
  (`SPEC.md` §9.4).

## 9. Against the emulated start-up vector of the previous round

`tests/startup_vector.h` records what the stock library sent in an earlier
emulated run (a shim that answered the chip).  Compared with this recording:

| | emulated vector | recording |
|---|---|---|
| `0x08`/106 first frame | yes | yes |
| `0x0c` fragments | 28 | 45 |
| download body | not measured | 61440 bytes |
| `0x05`/5 after the download | yes | yes |
| post-download burst (`0x05`/9, `0x00`/4, `0x01`/17, `0x03`/2, `0x03`/94, `0x04`/28, `0x08`/10, `0x08`/4, `0x1c`/0, `0x05`/2) | absent | present |
| the 1 Hz cycle | absent | 297 cycles |
| `0x2c`/44 answer to `0x05`/5 | yes | yes |
| `0x32`/2 answer per fragment | yes | yes |
| termios probe rounds | not modelled | three, all `ENOTTY` |
| `0x31`/10 answer to `0x08` | yes (synthetic) | yes (real) |

The vector is therefore correct as far as it goes and incomplete: the shim
stopped the run before the start request finished, so the frames that arrive
after the download never happened.  The fragment count differs because the
download source differed, which is exactly the open question in §4.11.

## 10. What is still unknown, and what would settle it

1. The source and content of the 61440-byte engine download.  A run of the
   stock daemon with its debug logging at a level that names the buffer, or a
   disassembly of `func_6534`'s caller, would settle it.
2. The payload fields of `0x00`, `0x01`, `0x03`, `0x04`, `0x05`, `0x08` and
   `0x1c`.  The sizes are known and reproduced; the contents are not, so the
   replacement sends zero-filled payloads of the same size.
3. The `0x29` field map: settled from the engine (§3.5, `SPEC.md` §10.3)
   except bytes 4, 5, 9..10, 14..17, 19..20 and 41..56.
4. The measurement units: settled from the engine (`SPEC.md` §10.3/10.4);
   that the real chip fills them as the engine reads them needs a session
   with tracked satellites.
5. What the chip replies when a satellite is tracked, and what
   `0x37`/`0x3b`/`0x41`/`0x4b`/`0x4d` look like in a real session: none of
   them appear indoors.

All six need a recording outdoors with a fix.  Nothing here needs the phone to
be reflashed: the same trace with satellites in view answers 1, 4, 5 and (with
a higher debug level) 2 and 3.
