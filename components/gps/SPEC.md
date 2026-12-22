# GPS HAL specification — `gps.<platform>.so` and the mnld protocol

Reference platform: MediaTek MT6737T (MT6735/MT6737 family), MT6625L
connectivity combo, arm64 MediaTek 3.18 kernel, 32-bit Android userspace
(LineageOS 18.1 / Android 11).  The blob under study is the stock 32-bit ARM
legacy `gps.h` HAL built for Android 6.0; the replacement is built for the
target architecture of the tree.

Everything below has one of these evidence kinds:

- **blob 0x…** — address in the stock `gps.<platform>.so` (or `mnld` where
  stated), read from disassembly of the stock binary;
- **probe** — observed by running the stock HAL under the emulation shim;
- **AOSP `file:line`** — Android 11 source path relative to the Android tree
  (`hardware/...`, `frameworks/...`, `system/...`);
- **kernel `file:line`** — relative to the 3.18 kernel tree
  (`drivers/...`, `arch/...`);
- **guess** — marked as a guess, with what would settle it.

No phone was attached.  "Tested" means the stock module and the replacement
were run under `run32` against the same emulated `/dev/gps` and property
answers; nothing here was run against the MT6625L on hardware.

---

## 1. What is replaced and what stays closed

The HAL is a pure proxy.  It implements no positioning: `libmnl.so` is the
engine, `mnld` owns `/dev/stpgps` and forwards the engine's messages, and the
HAL

- forwards framework calls to `mnld` over the AF_UNIX datagram socket
  `/data/gps_mnl/hal2mnld`,
- receives mnld traffic on `/data/gps_mnl/mnld2hal`,
- parses NMEA sentences read from `/dev/gps` itself and turns them into
  `location_cb`, `sv_status_cb` and `gnss_sv_status_cb` callbacks,
- implements the mnld protocol for AGPS, RIL, NI, SUPL certificates,
  measurement and navigation interfaces,
- downloads EPO files in the stock binary (curl + OpenSSL + zlib); the
  replacement does not (see "Deliberate differences").

| blob | state | where |
|---|---|---|
| `system/lib/hw/gps.<platform>.so` | **replaced**, differential-tested in emulation | this document, `src/`, tests |
| `system/xbin/mnld` | **kept closed** — transport/glue; the replacement speaks its socket protocol | §5 |
| `system/lib/libmnl.so` | **kept closed** — the position engine (NMEA/PMTK/AGPS/EPO algorithm) | §5 |
| `system/bin/mtk_agpsd` | **kept closed** recommended (needs ICU shim); can be deleted with its init service if assisted/SUPL GPS is not wanted | §6 |
| `system/bin/slpd` | **kept closed** recommended (SUPL/TLS/ULP/RRLP transport for agpsd); deletable together with agpsd | §6 |
| `system/bin/wifi2agps` | **kept closed** recommended (nl80211 scan/association collector for agpsd); deletable with agpsd | §6 |

Standalone fixes need only the kernel `/dev/stpgps`, `mnld` + `libmnl.so`,
`/dev/gps` NMEA delivery and this HAL.  `mtk_agpsd`, `slpd` and `wifi2agps`
are not on that path; they add SUPL/AGPS assistance and WiFi-based aiding.
If they are removed, delete the three init services and drop the ICU shim if
nothing else needs it; do not remove `mnld` or `libmnl.so`.

The HAL itself needs `mnld` running and listening on
`/data/gps_mnl/hal2mnld`; the replacement sends the same one-byte lifecycle
commands and 1024-byte buffered commands to that socket.

---

## 2. Exported surface

### 2.1 ELF and module entry

| item | value | evidence |
|---|---|---|
| ELF | ELF32 ARM EABI5, DYN, stripped, 87816 bytes (reference stock file) | `readelf` |
| module symbol | `HMI`, 128 bytes at 0x16004 | blob 0x16004 |
| `tag` | `0x48574d54` (`HARDWARE_MODULE_TAG`) | AOSP `hardware/libhardware/include/hardware/hardware.h` |
| `module_api_version`, `hal_api_version` | 1, 0 | blob 0x16004+4 |
| `id` | `"gps"` (0x11e16) | AOSP `hardware/libhardware/include/hardware/gps.h` (`GPS_HARDWARE_MODULE_ID`) |
| `name` | `"Hardware GPS Module"` | blob |
| `author` | `"The MTK GPS Source Project"` | blob |
| `methods` | 0x1609c, single pointer `open = Thumb 0x4e58` | blob |
| `dso` | 0 | blob |

`open()` (Thumb 0x4e58) allocates 0x44 bytes (`hw_device_t` 64 bytes +
`get_gps_interface` 4), writes `tag = 0x48574454` (`HARDWARE_DEVICE_TAG`),
`version = 0`, `module = &HMI`, `get_gps_interface = 0x4808`; returns 0 even
if `malloc` failed (with `*device` untouched).  The replacement keeps this
behaviour.

`get_gps_interface(dev)` (0x4808) ignores `dev`, creates
`socket(AF_UNIX=1, SOCK_DGRAM=2, 0)`, stores the fd in the send fd
(`g_agps_ctx.send_fd`, GOT 0x15ce4 → `g_agps_ctx` at 0x16fcc) and returns the
`GpsInterface` table at 0x15b60.

### 2.2 Interface tables

| addr | type | members (addresses are Thumb) |
|---|---|---|
| 0x15b60 | `GpsInterface` 0x28 | size, init 0x6e20, start 0xa40c, stop 0x6458, cleanup 0x62fc, inject_time 0x5eb0, inject_location 0x5d50, delete_aiding_data 0x65c0, set_position_mode 0x477c, get_extension 0x50c0 |
| 0x15b28 | `AGpsInterface` 0x1c | init 0x46ac, data_conn_open 0x5780, data_conn_closed 0x55b4, data_conn_failed 0x5634, set_server 0x58ac, data_conn_open_with_apn_ip_type 0x5810 |
| 0x15b44 | `AGpsRilInterface` 0x1c | init 0x4704, set_ref_location 0x5cb4, set_set_id 0x595c, ni_message 0x5acc, update_network_state 0x60e8, update_network_availability 0x59dc |
| 0x15b88 | `GpsNiInterface` 0x0c | init 0x46d8, respond 0x56b4 |
| 0x15b1c | `SuplCertificateInterface` 0x0c | install_certificates 0x5b7c, revoke_certificates 0x5c18 |
| 0x15b04 | `GpsMeasurementInterface` 0x0c | init 0x6758, close 0x6828 |
| 0x15af8 | `GpsNavigationMessageInterface` 0x0c | init 0x68e0, close 0x69b0 |
| 0x15b10 | `GpsXtraInterface` 0x0c | init 0x5014, inject_xtra_data 0x4760 |

The layout matches Android 11 `gps.h` (`hardware/libhardware/include/hardware/gps.h`).
The replacement fills the A11 `sizeof` values in each table.

`get_extension(name)` (0x50c0) compares with `strcmp`/`strncmp(strlen(name))`:

| name | returned table |
|---|---|
| `gps-xtra` | `GpsXtraInterface` (0x15b10) |
| `agps` | `AGpsInterface` (0x15b28) |
| `gps-ni` | `GpsNiInterface` (0x15b88) |
| `agps_ril` | `AGpsRilInterface` (0x15b44) |
| `supl-certificate` | `SuplCertificateInterface` (0x15b1c) |
| `gps_measurement` | `GpsMeasurementInterface` (0x15b04) |
| `gps_navigation_message` | `GpsNavigationMessageInterface` (0x15af8) |
| anything else | NULL (including `gps-debug`) |

Probes confirmed all eight results and the NULL cases.

### 2.3 Callback struct — ABI hazard on Android 11

The stock `init` validates `callbacks->size` against **40** or **44** only
(0x6ea4 compares to 0x2c; 0x6ed6 compares to 0x28; otherwise returns -1 and
logs `Bad callback, size: %d, expected: %d or %d`).  It copies the struct and,
for the 40-byte form, zeroes the extra slot.

Android 11 `hardware/libhardware/include/hardware/gps.h` has **12** members
(`size` + 11 pointers = 48 bytes: it adds `set_system_info_cb` before
`gnss_sv_status_cb`).  `hardware/interfaces/gnss/1.0/default/Gnss.cpp:36-49`
passes `.size = sizeof(GpsCallbacks)` = 48.  The stock HAL therefore rejects
the A11 callback struct; with size 44 the stock HAL treats slot 10 (offset
0x28) as `gnss_sv_status_cb`, which on A11 is `set_system_info_cb`.

Fields used by the stock HAL, relative to its callback copy at 0x16d38:

| off | field | user |
|---|---|---|
| 0x00 | size | checked 40/44 |
| 0x04 | location_cb | 0x9510, 0x984c, 0x76c4 reading `0xeb` |
| 0x08 | status_cb | 0x7a4e, 0x7b18, 0x7b74, 0xa2d4, 0xa2f0 |
| 0x0c | sv_status_cb | 0x95bc, 0x9688, 0xa2f4 |
| 0x10 | nmea_cb | 0x96b8 |
| 0x14 | set_capabilities_cb | 0x7114 |
| 0x18 | acquire_wakelock_cb | 0xa2fc |
| 0x1c | release_wakelock_cb | 0x7a90 |
| 0x20 | create_thread_cb | 0x7008 |
| 0x24 | request_utc_time_cb | 0x7916 |
| 0x28 | gnss_sv_status_cb (44-byte form only) | 0x95bc when callbacks.size == 44 |

**Replacement:** accepts size 40, 44 and 48 (`gps_nmea.h` constants).  For 48
it uses the A11 offsets (`set_system_info` at 0x28 ignored,
`gnss_sv_status` at 0x2c); for 44 it keeps the stock meaning
(`gnss_sv_status` at 0x28).  This is a deliberate extension documented below.

Other structures used by the HAL (verified against Android 11 `gps.h` and the
probe):

- `GpsLocation` 56 bytes: `size` 0, `flags` u16 @4, `latitude` double @8,
  `longitude` double @16, `altitude` double @24, `speed` float @32, `bearing`
  float @36, `accuracy` float @40, pad, `timestamp` i64 @48.  The mnld `0xeb`
  path sets `size = 0x38` (56); the NMEA path leaves `size = 0`.
- `GpsStatus` 8 bytes: `size` @0, `status` u32 @4; size is left 0 on both
  paths in the stock HAL.
- `GpsSvStatus` (40-byte callbacks): `size` is not set (0); `sv_list` entries
  are 0x14 bytes `{size, prn, snr, elevation, azimuth}`; masks follow.
- `GnssSvStatus` (44-byte callbacks): `size = 0x1808 = 6152` (0x95b0),
  `num_svs` @4, `gnss_sv_list` @8, each entry 24 bytes (A11 `GnssSvInfo`:
  svid@4, constellation@6, c_n0_dbhz@8, elevation@12, azimuth@16, flags@20);
  the stock writes the legacy 256-entry size constant but fills the A11 entry
  layout.
- `GpsNiNotification` 0x1120 = 4384 bytes: `size` 0, `notification_id` 4,
  `ni_type` 8, `notify_flags` 0xc, `timeout` 0x10, `default_response` 0x14,
  `requestor_id[256]` @0x18, `text[2048]` @0x118,
  `requestor_id_encoding` @0x918, `text_encoding` @0x91c, `extras[2048]`
  @0x920 (matches `gps.h`).
- `AGpsStatus`: `size` 0, `type` u16 @4, `status` u16 @6, `ipaddr` u32 @8,
  `addr` `sockaddr_storage` @12 (140 bytes total).  The stock uses sizes 12
  (`0xe7`), 8 (`0xe8`), 140 (`0xed`).
- `GpsNavigationMessage` 20 bytes: size 0, prn int8@4, type uint8@5, status
  u16@6, message_id int16@8, submessage_id int16@10, data_length size_t@12,
  data ptr@16.
- `GpsMeasurementCallbacks` in A11 is 12 bytes `{size, measurement_callback,
  gnss_measurement_callback}`; the stock stores two words from the pointer
  and sets an active flag.

---

## 3. Legacy interface behaviour

All interface functions return 0 unless noted; the stock logs through
`__xlog_buf_printf` with tag `gps_mtk` (the replacement emits no log lines).

### 3.1 `init(callbacks)` (0x6e20)

1. If the handled state is already initialised: if the start flag is 0 send
   `0x00` via `mtk_init`; return 0.
2. Validate callback size (40/44; the replacement also accepts 48); copy
   `GpsCallbacks`; clear the 44-byte extra slot for the 40-byte case.
3. Copy callbacks and reset fds to -1.
4. `open("/dev/gps", O_RDONLY)`; on failure return -1 (probe succeeds through
   the shim pipe).
5. `epoll_create(2)`.
6. `mtk_init()` sends the 1-byte `0x00` command to `/data/gps_mnl/hal2mnld`.
7. `socketpair(AF_UNIX, SOCK_STREAM, 0, control)` — internal control bytes:
   0 stop thread, 1 mark started, 2 stop, 3 clear a parser flag, 4 request
   EPO download when an xtra callback exists.
8. `callbacks->create_thread_cb("GPS NATIVE THREAD", gps_state_thread, state)`
   (or `pthread_create` if the callback is absent).
9. Read `/data/misc/gps.conf` for `GNSS_MODE` into an internal mode field; it
   is never sent to mnld.  The stock only uses the mode for internal flag
   bookkeeping.
10. Chip-id probe: `property_get("persist.mtk.wcn.combo.chipid", val, "")`
    up to 21 times, 200 ms apart, while the returned length is not greater
    than 5; when it is greater, compare `val` against the stock known
    string list (extracted into `gps_stock_generated.h` from the user's
    stock binary by `tools/gps-extract.py`; the table itself is not
    committed).  Sets `chip_known`; if not known, reads `GNSS_MODE`.
11. Probe order during init: `CB create_thread name=GPS NATIVE THREAD`,
    then `CB capabilities 1`, and a one-byte `0x00` datagram to hal2mnld;
    `init=0`.

### 3.2 `start()` (0xa40c → 0xa02c)

- Returns -1 if uninitialised.
- Waits in 100 ms steps while already starting.
- `mtk_start()` sends byte `0x03` to hal2mnld; retries `ENOTCONN` up to 6
  times with 1 s sleeps.
- Checks EPO files under `/data/misc/gps` (`EPOHAL.DAT`, `EPO.DAT`), may send
  command `0x34`, unlinks expired files; writes byte 1 to the control
  socketpair to mark the state thread started.
- Emits status callbacks `GPS_STATUS_ENGINE_ON` (3) then
  `GPS_STATUS_SESSION_BEGIN` (1) with `size=0`, calls
  `acquire_wakelock_cb`, sets the start flag.

### 3.3 `stop()` (0x6458)

- Returns -1 if uninitialised; waits while the start flag is 0.
- Sends byte `0x02` to hal2mnld; on error returns -1.
- Writes byte `2` to the control socketpair; returns 0.

### 3.4 `cleanup()` (0x62fc)

- Sends byte `0x01` to hal2mnld (`let MNLD die` in the stock log),
  `usleep(100000)`, writes control byte 0, joins the state thread and closes
  the fds; resets start/state fields.

### 3.5 `inject_time` (0x5eb0)

Buffered 1024-byte message on hal2mnld: u32 `0x46`, then a 24-byte struct at
buffer+4: i64 `time`, i64 `timeReference`, i32 `uncertainty`, 4 pad bytes
zero.  Probe bytes match the stock.

### 3.6 `inject_location` (0x5d50)

Buffered 1024-byte message: u32 `0x47`, then a 32-byte struct at buffer+4:
double `lat` @0, double `lon` @8, float `accuracy` @16; bytes 20..27 are
uninitialised stack in the stock (observed `b5 bb 13 00 81 be dc 1d`), u8 @28
= 0, u8 @29 = started flag, bytes 30..31 from stack.  Also writes the 32-byte
record to `/data/misc/gps/LOCATION.DAT` via `fopen("w")` + `fwrite(32)`.  The
packet is only sent when `send_fd >= 0`; returns 0 except a `clock_gettime`
failure returning -1.  The replacement zeroes bytes 20..27 and 30..31
(SPEC.md "Deliberate differences").

### 3.7 `delete_aiding_data` (0x65c0)

Writes byte `3` to the internal control fd (retrying on `EINTR`) then maps the
flags to a one-byte restart command, ignoring other values:

| flags | byte | log name |
|---|---|---|
| 0x400 | 5 | `MNL_CMD_RESTART_HOT` |
| 0x1 | 6 | `MNL_CMD_RESTART_WARM` |
| 0x7d | 7 | `MNL_CMD_RESTART_AGPS/COLD` |
| 0xffff | 8 | `MNL_CMD_RESTART_FULL` |
| 0x3f | 9 | `MNL_CMD_RESTART_AGPS` |

### 3.8 `set_position_mode` (0x477c)

Does not send anything to mnld.  Logs arguments, computes
`min_interval > 1000 ? min_interval / 1000.0f : 1.0f` into an internal float
at 0x16500, returns 0.

### 3.9 AGPS / RIL / NI / certificates

All buffered 1024-byte messages to `/data/gps_mnl/hal2mnld`.  Builder
primitives: `buff_put_int` (u32), `buff_put_string` (u32 len incl NUL then
bytes), `buff_put_binary` (u32 len then raw bytes), `buff_put_struct` (raw
bytes, no length).  Probe-verified layouts:

| API | bytes |
|---|---|
| `agps_data_conn_open(apn)` | `0x7d`, string apn |
| `agps_data_conn_open_with_apn_ip_type(apn, ip_type)` | `0x87`, string apn, u32 ip_type |
| `agps_data_conn_closed()` | `0x7f` |
| `agps_data_conn_failed()` | `0x7e` |
| `agps_set_server(type, host, port)` | `0x84`, u32 type, string host, u32 port |
| `gps_ni_respond(id, response)` | `0x81`, u32 id, u32 response |
| `agps_ril_set_set_id(type, setid)` | `0x83`, u32 type, string setid |
| `agps_ril_update_network_availability(avail, apn)` | `0x86`, u32 avail, string apn (`""` when NULL) |
| `agps_ril_ni_message(msg, len)` | `0x80`, u32 len, raw bytes |
| `agps_install_certificates(certs, length)` | `0x88`, u32 length, `length` raw bytes from the certificates pointer |
| `agps_revoke_certificates(fps, length)` | `0x89`, u32 length, `length` raw bytes from the fingerprints pointer |
| `agps_ril_set_ref_location(loc, sz)` | `0x82`, first 16 bytes of `*loc`, u32 sz |
| `agps_ril_update_network_state(conn,type,roam,extra)` | if previous conn==0 && conn==1 && type==1 first send `0x4a` alone; then `0x85`, u32 conn, u32 type, u32 roaming, string extra (`""` when NULL) |

`agps_install_certificates` and `agps_revoke_certificates` copy `length` raw
bytes from the array pointer, not `length * sizeof(element)`; this quirk is
kept for wire parity (probe with length=1 sends the low byte `0x09`).

`agps_init`, `agps_ril_init` and `gps_ni_init` only store callback pointers.
`update_network_state` keeps the previous connected state and type.

### 3.10 Measurement and navigation interfaces

- `GpsMeasurementInterface.init(callbacks)` stores the two callback words,
  sends one-byte `0x15` to hal2mnld and sets the measurement-active flag;
  `close()` sends `0x16` and clears it.
- `GpsNavigationMessageInterface.init(callbacks)` stores callbacks, sends
  one-byte `0x17` and sets the navigation-active flag; `close()` sends `0x18`
  and clears it.
- On mnld messages `0x76` / `0x77` the stock calls the stored callbacks when
  the corresponding flag is 1 (see §5.2).

### 3.11 GpsXtraInterface (0x5014 / 0x4760)

`init(callbacks)` stores 8 bytes of callbacks and creates a pthread for
periodic EPO file updates when the HAL state exists; sets the EPO thread
flag.  `inject_xtra_data` only logs and returns 0 — no data is forwarded.
The replacement stores the download callback and calls it on control byte 4
but spawns no EPO downloader thread (see "Deliberate differences").

---

## 4. Sockets, files, properties, threads

### 4.1 Sockets

All are AF_UNIX filesystem-namespace sockets; the stock passes
`addrlen = 3 + strlen(path)`.

| path | type | creator / perms | evidence |
|---|---|---|---|
| `/data/gps_mnl/hal2mnld` | SOCK_DGRAM | mnld binds; HAL only `sendto`s | mnld 0x53c4; HAL 0x54d4 builds sockaddr `{family=1, path}`, sends len 1024 or 1 |
| `/data/gps_mnl/mnld2hal` | SOCK_DGRAM | HAL binds in `bind_udp_socket` (0x52d8) from the state thread: `unlink`, `bind`, `chmod 0660`, `chown(-1, 3003)` (AID_INET) | blob 0x52d8, 0x812c |
| `/data/misc/codec_sock` | SOCK_STREAM | HAL `socket`, `unlink`, `bind`, `listen(5)`, `chmod 0770`, `chown(-1, 3003)`; `accept` at 0x96f2 | blob 0x81c2-0x82ae |

`mtk_daemon_send` (0x54d4) constructs the sockaddr with `strcpy`, addrlen
`strlen+3`; `sendto` retries on `EINTR` and on `EAGAIN` up to 11 times with
100 ms sleeps; returns 0 on success, -1 after logging
`[hal2mnld] ERR: sendto dest=[%s] len=%d reason=[%s]`.

`/data/gps_mnl` is created by init as 0771 gps:system and `/data/misc/gps` as
0770 gps:system; mnld runs as user gps with group inet/misc and binds
`hal2mnld`.  The HAL must be allowed to `unlink`/`bind` under
`/data/gps_mnl` and `/data/misc` and to `chown` to gid 3003 (SELinux is a
deployment consideration, not tested here).

### 4.2 Files and properties

- `/dev/gps` — opened `O_RDONLY` in `init`; registered in epoll by the state
  thread; NMEA sentences are read here (read ≤ 0x800 bytes then parsed).  The
  kernel side is a loopback buffer (`drivers/misc/mediatek/connectivity/gps/gps.c:777-905`:
  write copies ≤4096 bytes into one shared `dat_buf`, read drains it);
  `/dev/gps` is `0660 gps:system` in `ueventd.mt6735.rc`.  Who writes NMEA on
  the phone is not proven here (mnld has a `/dev/gps` string, libmnl has no
  `/dev/...` string; neither was run).
- `/data/misc/gps.conf` — read at init (`fopen` + `fgets` + `get_val`) for
  `GNSS_MODE`; only used for internal mode bookkeeping.
- `/data/misc/gps/LOCATION.DAT` — written (32-byte struct) by
  `inject_location` and the NMEA fix path; read and replayed as message `0x47`
  by the `0x49` mnld request handler.
- `/data/misc/gps/EPOHAL.DAT`, `EPO.DAT`, `EPO_GPS_3_1.DAT` (`.MD5`) —
  touched/checked by the stock start/EPO code; the `0x36` handler unlinks
  `EPOHAL.DAT` when both EPO flags are 0.
- Properties:
  - `persist.mtk.wcn.combo.chipid` — init chip-id retry loop, compared with
    the known list above; sets `chip_known`.
  - `persist.radio.mnl.prop` — in the NMEA location emitter: a 92-byte
    zeroed buffer is filled by `property_get`, then byte index 6 minus `'0'`
    != 0 sends message `0x40` with the location string.  A short value leaves
    the byte NUL and the subtraction is nonzero, so it sends.
  - `debug.gpsdbglog.enable` — read by mnld, not by the HAL.

The replacement reads the same property names from
`platform/mt6735-k3.18/gps_framework.h` and paths from `gps.conf` (defaults
equal the stock constants; `CONFIG.md`).

### 4.3 Threads

- `GPS NATIVE THREAD` (`gps_state_thread` 0x8060): created through the
  framework's `create_thread_cb` in `init`.  Binds `mnld2hal` and the codec
  listener, epolls the control fd, `/dev/gps`, `mnld2hal` and the codec
  listener (`epoll_wait` max 3 events).  Handles:
  - control fd: 0 quit, 1 mark started (resets SV state), 2 stop, 3 clear an
    internal parser flag, 4 request EPO download; also clears the start flag
    after `0x41`.
  - `/dev/gps`: reads ≤0x800 bytes and feeds each byte through the NMEA
    reader; newline completes a sentence (see §5.4).
  - `mnld2hal`: reads ≤9000 bytes (nonblocking, retrying EAGAIN up to 11
    times with 100 ms sleeps) and dispatches by the first u32 message id.
  - codec listener: `accept`, then reads a 4-byte command; command 1 replies
    with 0x800 zero bytes, command 2 replies `"cmd2_ack"` then receives a
    56-byte `GpsLocation` and calls `location_cb` with it; unknown commands
    are logged.
- EPO thread (`thread_epo_file_update` 0xafa4, stock only): periodic EPO
  download via curl + RSA/PEM + zlib.  Not exercised in tests and not
  implemented in the replacement.

### 4.4 Startup order

```
hw_get_module("gps") -> HMI.open -> get_gps_interface
  (socket(AF_UNIX, SOCK_DGRAM) -> send fd)
init(callbacks):
  validate size 40/44 (replacement also 48); copy callbacks
  open("/dev/gps"); epoll_create(2)
  send 1-byte 0x00 to hal2mnld
  socketpair control fds
  create_thread_cb("GPS NATIVE THREAD", gps_state_thread, state)
  read /data/misc/gps.conf GNSS_MODE; poll chipid property
  signal readiness; set_capabilities_cb(1)
gps_state_thread:
  bind /data/gps_mnl/mnld2hal (0660, chown -1:3003)
  bind+listen /data/misc/codec_sock (0770, chown -1:3003)
  epoll_register(control), (mnld2hal), (/dev/gps), (codec listener)
  signal condition; loop epoll_wait
```

---

## 5. Protocol between HAL and mnld

Little-endian, no framing, no magic/checksum.  Two encodings:

- **1-byte lifecycle**: `sendto` of one byte (`0x00 0x01 0x02 0x03 0x05..0x09
  0x15 0x16 0x17 0x18`).
- **1024-byte buffered**: a 1024-byte buffer is `memset(0)` and filled up to
  the last field; `sendto` always passes **1024 bytes**.

Message ids and sizes are in `platform/mt6735-k3.18/gps_mnld.h`.

### 5.1 HAL → mnld (`/data/gps_mnl/hal2mnld`)

| id | trigger | payload after the u32 id | evidence |
|---|---|---|---|
| 0x00 | `init` | none (1 byte total) | 0x6240, probe |
| 0x01 | `cleanup` | none | 0x627c |
| 0x02 | `stop` | none | 0x6418 |
| 0x03 | `start` | none | 0x6398 |
| 0x05 | delete 0x400 (HOT) | none | 0x65c0 |
| 0x06 | delete 0x1 (WARM) | none | 0x65c0 |
| 0x07 | delete 0x7d (AGPS/COLD) | none | 0x65c0 |
| 0x08 | delete 0xffff (FULL) | none | 0x65c0 |
| 0x09 | delete 0x3f (AGPS) | none | 0x65c0 |
| 0x15 | measurement init | none | 0x6704 |
| 0x16 | measurement close | none | 0x67d4 |
| 0x17 | navigation init | none | 0x688c |
| 0x18 | navigation close | none | 0x695c |
| 0x34 | request EPO update (start when enabled/expired) | none | 0xa1fc-0xa21a |
| 0x40 | location update to mnld (after parsed fix when the mnl property byte is nonzero) | string `"<lat>, <lon>"` (`sprintf("%lf, %lf")`) | 0x94c2-0x94ea |
| 0x46 | `inject_time` | 24-byte struct: i64 time, i64 timeRef, i32 unc, i32 pad | 0x5f3e-0x5f5c, probe |
| 0x47 | `inject_location`, and replay of LOCATION.DAT on mnld `0x49` | 32-byte struct: f64 lat, f64 lon, f32 acc, 8 padding bytes, u8 0, u8 started, 2 padding bytes | 0x5e02-0x5e38, 0x79a4-0x79c6, probe |
| 0x4a | WiFi connected trigger before network-state message | none | 0x6070 |
| 0x7d | `agps_data_conn_open` | string apn | 0x5780, probe |
| 0x7e | `agps_data_conn_failed` | none | 0x5634 |
| 0x7f | `agps_data_conn_closed` | none | 0x55b4 |
| 0x80 | `agps_ril_ni_message` | u32 len, raw bytes | 0x5acc |
| 0x81 | `gps_ni_respond` | u32 notif_id, u32 user_response | 0x56b4 |
| 0x82 | `agps_ril_set_ref_location` | first 16 bytes of loc, u32 sz | 0x5cb4 |
| 0x83 | `agps_ril_set_set_id` | u32 type, string setid | 0x595c |
| 0x84 | `agps_set_server` | u32 type, string host, u32 port | 0x58ac |
| 0x85 | `agps_ril_update_network_state` | u32 connected, u32 type, u32 roaming, string extra | 0x60e8 |
| 0x86 | `agps_ril_update_network_availability` | u32 avail, string apn | 0x59dc |
| 0x87 | `agps_data_conn_open_with_apn_ip_type` | string apn, u32 ip_type | 0x5810 |
| 0x88 | `agps_install_certificates` | u32 length, `length` raw bytes from certificates pointer | 0x5b7c |
| 0x89 | `agps_revoke_certificates` | u32 length, `length` raw bytes from fingerprints pointer | 0x5c18 |

String encoding: u32 len = strlen+1, then bytes including NUL.  Binary
encoding: u32 len, then len bytes.  Structs are placed directly after the u32
id at offset 4 (no alignment padding).

### 5.2 mnld → HAL (`/data/gps_mnl/mnld2hal`)

The state thread reads up to 9000 bytes (nonblocking; EAGAIN retried up to 11
times with 100 ms sleeps), then dispatches on the first u32.  Handlers,
probe-verified:

| id | payload | action |
|---|---|---|
| 0x36 | EPO update ok (no fields) | if both EPO flags are 0, unlink `/data/misc/gps/EPOHAL.DAT` |
| 0x38 | EPO update fail | log only |
| 0x41 | MNLD died | emit status 2 (SESSION_END) then 4 (ENGINE_OFF); clear start flag; signal done condition; call `release_wakelock_cb`; probe: `CB status 2`, `CB status 4`, `CB release wl` |
| 0x42 | u32 icon | only while started flag is 0: icon==1 → status 3 then 1; icon==0 → status 4 then 2; `size` stays 0 |
| 0x48 | request UTC time | call `request_utc_time_cb()` if non-NULL |
| 0x49 | request location | read 32-byte `/data/misc/gps/LOCATION.DAT`, set byte 0x1d = started flag, send `0x47` + 32-byte buffered message to mnld |
| 0x76 | measurement data | if measurement active: consume 0x1b80-byte struct + 0x44-byte struct; conversion to `GpsData` (size 0x1f50) was read in the stock but is not implemented (see §7.4); replacement consumes bytes without calling the callback |
| 0x77 | navigation message | if navigation active: read 0x38-byte struct: u8 type@4, u8 prn@5, i16 message_id@6, i16 submessage_id@8, u32 data_length@0xc, data@0x10; build `GpsNavigationMessage` size 20 (prn@4, type@5, status=0, message_id@8, submessage_id@10, data_length@12, data ptr@16), copy data, call callback; probe with type=7, prn=1, mid=12, sub=3, len=4 gave `data: de ad be ef` |
| 0xe6 | NI notification with UCS2 conversion | u32 id, u32 flag, string requestor, string text; each string becomes `FE FF` + `00 c` per byte, then uppercase ASCII hex (e.g. `FEFF005200450051`); fill `GpsNiNotification` size 0x1120, `ni_type=2`, `notify_flags` from flag table (1→1, 2→3, 3→3, 4→4, other→0), timeout=8, default_response=3, encodings 3; call `notify_cb` |
| 0xec | NI notification plain | u32 id, u32 flag, string requestor, string text, u32 req_enc, u32 text_enc; same fields with raw strings and supplied encodings |
| 0xe7 | AGPS data conn status | u32 ip (first int), u32 unused; `AGpsStatus {size=12, type=1, status=1, ipaddr=ip}`; probe raw `0c 00 00 00 01 00 01 00 04 03 02 01` for ip 0x01020304 |
| 0xe8 | AGPS data conn closed | no fields; `AGpsStatus {size=8, type=1, status=2}`; probe raw `08 00 00 00 01 00 02 00` |
| 0xe9 | request set ID | u32 flags → `request_setid(flags)` |
| 0xea | request ref location | u32 flags → `request_refloc(flags)` |
| 0xeb | location from engine | 0x48-byte struct: f64 lat@0, f64 lon@8, u8 alt_valid@0x10, f64 alt@0x18, u8 speed_valid@0x20, f32 speed@0x24, u8 bearing_valid@0x28, f32 bearing@0x2c, u8 acc_valid@0x30, f32 accuracy@0x34, u8 ts_valid@0x38, i64 timestamp_ms@0x40. Build `GpsLocation`: size=56, flags=1 always; OR 2/4/8/0x10 with valid bytes and copy fields; timestamp copied when ts_valid. Call `location_cb` |
| 0xed | AGPS status v1 | 0x80-byte raw `sockaddr_storage` + u32 ip; memset 0x8c-byte `AGpsStatus` (size=140, type=1, status=1), copy 128 sockaddr bytes at +12, read and discard trailing ip (ipaddr stays 0), call `agps_status_cb` |

Unknown ids are only logged in the stock; replacement ignores them.

### 5.3 `GpsCallbacks` mapping used by mnld messages

From the callback copy at 0x16d38 (see §2.3).  Initial order observed:
`create_thread` is called during `init`; `set_capabilities(1)` after the
thread is ready; `start` emits `status` and `acquire_wakelock`;
`0x48` calls `request_utc_time_cb`; NMEA lines emit `nmea_cb` and the NMEA
location/SV callbacks.

### 5.4 NMEA parsing in the state thread

The HAL reads `/dev/gps` (≤0x800 bytes), copies to a local buffer, and feeds
every byte through an NMEA reader state machine.  A flag `nmea_end_tag` is
cleared at the start of each read and set when the last byte of that read
buffer is consumed.  On `\n` the accumulated line (max 0x7f chars; overflow
logs and resets) is parsed:

1. Strip trailing `\r\n`, leading `$` and checksum `*XX`; split on `,` up to
   24 fields; field 0 is the sentence id (e.g. `GPGGA`).
2. Talker `BD` sets a BDS flag; dispatch on the 3-letter suffix:
   - `GGA`: field 1 UTC time `hhmmss.sss`; fields 2/3 latitude
     `ddmm.mmmm`/N/S; fields 4/5 longitude `dddmm.mmmm`/E/W; field 6 fix
     quality stored as fix mode; field 9 altitude (`strtod`) sets flag bit 2.
   - `GSA`: field 2 fix mode; only 2 or 3 enable the satellite loop.  Fields
     3..14 are processed until the first empty field; ids 1..32, 65..96
     (GLONASS) and 201..232 (BD; talker adds 200) are recorded, QZSS
     193..197 is cleared/ignored, anything else stops the loop.  The legacy
     `used_in_fix_mask` gets bit `(id-1)` for ids 1..32.
   - `RMC`: status field 2 must be `A`; field 9 date `ddmmyy` (yy+2000);
     field 1 time; fields 3/4/5/6 lat/lon; field 7 speed in knots divided by
     `1.942795467` (22.4 kn → 11.53 m/s) sets speed flag; field 8 bearing
     sets bearing flag.
   - `GSV`: fields 1 total, 2 index, 3 expected count; 4 SVs per sentence
     from fields 4..19, up to 4 blocks; prn 0, QZSS 193..197 and prn > 0xe8
     are skipped; entries stored up to `GNSS_MAX_SVS`; when index==total
     and expected != count the count is cleared; SV callback is emitted when
     the last GSV line is processed at chunk end.
   - `ACCURACY`: only when fix mode is 2/3; field 1 float accuracy sets flag
     bit 0x10.
   - Talker/suffix matching (`GPGSA`, `BDGSA`, etc.) follows the callback
     size branch: legacy 40-byte uses only `GPGSA`/`GPGSV` comparisons;
     44/48-byte modern uses GNSS branches.
3. On the newline where `nmea_end_tag` is set:
   - if fix mode is 2 or 3 and flags != 0, build `GpsLocation`: size 0 (not
     set on the NMEA path), flags, lat/lon/alt doubles, speed/bearing/accuracy
     floats, timestamp from RMC; call `location_cb`; write `/data/misc/gps/LOCATION.DAT`
     (lat, lon, accuracy, sec u32, nsec u32, valid=1, started flag); then if
     `property_get("persist.radio.mnl.prop", buf, "") > 0` and
     `(u8)buf[6] - '0' != 0` send `0x40` with `"<lat>, <lon>"`.
   - if sv_count > 0, emit SV callback (size 0 for legacy, 0x1808 for modern)
     and clear counters.
4. `nmea_cb(timestamp, sentence, length)` is called for **every** parsed
   sentence, including checksum-handling lines.  Timestamp is wall-clock ms
   before an RMC date is known, then the sentence UTC ms (`GpsToUtcTime`
   0x9a18).  The stock does not NUL-terminate beyond `length`; the replacement
   stores the same length in a local buffer and has a NUL one byte past it
   (see "Deliberate differences").

NMEA quirks preserved and pinned by the differential tests:

- `GpsStatus.size` and `GpsSvStatus.size` are left 0; `GnssSvStatus.size` is
  0x1808 (6152); `GpsLocation.size` is 0 on the NMEA path and 0x38 on the
  `0xeb` path; `GpsNiNotification.size` is 0x1120.
- Location/SV callbacks fire only when the newline being parsed is processed
  while `nmea_end_tag` is set (the last byte of a read chunk; the fixture's
  final line ends at the chunk end).
- `GpsLocation.flags` starts at 1 (LAT_LONG); GGA/RMC OR in altitude (2),
  speed (4), bearing (8), accuracy (0x10); the fixture gives 15 with no
  accuracy sentence.
- GSA `A,3,04,05,,09,...` stops at the empty field → `used_in_fix_mask=0x18`;
  GSA `A,3,01..12,...` gives `0xfff`.
- Speed conversion: RMC knots ÷ 1.942795467 (double literal at 0x8cf6).

### 5.5 EPO / xtra functions (stock-only detail)

`mtk_gps_epo_file_update` (0xad6c), `curl_easy_download_epo` (0xa514),
`getEposInfo` (0xbc50), `getEpoUrl` (0xbf38), `mtk_gps_epo_file_time_hal`
(0x9bb8), `mtk_epo_is_expired` (0x9ec4), RSA/PEM/zlib helpers download EPO
data from MTK's server into `/data/misc/gps/EPO.DAT` / `EPOHAL.DAT`, verify a
signature with the public key at 0x160d0, and retry with a timer.  The
replacement implements the `0x34/0x36/0x38` protocol and file unlink, but
does **not** perform network downloads or spawn an EPO thread.  Details of
the URL/signature format were only read in the stock binary, never executed.

---

## 6. `mtk_agpsd`, `wifi2agps`, `slpd` — closed companions

These binaries were read (strings, imports, config files and init services),
not executed; they are not replaced.

### 6.1 Services

init starts all three as `class main` services together with `mnld`:

```
service agpsd /system/bin/mtk_agpsd
    class main
    socket agpsd stream 660 gps system
    socket agpsd2 stream 660 gps inet
    socket agpsd3 stream 660 gps inet
    user gps
    group gps radio inet sdcard_r sdcard_rw misc
service slpd /system/bin/slpd
    class main
    user gps
    group gps inet
service wifi2agps /system/bin/wifi2agps
    class main
    user wifi
    group gps inet
service mnld /system/xbin/mnld
    class main
    user gps
    group gps inet misc sdcard_rw sdcard_r media_rw system radio
    socket mnld stream 660 gps system
```

`mtk_agpsd` links OpenSSL and ICU (needs the device's ICU shim for some
symbols), `wifi2agps` links `libnl.so`, `slpd` links OpenSSL.

### 6.2 `mtk_agpsd`

The AGPS/SUPL manager: reads `/etc/agps_profiles_conf2.xml` (or vendor/data
fallbacks) and `/data/system/gps/secgps.conf`, stores profiles under
`/data/agps_supl/`, listens on the init-provided `/dev/socket/agpsd*` and
libcutils-named sockets, exchanges UDP datagrams through
`/data/agps_supl/agps_to_mnl` and `mnl_to_agps`, and talks to `slpd` through
`mtk_slp_cmd_socket`/`mtk_slp_callback_socket`/`mtk_slp_dns_socket`.  It
runs the ULP ASN.1/SUPL/RRLP/LPP state machine, returns assistance data to
mnld, serves the framework, and imports `setNetworkForSocket` to bind SUPL
sockets to the mobile network.  It also contains legacy C2K/CP paths that do
not apply to this HAL.

### 6.3 `slpd`

SUPL/TLS transport daemon: reads `/etc/slp_conf` (`SUPL_ADDR`, `SUPL_PORT`,
`SUPL_TLS`, `SUPL_VERSION`, `TLS_VERSION`), binds the three `mtk_slp_*`
sockets, resolves the SLP with a DNS thread, opens TCP/TLS via OpenSSL and
runs the ULP/RRLP exchange, returning decoded assistance data through the
callback socket to agpsd.  Contains its own ASN.1 ULP/RRLP code.

### 6.4 `wifi2agps`

Small WiFi-scan collector using nl80211 via libnl generic netlink; translates
enable/disable/associate/disassociate/scan events into
`WIFI2AGPS_CMD_TYPE_*` datagrams on `/data/agps_supl/wifi_2_agps` (AP
info with MAC/RSSI/frequency/channel).  Runs as user wifi; only active when
WiFi is on.  agpsd consumes these records for WiFi-based aiding.

### 6.5 Standalone GPS without them

- **Standalone fix** needs only `/dev/stpgps`, `mnld` + `libmnl.so`, `/dev/gps`
  NMEA delivery and this HAL.  `mtk_agpsd`, `slpd` and `wifi2agps` are not on
  that path; removing them keeps standalone fixes and removes assisted/SUPL
  fixes and WiFi aiding.  The HAL's AGPS extension calls still return success
  (they only queue datagrams to mnld, which ignores them without agpsd).
- **AGPS/SUPL/NI** needs `mtk_agpsd` + `slpd`; `wifi2agps` adds WiFi aiding.
- Recommended: keep the three closed.  If minimizing vendor files, delete the
  three services together and drop the ICU shim if unused; do not remove
  `mnld` or `libmnl.so`.

---

## 7. Emulated environment audit

The differential harness answers the HAL through an `LD_PRELOAD` shim
(`components/gps/tests/sim.c`) and a fake mnld socket driver.  The HAL never
touches `/dev/stpgps`; most kernel evidence applies to the `/dev/gps` NMEA
path and the filesystem/socket answers.

### 7.1 `/dev/gps` — NMEA input

Kernel side (`drivers/misc/mediatek/connectivity/gps/gps.c`):

| operation | kernel behaviour | source |
|---|---|---|
| node creation | probe creates `/dev/gps` under class `gpsdrv`; DT compatible `mediatek,mt3326-gps` | `gps.c:57`, `gps.c:971-976` |
| open | sets `file->private_data = &gps_private` (all opens share one buffer), `nonseekable_open` | `gps.c:777-782` |
| write | copies up to 4096 bytes to `dat_buf`, sets `dat_len = count` (count not clamped), `dat_pos=0`, wakes readers | `gps.c:850-882` |
| read | if `dat_len == 0`: blocks unless `O_NONBLOCK` (then `-EAGAIN`); copies `min(count, dat_len)` from `dat_buf+dat_pos`, advances `dat_pos` or resets both when drained | `gps.c:798-846` |
| poll | `POLLIN|POLLRDNORM|POLLOUT|POLLWRNORM` when data present, `POLLOUT|POLLWRNORM` otherwise | `gps.c:886-904` |
| ioctl | always `-ENOIOCTLCMD` | `gps.c:760-764` |
| permissions | `/dev/gps 0660 gps system` | `ueventd.mt6735.rc:31` |
| NMEA source | kernel does not generate NMEA (`FAKE_DATA` commented out); driver is a loopback buffer only | `gps.c:50`, `gps.c:798-880` |

**Harness:** the shim turns `open("/dev/gps", O_RDONLY)` into a pipe (returns
the read end, keeps the write end for `sim_gps_write()`), records
`OPEN`/`READ`/`PROPERTY` lines, and the tests assert the shim returns the
expected answers (`tests/answers.c`): open succeeds with flags 0, an
`O_NONBLOCK` empty read gives `EAGAIN` (errno 11), a written fixture is
drained on read, then the next nonblocking read is `EAGAIN` again.  The pipe
is not the kernel driver: the kernel buffer is a single 4096-byte buffer
shared by all opens, the pipe is 64 KiB per open; the kernel has the
`dat_len = count` latent overflow if count > 4096; the test fixtures are
small and written once.  The shim also records every read so the tests check
the HAL actually opened `/dev/gps` O_RDONLY and read the NMEA bytes.

**Verdict:** adequate for the HAL parser tests, but it assumes another
process writes NMEA into `/dev/gps` on the phone.  If nothing does, the stock
HAL cannot produce NMEA either (it never reads NMEA from the mnld socket).

### 7.2 mnld sockets and permissions

| path | kernel/init fact | source |
|---|---|---|
| `/data/gps_mnl` | init `mkdir /data/gps_mnl 0771 gps system` | `init.mt6735.rc:127` |
| `/data/misc/gps` | init `mkdir /data/misc/gps 0770 gps system` | `init.mt6735.rc:128` |
| `mnld` service | `user gps`, groups `gps inet misc ...`, `socket mnld stream 660 gps system` | `init.mt6735.rc:891-895` |
| `hal2mnld` | mnld binds; HAL only `sendto` with sockaddr length `strlen+3` | mnld 0x53c4; HAL 0x54d4 |
| `mnld2hal` | HAL `socket(AF_UNIX, SOCK_DGRAM)`, `unlink`, `bind`, `chmod 0660`, `chown(-1,3003)` | blob 0x52d8, 0x812c |
| `codec_sock` | HAL `socket(AF_UNIX, SOCK_STREAM)`, `unlink`, `bind`, `listen(5)`, `chmod 0770`, `chown(-1,3003)` | blob 0x81c2-0x82ae |

The shim rewrites bind/sendto/unlink/open/access paths under `/data/gps_mnl/`,
`/data/misc/gps/` and `/data/misc/codec_sock` into a per-run directory so
both binaries can run unprivileged.  It does not intercept `chmod`/`chown`/
`stat`; those calls receive the real path and fail in the test container
(both stock and replacement ignore failures and continue).  The tests verify
the message bytes and routing, not the applied ownership/modes; the source
calls the same values as the stock and the init service user/group permits
them, but this was not observed on a phone.

### 7.3 Files and properties

| path/property | real behaviour | source | harness |
|---|---|---|---|
| `/data/misc/gps.conf` | optional config parsed for `GNSS_MODE`; absent on the reference phone | stock; device tree has no file | host path absent; both runs see fopen failure |
| `/data/misc/gps/LOCATION.DAT` | written by `inject_location` and NMEA fix; read by `0x49` handler | stock; init rc:128 | redirected into per-run directory |
| `persist.mtk.wcn.combo.chipid` | read during init until length > 5 then compared with the stock chip list | stock; AOSP `system/core/libcutils/properties.cpp:114-124` returns `__system_property_get` length (strlen) | shim returns `"0x6735"` with length **6**, so the stock/replacement break after the first try and compare as an unknown chip; the real phone publishes `0x6735` (WMT) and follows the same branch |
| `persist.radio.mnl.prop` | NMEA location emitter reads byte 6; `(u8)buf[6]-'0' != 0` sends `0x40` | stock 0x940a-0x94ea | shim returns `"000"` len 3; byte 6 is NUL → sends `0x40`, matching the stock rule |
| `debug.gpsdbglog.enable` | mnld only | mnld strings | not exercised |

**Verdict:** the property model deliberately fixes the reference values; tests
show the replacement matches the stock under those values.  The returned
length is modelled like libcutils (`strlen`), not a hand-written constant.

### 7.4 `gps.h` ABI checks (Android 11 headers)

| struct / constant | Android 11 definition | stock use | harness comparison |
|---|---|---|---|
| `GpsCallbacks` | 12 fields, 48 bytes (`gps.h:589-604`): adds `set_system_info_cb` before `gnss_sv_status_cb` | accepts only size 40 or 44; 44-layout slot 10 treated as `gnss_sv_status_cb` | differential runs use 40/44 as stock; `cb48` asserts stock returns -1 and replacement accepts 48 with A11 mapping |
| `GpsLocation` | 56 bytes: flags u16@4, lat@8, lon@16, alt@24, speed@32, bearing@36, accuracy@40, timestamp i64@48 (`gps.h:344-365`) | `0xeb` path sets size 0x38; NMEA path leaves size 0 and fills same fields | byte-for-byte in traces |
| `GpsStatus` | size@0, status@4 | size left 0; status stored at +4 | matched byte-for-byte |
| `GpsSvStatus`/`GpsSvInfo` | `GpsSvInfo` 20 bytes (`size, prn, snr, elevation, azimuth`), status after `sv_list[32]` (`gps.h:379-390,445-453`) | size left 0; used mask from GSA; fixture gives used=0x18 because the parser stops at the first empty field | matched; `nmea_all` gives used=0xfff |
| `GnssSvStatus`/`GnssSvInfo` | `GnssSvInfo` 24 bytes (svid@4, constellation@6, c_n0_dbhz@8, elev@12, az@16, flags@20), 64 entries; `sizeof` 1544 (`gps.h:392-470`, `gnss-base.h:13`) | stock writes size=0x1808 (6152, legacy 256 entries) and fills 24-byte stride entries with constellation 0 | matched `size=6152`, num, ids/snr/elev/az/flags; `Gnss.cpp:110-155` ignores size and uses num_svs, so 6152 is harmless to the framework but documented |
| `GpsNiNotification` | 4384 bytes: id@4, type@8, flags@0xc, timeout@0x10, default@0x14, requestor_id[256]@0x18, text[2048]@0x118, encodings@0x918/0x91c, extras@0x920 (`gps.h:844-902`) | offsets match stock exactly | `0xe6` (UCS2→hex) and `0xec` (plain) match probe |
| `AGpsStatus` | size@0, type u16@4, status u16@6, ipaddr@8, sockaddr_storage@12, 140 total (`gps.h:703-720`) | sizes 12 (`e7`), 8 (`e8`), 140 (`ed`); `e8` leaves ipaddr outside size; `ed` zeros ip and copies 128 sockaddr bytes at +12 | full/`rx` compare in-size bytes; `ed` ip=0 and sockaddr match; out-of-size `ip` in `e8` normalised |
| `GpsNavigationMessage` | 20 bytes: size@0, prn i8@4, type u8@5, status u16@6, message_id i16@8, submessage_id i16@10, data_length@12, data ptr@16 (`gps.h:1811-1821`) | sets size 0x14, fields/data; status 0 | probe matches `data de ad be ef` |
| `GpsMeasurementCallbacks` | 12 bytes `{size, measurement_callback, gnss_measurement_callback}` (`gps.h:1720-1724`) | copies first 8 bytes and calls callback[0] | replacement stores measurement_callback; `0x76` conversion not implemented |
| `GNSS_MAX_SVS` | 64 (`gnss-base.h:13`) | stock allows 256 internally and writes 0x1808 for `GnssSvStatus.size` | replacement caps arrays at 64 and writes 0x1808; fixture has 8 |

**Verdict:** all differential traces compare against the same A11 headers the
phone's `gnss@1.0` service uses.  The only intentional ABI extension is
accepting 48-byte `GpsCallbacks`.

### 7.5 `gnss@1.0` service interaction (source check)

- `hardware/interfaces/gnss/1.0/default/Gnss.cpp:751-755` loads
  `hw_get_module("gps")`, opens it and calls `get_gps_interface`.
- `:36-49` passes `GpsCallbacks` with `.size = sizeof(GpsCallbacks)` (48) and
  both `set_system_info_cb` and `gnss_sv_status_cb`; the stock HAL returns -1
  for 48, the replacement accepts it.
- `:110-155` `gnssSvStatusCb` converts using `status->num_svs` and
  `gnss_sv_list[i]` fields; it does not read `status->size`.
- `:262-278` (with the device Bluetooth/GNSS NMEA patch in the device tree)
  copies NMEA using `strnlen(nmea, length)` because the stock HAL does not
  NUL-terminate at `nmea[length]`.  The replacement writes the sentence in a
  local buffer and NUL-terminates one byte after `length` while passing the
  original `length`, so both the patched and unpatched path see a valid
  string; the differential trace compares with `%.*s` using `length`.

### 7.6 Traces normalised in the differential tests

The comparator in `components/gps/tests/gpsdiff.c` masks only:

1. `inject_location` (`0x47`): stack-garbage bytes 20..27 and 30..31 in the
   stock message and in `/data/misc/gps/LOCATION.DAT` (and the `0x49` replay),
   because the stock does not initialise them; the replacement zeroes them.
2. `AGpsStatus` with size 8 (`0xe8`): bytes outside `size` (the stock leaves
   stale `ipaddr` at +8; the replacement sets it to 0).  With size 12/140 the
   in-range bytes must match.
3. Extension table pointers: only present/absent is printed, not addresses.
4. No log output is compared (the replacement emits no `__xlog_buf_printf`).

All callback sizes, NMEA fields, socket bytes, mnld messages, file contents
and return values are compared exactly.

### 7.7 Kernel facts not exercised

- `/dev/stpgps` (`drivers/misc/mediatek/connectivity/gps/stp_chrdev_gps.c`) is
  never opened by the HAL; it belongs to mnld/libmnl and the chip stream.
- `/data/misc/codec_sock` commands 1/2 are implemented but the suite installs
  no codec peer; the override test checks only that the configured socket is
  created.
- Real GNSS reception, NMEA production on hardware, EPO downloads, SELinux
  and the MT6625L chip behaviour are not covered by emulation.

### 7.8 Summary

| emulated answer | real source | verdict |
|---|---|---|
| `/dev/gps` read returns fixture | `gps.c:798-880` loopback buffer; writer on phone unknown | faithful for parser tests, not proof of phone NMEA source |
| `/data` path rewrite | init rc:127-128; mnld 0x53c4 | faithful routing; chmod/chown not applied |
| `property_get` values | libcutils `properties.cpp:114-124`; real phone values fixed in test world | deliberate fixed values; stock/replacement identical under them |
| `GpsCallbacks` 40/44/48 | `gps.h:589-604`, `Gnss.cpp:36-49` | stock 40/44 matched; 48 documented fix |
| all gps.h layouts | AOSP `gps.h` lines in §7.4 | verified against header and blob probe |
| `/dev/stpgps`, codec peer, EPO | closed companions | not exercised; documented unknowns |

---

## 8. Replacement design and build layout

- `src/gps_hal.c` — module `HMI` (`id="gps"`, api 1/0, same name/author),
  `open()`, `get_gps_interface()`, the 8 interface tables, lifecycle, state
  thread, codec socket, config load and chip-id poll.
- `src/proto.c` — 1024-byte command builder, 9000-byte message reader and
  all mnld→HAL handlers; uses `gps_mnld.h` constants and configured paths.
- `src/nmea.c` — GGA/GSA/GSV/RMC/ACCURACY parser with the stock quirks and
  location/SV emission; uses `gps_nmea.h`, `gps_framework.h` and configured
  location path.
- `src/gps_config.c` — `mtkoss_config_load("gps")` once, filling
  `g_gps_config` from `gps_defaults.h`.
- `platform/mt6735-k3.18/gps*.h` — kernel ABI (`gps_kernel.h`, citations to
  `drivers/misc/mediatek/connectivity/gps/gps.c`), mnld protocol
  (`gps_mnld.h`), framework property names (`gps_framework.h`), NMEA/ABI
  constants (`gps_nmea.h`) and config defaults (`gps_defaults.h`).
- `tools/gps-extract.py` — extracts the stock known-chip table from
  `MTKOSS_gps_STOCK_MODULE` (or `$MTKOSS_SYSROOT/system/lib/hw/gps.<platform>.so`)
  into the build intermediates; never committed.
- `components/gps/tests/` — `build.sh` builds the replacement with the device
  config, a no-config build and an override build; `run.sh` runs the stock
  module and replacement over `full`, `nmea40`, `nmea44`, `nmea_all`, `cb48`,
  no-config and override cases, checks kernel source answers and the shim
  trace, and exits non-zero on any difference.
- `components/gps/Android.mk` / `component.mk` — CAF layout: module
  `gps.$(TARGET_BOARD_PLATFORM)`, headers from `$(MTKOSS_PLATFORM_DIR)`,
  static `libmtkoss_config`, no forced 32-bit multilib, quiet skip when the
  stock module is not named, packages/replaces `gps.<platform>`.

Configuration keys and how to find them on another phone are in `CONFIG.md`;
the reference phone's file has no overrides because its values equal the
platform defaults.  The known chip list is extracted from the user's own
stock binary; no vendor bytes or stock logs are in the repository.

---

## Deliberate differences

Each deliberate difference from the stock binary, with its reason:

1. **Accept 48-byte Android 11 `GpsCallbacks`.**  Stock rejects any size
   other than 40/44 (blob 0x6ea4/0x6ed6), so it cannot initialise on Android
   11 `gnss@1.0` (`Gnss.cpp:36-49` passes 48).  The replacement accepts 40,
   44 and 48 and maps slot 11 to `gnss_sv_status_cb` for the 48-byte layout,
   while preserving the stock 44-byte meaning (slot 10).  Reason: required
   for the real Android 11 framework, preserves old layouts.
2. **Zero uninitialised padding in the `0x47` and `0x46` messages and
   `LOCATION.DAT`.**  The stock sends bytes 20..27 and 30..31 of the `0x47`
   struct from the stack and writes the same stack bytes into
   `/data/misc/gps/LOCATION.DAT`.  The same bug class exists in the `0x46`
   (inject_time) message: the stock `inject_time` (0x5eb1 in both the CT07
   stock blob and the phone's own M5c HAL — the two functions are
   byte-identical) builds the
   message with `buff_put_int(0x46)` + `buff_put_struct(sp+0x30, 24)` +
   `mtk_daemon_send`, copying time (sp+0x30), timeReference (sp+0x38),
   uncertainty (sp+0x40) and four bytes at sp+0x44 that the function never
   writes — message offsets 24..27 (struct bytes 20..23).  On the CT07 runs
   those four bytes read as `00 00 00 00`; on the M5c run as `28 de 7f 40`
   (leftover stack floats; the two blobs differ in 1478 `.text` bytes
   elsewhere, so the leftovers differ).  The replacement zeroes all of
   them.  Reason: data integrity and not leaking stack contents to mnld or a
   persistent file; those bytes have no defined meaning in the protocol.
   The differential comparison masks exactly the `0x46` message bytes 24..27
   (`tests/run.sh` `normalize`, raw stdout kept unmodified).
3. **Zero `ipaddr` outside the `0xe8` AGpsStatus size and the discarded
   `0xed` word.**  The stock leaves stale stack bytes outside the 8-byte
   `size` for `0xe8` and discards the trailing `0xed` word leaving ipaddr
   uninitialised in some cases; the replacement zeroes the whole structure
   first.  Reason: avoid sending stale memory; in-range bytes are unchanged.
4. **NUL-terminate the NMEA sentence one byte past the reported length.**
   The stock does not NUL-terminate at `nmea[length]`; the reference device
   tree needed a framework patch using `strnlen`.  The replacement stores the
   sentence in a local buffer and writes a NUL at `line_copy[length]` while
   passing the same `length`.  Reason: safety for both patched and unpatched
   `gnss@1.0` clients without changing the length argument.
5. **No EPO network downloader or EPO thread and no `0x76` measurement
   conversion.**  The stock downloads EPO data using curl/OpenSSL/zlib and
   spawns a periodic thread; the replacement keeps the protocol ids
   (`0x34/0x36/0x38`), the EPO file unlink, and consumes `0x76` payload bytes
   without invoking the measurement callback.  Reason: no network in this
   environment, the download protocol/signature and measurement XML wire
   conversion were only read in the stock binary (§7), and adding network
   code would enlarge the trusted surface; the mnld message framing stays
   aligned so subsequent messages are not misparsed.
6. **No `__xlog_buf_printf` logging.**  The stock emits MediaTek xlog lines
   on every operation; the replacement emits no framework/xlog log lines.
   Reason: logs are not part of the HAL API and the xlog symbol is a vendor
   logging dependency; the data path and return values are unchanged and
   compared.
7. **Configured paths via `gps.conf`.**  On the reference phone the defaults
   are the stock constants, so behaviour is identical; a phone whose mnld
   sockets or data files differ can override them with `mtkoss_config_load`
   instead of a new build.  Reason: CAF layout, one binary per platform
   family; tested with an override configuration.
8. **Known-chip table from the user's stock binary.**  The stock has eight
   constant strings; the replacement compares against the table extracted by
   `tools/gps-extract.py` from the phone's own `gps.<platform>.so` instead of
   committing vendor bytes.  On the reference phone the extracted table is
   identical.  Reason: no vendor data in the repository.

No code changes IMEI, MAC, serial numbers or other identity data; the HAL
does not dial, send messages or touch emergency calls.

---

## 9. Open questions / what would settle them

1. **Names of the `0xe7` fields**: mnld's sender `data_conn_req` (0x5b40)
   sends three ints `(0, arg1, arg2)`; the HAL consumes the first as `ipaddr`
   and ignores the rest, and mnld's real argument names are unknown.  A
   source view of mnld or a captured real datagram would settle them.
2. **Who writes NMEA to `/dev/gps`** on the phone (mnld vs libmnl): both are
   closed and neither was executed against the driver here.  A boot on a real
   phone with a reader on `/dev/gps` would settle it.
3. **Measurement wire format (`0x76`)**: the two struct sizes (0x1b80 and
   0x44) and the conversion to `GpsData` (size 0x1f50) were read in the stock
   but not probed; a captured real measurement packet and the mnld sender
   would settle the field names.
4. **EPO download protocol**: URL, RSA signature layout, MD5 files were only
   read; no network here.  A packet capture and stock logs on a network-enabled
   run would settle it.
5. **`/data/misc/codec_sock` consumer and commands beyond 1/2**: the consumer
   is closed; the test suite only implements/checks the paths and commands
   1/2 as read in the stock.  A codec peer capture would settle it.
6. **`persist.radio.mnl.prop` exact 7-byte layout**: mnld parses several
   byte positions; the HAL reads only byte 6 as the `0x40` forwarding flag.
   The hal is unaffected by the other bytes, but a mnld source or property
   dump would document them.
7. **Real MT6625L positioning and SELinux**: the engine, chip firmware and
   device policies are outside this component; no phone run is claimed.

## 10. The M5c gps modules: two generations, and which one is whose

Three artifacts matter on the M5c, and they are not the same file
(see `devices/meizu-m5c/README.md` for the provenance rules):

1. **The phone's own stock HAL** — `gps.mt6737m.so.flyme-m2016` in the
   vendor set (md5 `f35bfca6…`; the `.flyme-*` suffix is the maintainer's
   backup rename).  This is the blob the phone shipped with, and it is the
   **same build family as the CT07 stock HAL**: both are 87816 bytes, their
   string tables are identical except the module-name string
   (`gps.mt6737t.so` vs `gps.mt6737m.so`), both have 13 NEEDED entries,
   both export the same dynamic symbols at the same addresses, and both
   talk to mnld over the `/data/gps_mnl/hal2mnld` + `/data/gps_mnl/mnld2hal`
   socket pair with the same `[hal2mnld]` log formats.  This is the
   generation this component implements (§5); the differential suite runs
   against it and passes (NOTES.md).
2. **The module the LOS 14.1 m5c build output and the lineage-20 m5c target
   install** — `gps.mt6737m.so` built from the MTK `gps_hal` source drop
   (`src/hal2mnl_interface.c`, `src/hal_mnl_interface_common.c`,
   `src/data_coder.c`, …; `src/` byte-identical between the LOS 14.1 device
   tree copy and the lineage-20 vendor tree copy, only the `Android.mk`
   wiring differs).  A **different generation**: a pure marshalled-RPC
   client for the newer mnld.  Everything in §10.1–§10.6 was read in that
   binary (the LOS 14.1 build output's `lib/hw/gps.mt6737m.so`, md5
   `af00cbbf…`; addresses are blob .text addresses, string addresses
   .rodata).  No M5c code was executed against a phone.
3. **The mnld peers** — the phone's own `mnld.flyme-m2016` +
   `libmnl.so.flyme-m2016` (the generation-A peer set) and the plain
   `xbin/mnld` + `lib/libmnl.so` the target installs (the generation-B peer
   set; the sysroot carries the plain ones byte-identical to the vendor
   set).

### 10.1 Evidence of the difference

The phone's own HAL (item 1) matches the CT07 column of this table in every
row — same imports, same export surface (`HMI` plus the same 78 dynamic
symbols at the same addresses), same 40/44-byte `GpsCallbacks` acceptance,
same 1-byte-command protocol — which is why the suite runs against it
unchanged.  The table contrasts that generation with the source-built
module (item 2):

| property | CT07 stock `gps.mt6737t.so` (= phone's own M5c HAL) | source-built module (LOS 14.1 output / lineage-20 target) |
|---|---|---|
| imports | `property_get`, `open`/`read` (files, `/dev/gps`), NMEA parsed in the HAL | **no** `open`, `read`, `write`, `property_get`, `pthread_*` at all; only sockets, epoll, logging |
| exported symbols | `HMI` + 78 exported functions (`mtk_gps_start`, `mtk_daemon_send`, `buff_put_*`, `get_val`, …) — the identical set, at the same addresses, in the phone's own M5c HAL | `HMI`, `hal2mnl_*` (22 RPC client stubs), `mnl2hal_hdlr`, `put_*`/`get_*` marshallers, `socket_bind_udp`, `safe_sendto`/`safe_recvfrom`, `dump_*` debug printers, `gpshal_worker_thread` |
| GpsCallbacks size | accepts 40 or 44 | **exactly 48** (`gpshal_gpscbs_save` 0x50bc: `ldr r3,[r4]; cmp r3,#48; bne` → "Bad callback, size: %zd, expected: %zd" at 0x9622) |
| mnld protocol | 1-byte commands to `/data/gps_mnl/hal2mnld` (§5) | marshalled RPC on sockets `mtk_hal2mnl` / `mtk_mnl2hal` (§10.2) |
| engine location | `libmnl.so` inside mnld; HAL proxies | **mnld owns everything** (NMEA, fixes, AGPS); the HAL is a pure RPC client |

The plain M5c `xbin/mnld` (ELF32, API 24; the generation-B peer the target
installs, item 3) confirms the protocol side: its strings
include `mtk_mnl2hal`, `mnl2hal_mnld_reboot`, `mnl2hal_location`,
`mnl2hal_gps_status`, `mnl2hal_gps_sv`, `mnl2hal_nmea`,
`mnl2hal_gps_capabilities`, `mnl2hal_gps_measurements`.

### 10.2 Socket layer

- HAL→mnld: every stub ends in `safe_sendto("mtk_hal2mnl", buf, len)`
  (string at 0x81f6, resolved from `hal2mnl_gps_init` 0x22e2-0x22ea; log tag
  `mtk_lbs_utility` at 0x9171).  `safe_sendto` creates the sending socket per
  call (its error strings at 0x9418/0x4e4c).
- HAL←mnld: `create_mnl2hal_fd` (0x37e0) = `socket_bind_udp("mtk_mnl2hal")`
  (string at 0x8b95) + `socket_set_blocking(fd, 0)`; the fd is added to the
  HAL's epoll (`gpshal_gpscbs_save` 0x510a-0x512e).
- `socket_bind_udp` (0x4ac8): `socket(AF_UNIX, SOCK_DGRAM, 0)`, builds a
  110-byte `sockaddr_un` (family 1, path copied with `strlen`), `unlink(path)`,
  `bind(fd, sa, 110)`.
- Both paths are **relative** (no leading `/`): the sockets live in the
  process working directory (on the phone, init's `/`).

### 10.3 Message framing and marshalling

Every message is `[u32 version=1][u32 cmd][args...]` in a 16384-byte buffer
that each stub `memclr`s (`hal2mnl_gps_init` 0x2298-0x22c4); `safe_sendto`
sends the cursor length.  `mnl2hal_hdlr` (0x313c) does
`safe_recvfrom(fd, buf, 16384)` (0x3172) then two `get_int` (version, cmd)
(0x318c-0x3194).  All values are little-endian at a byte cursor:

| helper | address | encoding |
|---|---|---|
| `put_byte` | 0x4580 | 1 byte |
| `put_short` | 0x458c | 2 bytes LE |
| `put_int` | 0x45a2 | 4 bytes LE |
| `put_long`/`put_double` | 0x45d8 | two `put_int` (low, high) |
| `put_float` | 0x45f2 | 4 bytes (float bits) |
| `put_string` | 0x45f6 | `[u8 present][u32 len incl NUL][bytes]`; NULL string is just `[u8 0]` |
| `put_binary` | 0x4646 | `[u32 len][bytes]` |
| `get_string` | 0x4516 | mirror: `u8` flag, then `u32 len`, returns a pointer into the buffer |

### 10.4 Outgoing commands (HAL → mnld)

| cmd | stub (address) | marshalled args | log string (evidence) |
|---|---|---|---|
| 0 | `hal2mnl_hal_reboot` 0x2204 | — | 0x81cc |
| 101 | `hal2mnl_gps_init` 0x2294 | — | 0x8202 |
| 102 | `hal2mnl_gps_start` 0x2324 | — | 0x8228 |
| 103 | `hal2mnl_gps_stop` 0x23b4 | — | 0x8250 |
| 104 | `hal2mnl_gps_cleanup` 0x2444 | — | 0x8276 |
| 105 | `hal2mnl_gps_inject_time` 0x24d4 | `put_long` time, `put_long` timeReference, `put_int` uncertainty | 0x82a2 |
| 106 | `hal2mnl_gps_inject_location` 0x25a4 | `put_double` lat, `put_double` lng, `put_float` accuracy | 0x8304 |
| 107 | `hal2mnl_gps_delete_aiding_data` 0x2689 | `put_int` flags | 0x8356 |
| 108 | `hal2mnl_gps_set_position_mode` 0x2725 | 5×`put_int`: mode, recurrence, min_interval, preferred_accuracy, preferred_time | 0x83a3 |
| 201 | `hal2mnl_data_conn_open` 0x2859 | `put_string` apn | 0x845c |
| 202 | `hal2mnl_data_conn_open_with_apn_ip_type` 0x28f4 | `put_string` apn, `put_int` ip_type | 0x8498 |
| 203 | `hal2mnl_data_conn_closed` 0x29a4 | — | 0x8501 |
| 204 | `hal2mnl_data_conn_failed` 0x2a34 | — | 0x8537 |
| 301 | `hal2mnl_set_server` 0x2ac4 | `put_int` type, `put_string` hostname, `put_int` port | 0x856d |
| 302 | `hal2mnl_set_ref_location` 0x2b88 | 5×`put_int`: type, mcc, mnc, lac, cid | 0x85b6 |
| 303 | `hal2mnl_set_id` 0x2c68 | `put_int` type, `put_string` setid | 0x8611 |
| 401 | `hal2mnl_ni_message` 0x2d1c | `put_binary` msg | 0x8647 |
| 402 | `hal2mnl_ni_respond` 0x2dc4 | `put_int` notif_id, `put_int` user_response | 0x8679 |
| 501 | `hal2mnl_update_network_state` 0x2e78 | 4×`put_int` + `put_string` extra_info (log lists connected, type, roaming; the 4th int is not yet mapped) | 0x86c1 |
| 502 | `hal2mnl_update_network_availability` 0x2f48 | `put_int` available, `put_string` apn | 0x8730 |
| 601 | `hal2mnl_set_gps_measurement` 0x2ffc | `put_int` enabled (`movw r2,#601` at 0x3048) | 0x8793 |
| 602 | `hal2mnl_set_gps_navigation` 0x309c | `put_int` enabled | 0x87db |

### 10.5 Incoming events (mnld → HAL)

`mnl2hal_hdlr` dispatches on the cmd with two jump tables (`tbh` at 0x31a6 for
cmds 101-109, at 0x323e for 301-306), direct compares for 201/202
(0x326a-0x3272) and 1 (0x3292); anything else logs "unknown cmd=%d"
(0x8b73, path from 0x3572).  Each case first checks a function pointer in the
HAL context (`ldr r0,[r4,#N]; cmp r0,#0`) and logs "`<event>` is NULL" when
absent; the event names come from those log strings:

| cmd | event | ctx slot | NULL-log string (address) |
|---|---|---|---|
| 1 | `mnld_reboot` | +0 | 0x8865 (load at 0x32a0) |
| 101 | `location` | +4 | 0x88ad (stub 0x369a, branch at 0x358c) |
| 102 | `gps_status` | +8 | 0x88d1 (stub 0x3654) |
| 103 | `gps_sv` | +12 | 0x88f7 (stub 0x35e4) |
| 104 | `nmea` | +16 | 0x8919 (stub 0x35f2) |
| 105 | `gps_capabilities` | +20 | 0x8939 (stub 0x3600) |
| 106 | `gps_measurements` | +24 | 0x8965 (stub 0x3662) |
| 107 | `gps_navigation` | +28 | 0x8991 (stub 0x3670) |
| 108 | `gnss_measurements` | +32 | 0x89bb (stub 0x360e) |
| 109 | `gnss_navigation` | +36 | 0x89e8 (stub 0x367e) |
| 201 | `request_wakelock` | +40 | 0x8a13 (stub 0x3646) |
| 202 | `release_wakelock` | +44 | 0x8a3f (inline load 0x328c) |
| 301 | `request_utc_time` | +48 | 0x8a6b (inline load 0x3264) |
| 302 | `request_data_conn` | +52 | 0x8a97 (stub 0x361c) |
| 303 | `release_data_conn` | +56 | 0x8ac4 (inline load 0x34d4) |
| 304 | `request_ni_notify` | +60 | 0x8af1 (stub 0x362a) |
| 305 | `request_set_id` | +64 | 0x8b1e (stub 0x3638) |
| 306 | `request_ref_loc` | +68 | 0x8b48 (stub 0x368c) |

The ctx slots +4..+20 line up with the 48-byte `GpsCallbacks` field offsets
(location_cb @4, status_cb @8, sv_status_cb @12, nmea_cb @16,
set_capabilities_cb @20); the higher slots hold the callbacks of the
measurement, navigation, AGps, AGpsRil and NI interfaces.  The per-event
**payload layouts** (the `get_*` sequence and the struct each case fills)
are **not yet mapped** — that is the main missing piece for a port.

### 10.6 Init-time callback contract (source-built module)

`gpshal_gpscbs_save` (0x50ac), after the size==48 check:

1. logs "Use GpsCallbacks" (0x95f9) and stores the callbacks pointer;
2. calls `set_capabilities_cb(0x41)` (0x50de-0x50e2; 0x41 =
   SCHEDULING|MEASUREMENTS);
3. calls the slot at offset 40 — `set_system_info_cb` in the 48-byte layout —
   with `GnssSystemInfo {size=8, year_of_hw=2016}` built on the stack
   (0x50e6-0x50fc; struct per gps.h `GnssSystemInfo`, "e.g. 2016");
4. `create_mnl2hal_fd`, `epoll_create(50)`, `epoll_add_fd`;
5. calls the slot at offset 32 — `create_thread_cb` — with
   `("gpshal_worker_thread", gpshal_worker_thread, NULL)` (0x5130-0x5148,
   name string at 0x9683) and stores the returned thread handle;
6. sends the RPC `gps_init` (cmd 101).

The 48-byte layout is the same one Android 11's `gps.h` defines (LOS 14.1
already had `set_system_info_cb` and `gnss_sv_status_cb`), so the M5c stock
HAL is framework-compatible with Android 11 unchanged — unlike the CT07
stock, which rejects 48.

### 10.7 Consequence for this component

- **Against the phone's own HAL (item 1) the existing source serves.**  It
  is the CT07 generation — the same build family, byte-identical
  `inject_time` and interface tables — and the differential suite runs
  against the phone's own blob and passes (NOTES.md).  One source serves
  both phones' own stock HALs; the only observed behavioural difference
  was the stock's own uninitialised-stack bytes in the `0x46` message
  ("Deliberate differences" item 2), which the comparison masks.
- **Against the source-built module (item 2) one source cannot serve
  both**:
  - the replacement speaks the CT07 protocol (1-byte commands to
    `/data/gps_mnl/hal2mnld`, §5); that module's mnld expects
    `[u32 1][u32 cmd][args]` on `mtk_hal2mnl` — different socket name and
    framing, so the replacement's commands would be misinterpreted;
  - the source-built module opens no files and reads no properties, so the
    CT07 behaviours (NMEA parsing from `/dev/gps`, chip-id property,
    `LOCATION.DAT`, `codec_sock`) have no counterpart on that path — there
    mnld owns `/dev/gps` and the engine, and the HAL is only an RPC client.

A port to the source-built module therefore means a **new RPC-client
implementation** of this component (selected per platform, not a fork of
the CT07 logic): the outgoing command map (§10.4) and the incoming event
ids (§10.5) are mapped above; the per-event payload layouts and the
callback-argument conversions are still missing.  `tests/run.sh` stops
with a clear message when the stock module is that generation (it detects
the `hal2mnl_gps_init` string) — that module is the MTK-source build the
LOS trees install, not the phone's own HAL.

Deploying the replacement on the lineage-20 target additionally means
choosing the mnld generation: the target installs the generation-B plain
`mnld`/`libmnl.so`; the phone's own generation-A pair survives only as
`.flyme-m2016` backups in the vendor set.  Which pair works with the 4.9
kernel GPS driver on Android 13 is **unknown** here — what would settle it
is booting the target image with the generation-A pair.  `mnld` stays
closed on both phones — on the M5c target it is additionally the position
engine itself.
