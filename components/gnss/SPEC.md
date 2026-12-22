# GNSS stream (`/dev/stpgps` and the closed engine beneath it)

This component specifies the GPS transport on the CT07 (MT6737T, MT6625L) and the
binary stream that the closed `xbin/mnld` / `lib/libmnl.so` exchange with the GPS
correlator/DSP core.  It also provides the open, offline-testable pieces: the wire
codec for that stream and a synthetic ephemeris/PVT core.

Addresses in `libmnl.so` and `xbin/mnld` are ELF virtual addresses in the stock
files in the phone's stock system image (both 32-bit ARM, stripped; mnld also
mixes ARM and Thumb-2 code, so addresses below were decoded with the right mode).
Addresses in kernel files are from the phone's kernel source tree.

## 1. Kernel ABI: `/dev/stpgps` and WMT/STP

### 1.1 Which driver is built

CT07 sets `CONFIG_MTK_COMBO=y`, `CONFIG_MTK_COMBO_CHIP_CONSYS_6735=y` and
`CONFIG_MTK_COMBO_GPS=y` (`arch/arm/configs/ct07_defconfig:263-266`).  The
selected chip string is `"CONSYS_6735"` (`drivers/misc/mediatek/connectivity/Kconfig:86-92,119-133`),
so the GPS character device is the STP one, **not** the old MT3326 `gps.c`
driver (`gps.c` is only built for `CONFIG_MTK_GPS`, not defined on CT07;
`drivers/misc/mediatek/connectivity/gps/Makefile:50-51`).  The connectivity
Makefile adds `-D MTK_WCN_REMOVE_KERNEL_MODULE` (`.../connectivity/Makefile:5`)
and the GPS init is invoked from `do_gps_drv_init()` in
`.../common/common_detect/drv_init/gps_drv_init.c:28` via
`mtk_wcn_stpgps_drv_init()`.

For `CONSYS_%` the GPS Makefile adds
`-DSOC_CO_CLOCK_FLAG=1 -DWMT_CREATE_NODE_DYNAMIC=1 -DREMOVE_MK_NODE=0`
(`.../connectivity/gps/Makefile:39-42`).  Therefore `GPS_init()` registers
major 191, one minor (`stp_chrdev_gps.c:35-36,77-80,487-518`), creates the
class/device names `stpgps` (`stp_chrdev_gps.c:511-515`) and the device node
appears as `/dev/stpgps` with permissions `0660 gps gps`
(`device-a11-open/rootdir/ueventd.mt6735.rc:30`).  The `mknod`/`chown` lines
in `init.project.rc` are commented out (`rootdir/init.project.rc:31,74,80`).

### 1.2 File operations

`struct file_operations GPS_fops` is at `stp_chrdev_gps.c:465-473`:

| Method | Behaviour | Source |
|---|---|---|
| `open` | Returns 0 immediately for `pid==1`, otherwise `-EPERM` while a WMT chip reset is in progress. Calls `mtk_wcn_wmt_func_on(WMTDRV_TYPE_GPS)`, failing `-ENODEV`; registers the reset callback; requires `mtk_wcn_stp_is_ready()`, else `-ENODEV` (note: WMT is left powered on in that error path); registers the GPS STP event callback; re-initialises the two semaphores. | `stp_chrdev_gps.c:389-436` |
| `write` | Serialises writers with `wr_mtx`. `count <= 0` gives `-EFAULT`. Copies at most `MTKSTP_BUFFER_SIZE` (16384) bytes from user to the static `o_buf`, then calls `mtk_wcn_stp_send_data(o_buf, copy_size, GPS_TASK_INDX)`. `written == 0` (no STP window/tx queue space) becomes `-ENOSPC`; any positive STP return is returned to user space. | `stp_chrdev_gps.c:108-172` |
| `read` | Serialises readers with `rd_mtx`. Clamps `count` to `MTKSTP_BUFFER_SIZE`, calls `mtk_wcn_stp_receive_data(i_buf, count, GPS_TASK_INDX)`. If empty, blocks in `wait_event_interruptible(GPS_wq, flag != 0)`, clears `flag`, retries; a signal breaks and returns the wait result (or 0 if data arrived). Copies the returned bytes to user; copy fault is `-EFAULT`. | `stp_chrdev_gps.c:174-252` |
| `ioctl` (`unlocked_ioctl` and `compat_ioctl` call the same) | Numeric commands only, see table below. Unknown command returns `-EFAULT`. | `stp_chrdev_gps.c:255-353` |
| `release` | PID 1 bypass. `-EPERM` during reset. Unregisters the STP/GPS callbacks, then `mtk_wcn_wmt_func_off(WMTDRV_TYPE_GPS)`; failure returns `-EIO` (but teardown already happened). | `stp_chrdev_gps.c:438-463` |
| `poll` | Not implemented. | `stp_chrdev_gps.c:465-473` |

`gps_cdev_rst_cb` is registered as a WMT message callback for
`WMTDRV_TYPE_GPS`.  A WMT reset-start message sets `retflag=1`; reset-end or
reset-end-fail clears it (`stp_chrdev_gps.c:355-387`).  `GPS_event_cb` only
sets `flag=1` and wakes `GPS_wq` (`stp_chrdev_gps.c:475-481`).

#### Ioctl numbers

The numbers are plain `#define`s, not `_IO*` encodings
(`stp_chrdev_gps.c:46-51`):

| cmd | Name | Effect |
|---:|---|---|
| 0 | STP enable/disable | Always `-EINVAL`; the call to `mtk_wcn_stp_enable()` is compiled out. |
| 1 | raw data | Always `-EINVAL`. |
| 6 | `COMBO_IOC_GPS_HWVER` | Copies `sizeof(ENUM_WMTHWVER_TYPE_T)` (4-byte enum) from `mtk_wcn_wmt_hwver_get()` to `arg`. |
| 7 | `COMBO_IOC_GPS_IC_HW_VERSION` | Copies 4-byte `mtk_wcn_wmt_ic_info_get(WMTCHIN_HWVER)` to `arg`. |
| 8 | `COMBO_IOC_GPS_IC_FW_VERSION` | Copies 4-byte `mtk_wcn_wmt_ic_info_get(WMTCHIN_FWVER)` to `arg`. |
| 9 | `COMBO_IOC_D1_EFUSE_GET` | On `CONFIG_ARCH_MT6735` maps physical `0x10206198` and returns the 32-bit value; on other builds logs and leaves return value 0 (CT07 is MT6737T; whether `CONFIG_ARCH_MT6735` is also selected by the platform is a build detail). |
| 10 | `COMBO_IOC_RTC_FLAG` | Returns 0: `rtc_GPS_low_power_detected()` is stubbed and always returns 0/false. |
| 11 | `COMBO_IOC_CO_CLOCK_FLAG` | Returns `mtk_wcn_wmt_co_clock_flag_get()` because `CONFIG_MTK_COMBO_CHIP="CONSYS_6735"` sets `SOC_CO_CLOCK_FLAG=1`.  The recording's answer is 3. |

The stock daemon issues 11, then 10, then 9, and gets 3, 0 and 1 back
(`NOTES-recording.md` §4.7).  It also probes the descriptor as a tty three
times (`TCGETS`, `TCSETS` with `B115200`, `TCFLSH`; all `ENOTTY` on this
driver), once before the first frame, once before the engine download and once
after it.

### 1.3 Buffer-size bug in this build

`STP_GPS_BUFFER_SIZE` is 2048 when `CONFIG_MTK_GMO_RAM_OPTIMIZE` is set and
`CONFIG_MT_ENG_BUILD` is not (`stp_chrdev_gps.c:82-86`).  CT07 sets
`CONFIG_MTK_GMO_RAM_OPTIMIZE=y` (`ct07_defconfig:432`) and does not set
`CONFIG_MT_ENG_BUILD`, so `i_buf` and `o_buf` are 2048 bytes, while
`GPS_write()` caps its copy to `MTKSTP_BUFFER_SIZE` (16384) and `GPS_read()`
allows `count` up to 16384 (`stp_chrdev_gps.c:119,183-189`).  A userspace write
larger than 2048 bytes or a read with a large count can overrun the static
buffers.  The stock userspace keeps frames below ~512 bytes (see §2), so it
does not hit this, but a replacement must not rely on it.  This is recorded in
`AUDIT.md`.

### 1.4 Power on/off and WMT packets

`mtk_wcn_wmt_func_on/off` forward to `mtk_wcn_wmt_func_ctrl()` with
`WMT_OPID_FUNC_ON/OFF` (`.../common/conn_soc/linux/pri/wmt_exp.c:84-167`) and
`WMTDRV_TYPE_GPS` is enum value 2 (`.../common/conn_soc/include/wmt_exp.h:107-117`).
`wmt_core_func_ctrl_cmd()` builds a WMT command packet:
`eType=PKT_TYPE_CMD`, `eOpCode=OPCODE_FUNC_CTRL`, `aucParam[0]=type`,
`aucParam[1]=on/off`, `u2SduLen=2`, 6-byte PDU; sends it over STP as task
`WMT_TASK_INDX`, then waits for a 5-byte WMT event with same opcode and status 0
(`.../common/conn_soc/core/wmt_core.c:343-422`).  GPS open/close therefore
toggles the GPS function in the combo chip through WMT; `/dev/stpgps` itself
does not do a separate PMIC/GPIO power sequence (except the MT6580-only clock
buffer calls, `stp_chrdev_gps.c:427-429,459-461`).

### 1.5 STP transport added/stripped by the kernel

Task indices: `GPS_TASK_INDX=2`; `MTKSTP_MAX_TASK_NUM=8`,
`MTKSTP_BUFFER_SIZE=16384` (`.../common/conn_soc/include/stp_exp.h:39-54`).
The active implementation for CONSYS is
`drivers/misc/mediatek/connectivity/common/conn_soc/core/stp_core.c`.

GPS uses the **UART full-set** STP path (the `btif_fullset` name is historical;
CONSYS has one STP parser).  A transmitted STP packet is
(`stp_core.c:2558-2607`):

```
byte 0 : 0x80 | (txseq << 3) | txack          (txseq/txack in 0..7)
byte 1 : (type << 4) | ((length >> 8) & 0x0f) (type = 2 for GPS)
byte 2 : length & 0xff                        (validated <= 2048 on RX)
byte 3 : (byte0 + byte1 + byte2) & 0xff       (header checksum)
bytes 4..4+length-1 : payload (the bytes GPS_write() passed)
bytes 4+length,5+length : CRC16(payload), little-endian
```

The CRC is `osal_crc16()`, initial value 0, reflected table with poly implied by
`crc16_table[1]=0xC0C1` (`.../common/conn_soc/linux/pub/osal.c:59-68,299-310`).
TX uses a 7-packet window (`MTKSTP_WINSIZE=7`,
`.../common/conn_soc/core/include/stp_core.h:116-121`), keeps entries in
`tx_buf` for retry, and decrements `winspace`; when no window or tx buffer is
available it returns 0 (`stp_core.c:2563-2618`), which `/dev/stpgps` exposes as
`-ENOSPC`.  `fgEnableDelimiter` and `fgEnableNak` are static zero-initialised
and never written, so no 0x55 delimiters are sent and NAK is disabled
(`stp_core.c:40-44,1868-1871,2576-2579`).

RX framing (`stp_parser_data_in_full_mode()`, `stp_core.c:1790-2050`):

- states `MTKSTP_SYNC` waits for a byte whose bits 7..6 are `10`; it extracts
  `seq=(b0&0x38)>>3`, `ack=b0&7`;
- next byte gives `type=(b1&0x70)>>4` and the high nibble of length
  (bit 7 is NAK, forced 0); next byte is length low and the following byte must
  equal `(b0+b1+b2)&0xff` (`stp_core.c:1920-1972`);
- length > 2048 resets to `MTKSTP_RESYNC1` and returns -1
  (`stp_core.c:1887-1905`); length 0 is a header-only ACK (updates window);
- payload bytes are collected in `rx_buf`, then 2 CRC bytes are checked with
  the same `osal_crc16()` (`stp_core.c:2021-2050,258-277`);
- `stp_process_packet()` accepts only `expected_rxseq == parser.seq`, queues
  the payload into `ring[type]` with `stp_add_to_rx_queue()`, advances ACK, and
  wakes the registered event callback (`stp_core.c:972-1178`).  If the GPS ring
  is full it flushes the GPS RX queue instead of queueing (`stp_core.c:1109-1111`).
- `mtk_wcn_stp_receive_data()` copies at most `length` bytes out of that
  16384-byte ring, handling wraparound (`stp_core.c:2713-2777`).
- `mtk_wcn_stp_flush_rx_queue(2)` zeros both ring pointers
  (`stp_core.c:3086-3093`).
- `mtk_wcn_stp_register_event_cb()` stores the callback and flushes that type's
  RX queue (`.../common/conn_soc/linux/pri/stp_exp.c:200-216`).

**What the kernel adds/strips:** only the 4-byte STP header, the 2-byte CRC16
and flow-control ACK packets.  It does not inspect or transform the GPS payload.
In particular the `AA F0 ... AA 0F` framing, byte stuffing and length/checksum
described in §2 are entirely in userspace (`libmnl.so`); the kernel treats them
as opaque stream bytes.  Reads/writes are byte streams: frames can be split
across several `read()`/`write()` calls (libmnl's read loop reads up to 0x200
bytes, `libmnl.so:0x12a50,0x12b00-0x12b06`).

### 1.6 Legacy `gps.c` — built, and part of the contract

The other driver in the directory (`gps.c`, MT3326 platform driver with
`pwrctl/suspend/status/state/pwrsave/rdelay` sysfs) **is** built on the CT07:
`arch/arm64/configs/ct07_go_defconfig:264` sets `CONFIG_MTK_GPS_SUPPORT=y`, and
`.../connectivity/Kconfig:278-280` gives that option `select MTK_GPS`, so
`.../connectivity/gps/Makefile:51` (`obj-$(CONFIG_MTK_GPS) += gps.o`) compiles
it.  `CONFIG_MTK_GPS` never appears in the defconfig itself because it is
selected.  The recording agrees: all five attributes open and accept writes for
the whole session, and `state` is read once per second
(NOTES-recording.md §3.3).

The `pwrctl` and `state` writes are therefore part of what a start and a stop
must do on this phone:

| attribute | start | stop | source |
|---|---|---|---|
| `pwrctl` | `"2"` (descriptor held open briefly) | `"0"` | recording |
| `state` | `"2"` after the aiding data is loaded | `"0"` after the device is closed | recording |
| `pwrsave` | `"1"` at daemon start-up only | — | recording (00:54:49) |
| `status` | 48 bytes at daemon start-up only | — | recording (00:54:49) |
| `suspend` | `"0"` at daemon start-up only | — | recording |

The attribute handlers are in `gps.c` (`DEVICE_ATTR` block at `gps.c:704-711`);
`pwrctl` parses an int and powers the block up for any non-zero value.

## 2. Userspace: mnld, libmnl and the chip stream

### 2.1 Processes and device use

`mnld` (`xbin/mnld`, 32-bit ARM) is the daemon; libmnl.so is its closed
navigation library.  mnld reads its configuration from NVRAM (52-byte GPS NVRAM
record, `mnld:0x4748`; field 0 is the DSP device path, expected `/dev/stpgps`),
`/data/misc/gps/mnl.prop`, and `/data/misc/gps/gps.conf`.  On a real start it
opens the socket `/data/gps_mnl/hal2mnld` (HAL side) plus
`/data/agps_supl/agps_to_mnl`, `/data/agps_supl/mnl_to_agps`, and
`/data/gps_mnl/mnld2hal`.

libmnl opens the configured device path with `open()` and, for a tty-like path,
programs it (`open_uart`/`set_baud` at `libmnl.so:0x12c98`, `0x12d74`):
`O_RDWR|O_NOCTTY|O_NONBLOCK` when the path equals the configured DSP UART
string, otherwise `O_RDWR|O_NOCTTY`; `TCGETS`/`TCSETS`/`TCFLSH` and baud rates from
9600..921600 are supported (`0x5401/0x5402/0x540b`; baud constants in
`libmnl.so:0x12d98-0x12e38`).  On `/dev/stpgps` the kernel supplies the STP
transport, so the important part is just read/write of the same byte stream.
`mnld` has a separate `GPS_Open()`/`hw_test_3332()` path (`mnld:0x5808`,
`0x56e8`) which, when NVRAM says the path is a UART (not `/dev/stpgps`), sends a
117-byte pattern from `mnld` rodata at `0x139f0` and expects the 6-byte reply
`aa f0 0e 00 31 fe` (`mnld` rodata `0x13a65`).  With `dev_dsp=/dev/stpgps`
`read_NVRAM()` (`mnld:0x55f0`) treats it as "not a 3332 UART port" and skips
that UART handshake.

Threads in libmnl (`libmnl.so:0x132a17-0x133979`): `MNL_THREAD_DSP_INPUT` runs
`thread_dsp_input_func` (`0x12a50`): loops reading up to 0x200 bytes from the
DSP fd (`0x92d4` read wrapper), then calls `mtk_gps_data_input(buf,len,&got)`
(`0x18915`).  Other threads are `MNL_THREAD_MNL` (`mtk_gps_run`, `0x194b8`),
`MNL_THREAD_PMTK_INPUT` (debug/PMTK socket), `MNL_THREAD_BEE`.  A 20 ms sleep
is taken when a read returns no data (`0x12c32-0x12c36`).


#### Files, sockets, properties and threads of the userspace side

The following are from mnld/libmnl strings and xrefs (shipping paths, not a
complete dump of every debugging knob):

- NVRAM: GPS record read through libnvram `NVM_GetFileDesc(lid=0x32)` into a
  52-byte structure (`mnld:0x4748`); field 0 is the DSP device path
  (`/dev/stpgps`), offsets 0x18/0x1c/0x20/0x21 are `gps_tcxo_hz`,
  `gps_tcxo_ppb`, `gps_tcxo_type`, `gps_lna_mode`.  `linux_gps_init`
  (`mnld:0x7f10`) also reads 16 bytes from
  `/data/nvram/md/NVRAM/CALIBRAT/EL6N_000` and writes initial clock/suspend
  state.
- Config files: `/data/misc/gps/mnl.prop` (also `/sbin/mnl.prop` fallback),
  `/data/misc/gps/gps.conf`, properties `persist.mtk.wcn.combo.chipid`,
  `service.nvram_init`, `persist.radio.mnl.prop`, `debug.mnl`,
  `debug.debug_nmea`, `debug.dbg2file`, `gps.clock.type`, `gps.gps.version`,
  `debug.gpsdbglog.enable`, `RAW_DEBUG_MODE`.
- Sockets: `/data/gps_mnl/hal2mnld` (HAL -> mnld), `/data/gps_mnl/mnld2hal`
  (mnld -> HAL), `/data/agps_supl/agps_to_mnl`, `/data/agps_supl/mnl_to_agps`,
  `/data/agps_supl/profile2mnl`, debug/logger sockets and the PMTK serial/socket
  debug port (`pmtk.conn`, `pmtk.serial.port`).
- Start-up order: `main` (`mnld:0x3b00`) calls `chip_detector` (`0x5894`),
  which loops `property_get("persist.mtk.wcn.combo.chipid")` up to 21 times
  (200 ms sleeps) until length > 5, then probes the DSP (skipped for
  `/dev/stpgps` as described above).  It then creates the sockets, initialises
  epoll and enters `epoll_wait`.  A HAL start command creates/starts the MNL
  threads (`mtk_gps_run`, `0x194b8`), which call into libmnl; libmnl opens the
  configured DSP device, spawns its DSP-input/PMTK/agent threads
  (`0x12a50`, `0x127cc`, `0x132a17-0x133979`), and starts reading frames.
  Errors at each step are logged and usually leave mnld alive in its epoll
  loop (or exit 1 if socket setup/sysfs init fails in the stock code); the
  52-byte NVRAM read failure makes `read_NVRAM` return without a device path.

### 2.2 Chip binary framing (confirmed by code and a real command vector)

The stream between libmnl and the GPS DSP is a sequence of frames:

```
AA F0                       sync, not stuffed
stuffed body:
    len_lo len_hi           uint16 LE; low 12 bits = payload_len + 4
    cmd  FE                 type = 0xFE00 | cmd; cmd is 0x14..0x4d
    payload[payload_len]
    csum_lo csum_hi         uint16 LE checksum
AA 0F                       trailer, not stuffed
```

Byte stuffing applies to every byte of the length field, type, payload and
checksum (`func_8a540`, `libmnl.so:0x8a540`):

- `0xAA` -> `0xDE 0xDF`
- `0xDE` -> `0xDE 0xE0`
- all other bytes unchanged.

The receiver reverses this (`0x2311c` state machine; `DE DF` -> `AA`,
`DE E0` -> `DE`).  `0xAA 0xF0` and `0xAA 0x0F` themselves are raw; an `0xAA`
inside the body must be escaped, which is how the trailer/sync are
unambiguous.

Checksum (`func_22e82`, `0x22e82`; checked by `func_22ed8`, `0x22ed8`, and
`func_8a05c`, `0x8a05c`): `csum = (sum16 of the len field (2 bytes), type
(2 bytes) and payload bytes) & 0xffff`, i.e. bytes from offset 2 of the
un-stuffed frame through the last payload byte, excluding sync, checksum and
trailer.  A 14-byte unstuffed descriptor layout inside libmnl is:

| offset | content |
|---:|---|
| 0..1 | `AA F0` |
| 2..3 | `len` (`payload_len + 4`, low 12 bits used) |
| 4..5 | `cmd` (low byte) and `0xFE` (high byte) |
| 6..9 | in the in-memory builder descriptor only: 32-bit pointer to payload (replaced by payload when serialising) |
| 10..11 | checksum |
| 12..13 | `AA 0F` |

Proof from the stock builder and serialiser (`func_22f66` at `0x22f66`,
`func_22df4` at `0x22df4`):

- `func_22f66(buf,cmd_field,payload_ptr,payload_len)`: sets `buf[0]=AA`,
  `buf[1]=F0`, `buf[2..3]=payload_len+4`, `buf[4..5]=cmd_field`,
  `buf[6..9]=payload_ptr`, `buf[10..11]=checksum(payload_len)`,
  `buf[12]=AA`, `buf[13]=0F`; it checks `payload_ptr != 0`.
- `func_22df4(ctx,hdr)`: writes bytes 0..1 raw (`7a284`), bytes 2..5 stuffed
  (`8a540`), reads the payload pointer from bytes 6..9 and writes
  `(len_field & 0xfff) - 4` payload bytes stuffed, writes bytes 10..11 stuffed,
  then bytes 12..13 raw (`7a284`).  `func_7a284`/`0x7a1dc` are plain stream
  append helpers with a circular context `{ptr, ... base@end}`.
- `func_9424` (`0x9424`) is the sender wrapper: checks `length < 0x800`,
  calls the builder with `type_field = arg0 - 0x200` and serialises to port 1.
  Because the wire `type` field is loaded little-endian and `func_22f14`
  (`0x22f14`) computes `(type + 0x200) & 0xffff <= 0xff`, a wire type of
  `0xFE00|cmd` yields command id `cmd`.

Length bounds in the stock code:

- deframer `func_23048` (`0x23048`): the deframed buffer length must equal
  `len_field + 6`, and `len_field - 4 <= 0x3f6` (payload <= 1014) is accepted;
  larger payloads are logged `HBD,ERR,PS,BIN,RX,INVAILD,PKT,LEN` and rejected.
- descriptor validators `func_22d1c`/`22d5c`/`22da0`/`22ed8` accept payload
  lengths up to `0x3fa`/`0x3f5` for the other internal descriptor shapes.
- the deframer ring is 512 bytes (`0x1ff` masks in `0x2311c`, `0x2319e`,
  `0x231d4`, `0x23238`); when its counter reaches 0x200 before a byte,
  `func_1e148` resets the deframer.  The practical maximum **received** frame is
  therefore just under 512 bytes, well below the 1014-byte validator cap.

That cap is the receive path only.  The **transmitted** frames are bounded by
`func_9424`'s `length < 0x800` check, and the recorded AP -> chip stream
carries 45 frames of 702..1402 payload bytes (wire 708..1424), the engine
download of NOTES-recording.md §4.13.  `chip_decoder_t` is therefore the
receive deframer and `chip_splitter_t` (added after the recording) is the
splitter for either direction: no ring, caller storage,
`CHIP_SPLITTER_PAYLOAD_MAX` bytes of payload.

A real check vector is the 3332 hardware-test command embedded in mnld rodata
(`mnld:0x139f0`, 0x75 = 117 bytes):

```
aa f0 6e 00 08 fe 1a 00 00 00 00 00 c3 01 a5 02 00 00 00 00
5a 45 00 80 04 80 00 00 1a 00 00 00 00 00 05 00 96 00 6f 3c
de df 8b 6d 04 04 00 d2 00 b7 00 28 00 5d 4a 1e 00 c6 37 28
00 5d 4a 8e 65 00 00 01 00 28 00 ff 00 80 00 47 00 64 00 50
00 d8 00 50 00 bb 00 03 00 3c 00 6f 00 89 00 88 00 02 00 fb
00 01 00 00 00 48 49 4a 4b 4c 4d 4e 4f 7a 16 aa 0f
```

When un-stuffed (`de df` at wire offset 40 becomes `aa`) its 110-byte length
field is `payload_len + 4` with `payload_len=106`; total is `110+6=116` bytes
(`117` on the wire because of the one escape); command is `0x08`, type
`0xFE08`, checksum bytes are `7a 16` = `0x167a` which equals the 16-bit sum of
bytes 2..111 of the un-stuffed frame.  The mnld handshake expects the reply
prefix `aa f0 0e 00 31 fe` (`mnld:0x13a65`), i.e. sync `aa f0`, len field
`0x000e`, type `0xFE31` (command `0x31`); the remainder of that reply is not
in rodata because only 6 bytes are compared.

### 2.3 Incoming data pipeline in libmnl

1. `thread_dsp_input_func` (`0x12a50`) reads bytes from the DSP fd in up to
   `0x200`-byte chunks.
2. `mtk_gps_data_input` (`0x18914`, exported) runs each byte through the
   `0x2311c` deframer state machine and calls `func_23048` to extract each
   complete frame; it then calls `func_18790` (`0x18790`) with the frame.
   `func_18790` logs `GpsDIFu`, writes the bytes into port object 1's buffer
   and feeds the stream parser `func_7ae40`.
3. `func_7ae40` matches the port-1 header/trailer patterns configured by
   `func_6c6c`: header `aa f0 00 00 00 00 00 00`, trailer `aa 0f 00 00`
   (zeros are wildcards), `0x7ae10`; it also decodes the packet fields and
   queues a complete packet pointer via callback `func_8a028` (`0x8a028`) into
   the packet queue `func_f630`.
4. `mtk_gps_main_flow` (`0x18a94`) drains that queue by calling `func_8a0a4`
   ("BinyCtl", `0x8a0a4`).  `BinyCtl` verifies the 14-byte descriptor header
   (`aa f0`, `aa 0f`), length fields (`22d1c`, `22d5c`, `22da0`), and checksum
   (`22ed8`, `22e82`), applies the payload obfuscation `func_958e`
   (`b = ror3(b) ^ 0x59`) once the engine download is done (§10.1), and calls `func_22f14` -> `func_95c4` (`0x95c4`) with
   `(cmd, payload_len, payload_ptr)`.
5. `func_95c4` dispatches command ids `0x14..0x4d` through a Thumb table at
   `0x97dc`; many commands copy fixed-size payloads into engine structures
   (`0x95c4` handlers 0x9854..0x9cae) and post-process them through a second
   table at `0x9d02`.  Verified examples: command `0x2c` is the first-time fix
   / initial time path (emits `$PMTK010,001*2E` and `$PMTK010,002*2D` at
   `0x9a10-0x9a34`, resets time state); `0x29` is the channel-control message
   with a sub-switch at `0x9b1c`; commands `0x2a..0x42`/`0x4a..0x4d` map to
   fixed-size measurement/status/config slots; unknown ids log `UdefCmd`.
   `0x40..0x4d` are bit-fields/feature masks (post handlers `0x9f92..0xa012`).

### 2.4 Data level of the chip stream and feasibility

The chip does **not** run the closed engine from the task description; libmnl is
the closed position engine and runs on the AP.  Evidence:

- `libmnl.so` contains the PVT/NMEA generator and APIs `mtk_gps_get_position`,
  `mtk_gps_get_measurement`, `mtk_gps_get_clock`,
  `mtk_gps_get_navigation_event`, `mtk_gps_get_sv_info` (dynsym), the solver
  debug logs (`KF_Init`, `NMEA`, `PMTK...MEAS`, `SV,%d,DOER,...ADR,...CP...`,
  `$PMTK...` strings at `0x133d05-0x138853`), and the AGPS/EPO decoding code.
- The chip protocol carries structured binary records keyed by command id, not
  finished fixes or raw ADC/IQ samples: commands are small fixed-size blocks
  (e.g. `0x2a`: 0xb bytes, `0x2b`: 0x2e bytes at base+0x76a+0x2e*idx,
  `0x37`: 0x46 bytes, `0x41`: 0x20 bytes, `0x42`: 0x18 bytes, `0x2c`: the
  initial-fix/time event) copied into engine state by `0x95c4`.  There is no
  command or buffer of correlator samples / 1-bit or 2-bit I/Q in the stream;
  acquisition and tracking loops therefore run in the GPS DSP/baseband, and
  the AP receives per-satellite tracking results (code/pseudorange, carrier
  phase/ADR, Doppler, C/N0, lock/state, time and channel status) plus control
  and status blocks.  The engine's measurement structures exposed to mnld
  contain exactly those fields (`PRRateInMeterPreSec`, `Cn0InDbHz`,
  `ReGpsTowInNs`, `state`, `PRN`; see `mnld` strings at
  `.../mnld.strings:1825-1832`).
- Navigation data: the engine has `mtk_gps_set_ephemeris/get_ephemeris`,
  `mtk_gps_get_word_parity`, `MTK_Bee_*` broadcast-ephemeris-extension code,
  and AGPS/EPO parsers; TLM/HOW words are logged in the Track Assist path
  (`PMTK013,...TA,SV,...TLM,%08X,HOW,%08X`, string `0x138940`).  Whether the
  DSP delivers raw 50 bps navigation bits to be decoded on the AP, or decoded
  broadcast ephemeris in a command block, is **not proven** by static analysis
  alone; `0x95c4`'s field handlers are consistent with decoded measurement/
  status/eph blocks, but the exact per-command field maps for the navigation
  blocks are not fully recovered.  This must be settled by recording a real
  start-to-first-fix trace on `/dev/stpgps` (or further disassembly of the
  command handlers and their consumers).

Feasibility verdict:

- An open **protocol codec** for the chip stream (framing, escaping, checksum,
  command encoding/decoding) is realistic and is implemented here (`src/chip_stream.c`);
  its framing/checksum/type mapping is fully specified and differentially tested
  against the stock libmnl functions.
- An open **PVT/ephemeris core** is realistic on the above data level: the
  hard real-time acquisition/tracking remains in the DSP, while an open AP-side
  solver can consume measurements (pseudorange/code phase, Doppler, C/N0, time)
  and broadcast ephemeris bits/structures with a standard least-squares/Kalman
  filter and GPS ephemeris decoder.  What is missing for a drop-in replacement
  of libmnl today is: (a) complete per-command payload field layouts, units,
  scaling and time tags, (b) confirmation of whether/where broadcast nav bits
  are decoded (DSP vs AP) and the exact ephemeris block format, (c) the mnld/
  HAL integration protocol (owned by re-gps) and status/control messages, and
  (d) on-device recording and validation.  The offline components in this
  repository intentionally do not claim a phone-tested position.

## 3. Open pieces in this component

- `src/chip_stream.h/.c`: stateless frame encoder and streaming frame decoder
  matching the `AA F0`/`AA 0F` format, byte stuffing, 12-bit length and 16-bit
  checksum, plus helpers for command-id mapping and the payload
  obfuscation (`0x958e`).
- `src/ephemeris.h/.c`: GPS L1 C/A subframe/word parser (30-bit words, TLM
  preamble/HOW extraction, subframes 1/2/3; the parity of the chip's words is
  checked by `gps_word_from_chip`, §10.5) and ephemeris field decoder; synthetic ephemeris generator
  and satellite ECEF position/clock computation used by the tests (IS-GPS-200
  formulas, synthetic parameters only).  The subframe WN field is 10 bits; the
  caller resolves the 1024-week rollover before using `gps_sv_position()`.
- `src/pvt.h/.c`: weighted least-squares PVT from pseudoranges with a
  linearised clock bias, using satellite ECEF positions and times supplied by
  the caller.
- `src/gnss_fix.h/.c`: one epoch of `0x29` channels plus ephemerides to a
  checked position (§10.6).
- `tests/run.sh` + `tests/test_gnss.c`: builds a 32-bit ARM harness with
  `armcc`, loads the stock libmnl.so, calls its internal framing/validation
  functions by address under `run32`, and compares them byte-for-byte/bit-for-bit
  with this implementation; also runs the synthetic ephemeris and PVT
  known-answer tests.

## 4. Unknowns / things that would settle them

- Complete meaning and scaling of every binary command id (`0x14..0x4d`), and
  which ones carry broadcast navigation bits versus decoded ephemeris.
- Settled in §10.1: the receive obfuscation `0x958e` is on after the engine
  download, on CT07 too.
- The first-frame startup sequence on real hardware: answered by the recording
  (§7); the payload *contents* of the frames there are still unknown.
- The 52-byte GPS NVRAM record format beyond offset 0 (`dev_dsp` string) and
  offsets 0x18/0x1c/0x20/0x21 seen in `read_NVRAM` (`mnld:0x484c-0x48ce`).

## 5. Round 2: command payload maps (ids `0x14..0x4d`)

All evidence here is static (`libmnl.so` addresses) plus the differential
tests in `tests/test_gnss.c` (`test_command_decode()`), which call the stock
payload parser `func_95c4` (`libmnl.so:0x95c4`) with the same test payload and
compare the bytes stored in the stock state against `chip_decode_message()`.

### 5.1 State layout used by the parsers

`func_95c4` works on one global buffer `S` (pointer loaded from GOT slot
`0x1e26e0`, runtime address `libmnl` base + `0x244aa0`).  Relative to `S` the
incoming blocks are copied to fixed slots or to indexed arrays:

| state field | offset in `S` | set by post handler | meaning / use |
|---|---:|---|---|
| ready flags | `S+0x00` | cmd `0x14` (`0x9e22`) | 1 after cmd14 |
| | `S+0x01` | cmd `0x1d` (`0x9e2a`), `0x32` (`0x9e00`) | command/ack marker |
| | `S+0x02` | cmd `0x28` (`0x9f5e`) | time/clock block ready |
| | `S+0x03` | cmd `0x2a` (`0x9f78`) | block ready |
| | `S+0x04` | cmd `0x40` (`0x9f92`) | header block ready |
| | `S+0x08` | cmd `0x41` (`0x9f9a`) | bitmask of received 0x41 slots |
| | `S+0x0c` | cmd `0x3a` (`0x9fac`) | header block ready |
| | `S+0x10` | cmd `0x3b` (`0x9fb4`) | bitmask of received 0x3b slots |
| | `S+0x14` | cmd `0x4a` (`0x9fc6`) | header block ready |
| | `S+0x18` | cmd `0x4b` (`0x9fce`) | bitmask of received 0x4b slots |
| | `S+0x1c` | cmd `0x4c` (`0x9fe0`) | header block ready |
| | `S+0x20` | cmd `0x4d` (`0x9fe8`) | bitmask of received 0x4d slots |
| | `S+0x24` | cmd `0x29` (`0x9f66`) | bitmask of channel status slots |
| | `S+0x28` | cmd `0x2b` (`0x9f80`) | bitmask of navigation-word slots |
| | `S+0x2c` | cmd `0x2c` (`0xa012`) | initial-fix/time block ready |
| | `S+0x2e` | cmd `0x2e` (`0xa004`) | block ready |
| | `S+0x30` | cmd `0x42` (`0x9ffa`) | block ready |

The engine parser `func_7b40` (`0x7b40`, which is called on the state buffer)
takes these ready flags, clears each bit when consumed, and builds the
internal engine output records.  The differential probe (`probe8`) confirmed
the output destinations listed below.

Other globals used by the post handlers:

- `G_cfg` = GOT slot `0x1e26c0` (base + `0x24f340`): configuration/result
  area used by commands `0x2f`, `0x31`, `0x33` (max offset used `0x203`).
- `G_flag` = GOT slot `0x1e26d4` (base + `0x2524d0`, 32-bit): event/status
  bits modified by commands `0x1d`, `0x31`, `0x32`, `0x33`.
- `G_status2` = GOT slot `0x1e26bc` (base + `0x2524d4`, 32-bit): status
  bits ORed by commands `0x30` and `0x2f`.
- `G_t0` = GOT slot `0x1e26dc` (base + `0x2523d8`, uint16), `G_t1` = GOT slot
  `0x1e26cc` (base + `0x2524ec`, uint16): values written by `0x31/0x32/0x33`.
- `G_2516ec` = GOT slot `0x1e26e4` (base + `0x2516ec`, `0x72` bytes): two
  special 57-byte channel records (cleared by `0x2c`, filled by `0x29` in the
  chip-specific branch `0x9908`).
- `G_251c78` = GOT slot `0x1e280c` (base + `0x251c78`): one-shot 61-byte
  capture from command `0x37`.

### 5.2 Incoming command table (`libmnl` parses with `func_95c4`)

Lengths are payload bytes after the 4-byte frame header.  Raw byte arrays are
stored verbatim unless a typed view is noted; all multi-byte views are the
byte orders used by stock `func_7b40`, not necessarily host little-endian.
Where units/scaling are not applied by libmnl they are marked unknown.

| id | handled? | len | copy destination / parser evidence | post-processing (`func_95c4`) and engine use |
|---:|---|---:|---|---|
| `0x14` | yes | 4 | `S+0x31` (`0x9854` handler, post `0x9e22`) | `S+0=1`; 4 raw flag bytes; parser `0x7b40` does not consume it |
| `0x15`..`0x1c` | no | any | default `0x9c5c` logs `UdefCmd`; no state copy | `0x1c` is also an outbound id with empty payload (see §5.3) |
| `0x1d` | yes | 2 | `S+0x35` (`0x9c8a` handler, post `0x9e2a`) | `S+1=1`; byte0 is subcommand 0..0x1b, byte1 raw.  Subcommand table `0x9e44` clears/sets `G_flag` bits: 0:clear 0x1, 1:clear 0x2, 2:clear 0x4, 3:clear 0x8, 4:clear 0x10, 5:clear 0x800, 6:none, 7:clear 0x10000, 8..19:none, 20:clear 0x20 and 0x40, 21:clear 0x20 set 0x40, 22:clear 0x80, 23:clear 0x100, 24:clear 0x200, 25:clear 0x20000, 26:clear 0x400, 27:clear 0x1000 |
| `0x1e`..`0x27` | no | any | default `0x9c5c` | no copy |
| `0x28` | yes | 8 | `S+0x37` (`0x985a`, post `0x9f5e`) | `S+2=1`; parser `0x7b60` builds output 32-bit at `out+0x44`, byte at `out+0x48`, 32-bit at `out+0x54`, byte at `out+0x58`; byte order is stock split-word order; bytes 1..4 are the receiver millisecond tick (§10.2) |
| `0x29` | yes | 57/channel | `S+0x3f + 57*slot` (`0x9864`/`0x993e`); channel slot is byte0 (0..0x24; bytes0x20..0x24 remapped into free slots via tables at `0x251e59`/`0x251e34` at `0x95f4`-`0x964c`; byte1 nonzero enables mapping).  Chip-specific branch `0x9908` copies to `G_2516ec + 57*(slot!=0x25)` | post `0x9f66`: `S+0x24 |= 1<<slot`; parser `0x7b40` loop `0x7bd0`-`0x7ee8` reads byte0 channel id and unpacked fields at `B+1..B+56` into two engine records (first at `out+0x5c8+0x24*slot`, second base `out+0xcd+0x28*slot`); parser `0x7f38` processes two records in `G_2516ec`.  Field groups read by parser (B = block start): byte `B+1`, byte `B+2` (type lookup), bytes `B+3..B+6`, LE16 `B+7..8`, `B+9..10`, byte `B+11`, LE16 `B+12..13`, `B+14..15`, `B+16..17`, byte `B+18`, LE16 `B+19..20`, 32-bit split `B+21..24` (`[B23,B24,B21,B22]` little-endian output), 32-bit split `B+25..28` (`[B27,B28,B25,B26]`), 16-bit `B+29..30`, `B+31..32`, `B+33..34`, `B+35..36`, `B+37..38`, 32-bit groups `B+39..42`, `B+43..46`, 16-bit `B+47..48`, `B+49..50`, `B+51..52`, `B+53..54`, `B+55..56`.  Field meanings and units: §10.3 (the payload is obfuscated on the wire, §10.1) |
| `0x2a` | yes | 11 | `S+0x75f` (`0x9948`/`0x9b7c`) | post `0x9f78`: `S+3=1`; parser `0x81ec`: `S+0x75f` low 5 bits -> `out+0x49`, `S+0x760..0x763` 32-bit -> `out+0x50`, `out+2=1`; remaining bytes copied but not read there |
| `0x2b` | yes | 46/sat | `S+0x76a + 46*slot` (`0x9954`); shared slot counter byte at base+`0x1e42a9`, reset by `0x2a/0x3a/0x40/0x4a` (`0x978e..0x97ac`) | post `0x9f80`: `S+0x28 |= 1<<slot`; parser `0x8224`-`0x8306` (gated by feature byte `*(ctx+0x251a24+0x4c)&1`) reads header bytes0..1 as LE16, bytes2..3 through lookup `0x4aeb8`, byte4, and ten 32-bit words from bytes `6..45` -> internal navigation record `out+0xae0+0x30*slot`; word packing from stock code: `(p[7]<<24)\|(p[6]<<16)\|p[8]\|(p[9]<<8)` at each 4-byte group.  Units: raw navigation words (subframe bits), no scaling in libmnl |
| `0x2c` | yes | 44 | `S+0xf32` (`0x9c96`/`0xa012`) | pre `0x95e2` clears byte base+`0x1e42a8`; post `0xa012`: `S+0x2c=1`.  Handler `0x99fe`: if byte at `0x252650`==1, emits `$PMTK010,001*2E`/`$PMTK010,002*2D` (`0x9a10`-`0x9a34`), `memset(S,0,0x13d0)`, clears `G_2516ec` (0x72 bytes), clears `0x252650`, calls `0x8af8`/`0x201bc`, then copies block.  Parser `0x7b40` builds fields at `out+0..`, `out+0x14..`, `out+0x2a..`, `out+0x40..`; raw time/initial-fix event, units unknown |
| `0x2d` | no | any | default | no copy |
| `0x2e` | yes | 40 | `S+0xf62` (`0x9b06`, post `0xa004` `S+0x2e=1`) | parser `0x7b40` builds `out+0xe/0xf` and `out+0x80..0xa7`; probe `0x2e` output bytes show repeated 16/32-bit unpacking; raw, scaling unknown |
| `0x2f` | yes | variable | sub = byte0, table at `0x9b14`/`0x9b20`; destinations in `G_cfg`: sub 4: `+0x1d9` len4; 5: `+0x1d7` len2; 6: `+0x2b` len6; 7: `+0x27` len4; 8: `+0x31` len4; 9: `+0x1b` len12; A: `+0x15` len6; B: `+0x0f` len6; C: `+0x01` len14; D: `+0x35` len414; E: `+0x1f9` len1 (handler r7=0; stock copies the sub byte because the copy loop uses caller len); F: `+0x1d3` len4; 10: `+0x1e7` len10; 11: `+0x203` len4; 12: logs error, no copy; 13: `+0x1dd` len10 | post `0xa01c` sub-table: status bits in `G_status2` (or0x1,1 0x2,2 0x4,3 0x8,4 0x10,5 0x20,6 0x40,7 0x80,8 0x100,9 0x1000,10 0x1000,11 0x200,12 0x10000,13 0x8000); sub 0x10 increments `G_cfg[0]` |
| `0x30` | yes | 0..61 | `S+0xf8a` (`0x9c4c`); 61 is the destination size, the recorded chip sends 57 (NOTES-recording.md 3.1) | post `0xa0fc` ORs `0x6d0c` into `G_status2`; parser no direct output (status/config block; units unknown) |
| `0x31` | yes | 10 | `G_cfg+0x1e7` (`0x9c7a`) | post `0x9dc6`: `G_cfg[0]=1`, clears `G_flag` bit `0x8000`, `G_t0=LE16(p0..1)`, `G_t1=LE16(p2..3)`; p4..9 copied. Reply to outbound `0x08` |
| `0x32` | yes | 2 | `S+0x35` (`0x9c8a`) | post `0x9e00`: `S+1=1`, clears `G_flag` bit0x20, `G_t0=LE16(p0..1)`; used as reply to outbound `0x0c` in the emulated start-up |
| `0x33` | yes | 10 | `G_cfg+0x1e7` (`0x9c7a`) | post `0x9da6`: `G_cfg[0]=1`, clears `G_flag` bit `0x4000`, `G_t0=LE16(p0..1)` |
| `0x34`..`0x36` | no | any | default | no copy |
| `0x37` | yes | 70 | `S+0xeec` (`0x9966`) | post `0x9d76`: if byte `G_251c78[0]==0`, set it to 1 and memcpy 61 bytes from `S+0xeec` to `G_251c78+1`; later repeats only copy to `S+0xeec`; parser no output |
| `0x38`..`0x39` | no | any | default | no copy |
| `0x3a` | yes | 5 | `S+0xe23` (`0x99a6`) | post `0x9fac`: `S+0xc=1`; parser `0x83dc` -> `out+6=1`, 32-bit split from p1..4 at `out+0x64` |
| `0x3b` | yes | 14/sat | `S+0xe28 + 14*slot` (`0x99b2`, shared slot counter) | post `0x9fb4`: `S+0x10 |= 1<<slot`; parser `0x8408` loops 14 blocks -> 18-byte output record at `out+0x11c0+0x12*i` (word/short fields, raw) |
| `0x3c`..`0x3f` | no | any | default | no copy |
| `0x40` | yes | 13 | `S+0xc16` (`0x9978`) | post `0x9f92`: `S+4=1`; parser `0x8308`: byte5 at `out+5`, 32-bit split p2..5 at `out+0x5c` |
| `0x41` | yes | 32/sat | `S+0xc23 + 32*slot` (`0x9986`, shared slot counter) | post `0x9f9a`: `S+8 |= 1<<slot`; parser `0x833a` loops 16 blocks: header p0..3, p2 selects 4 or 7 words (p4..p31) -> output record at `out+0xfc0+0x20*i` with word packing `(p6<<24)\|(p7<<16)\|p5\|(p4<<8)` |
| `0x42` | yes | 24 | `S+0xfc7` (`0x9998`) | post `0x9ffa`: `S+0x30=1`; parser `0x7b40` builds `out+0x16b4..` block (raw 24 bytes) |
| `0x43`..`0x49` | no | any | default | no copy |
| `0x4a` | yes | 10 | `S+0xfdf` (`0x99c0`) | post `0x9fc6`: `S+0x14=1`; parser `0x8482`: p0 -> `out+0x71`, 32-bit p1..4 -> `out+0x68`, 32-bit p5..8 -> `out+0x6c`, p9 -> `out+0x70` (split word order) |
| `0x4b` | yes | 47/sat | `S+0xfe9 + 47*slot` (`0x99ce`, shared slot counter) | post `0x9fce`: `S+0x18 |= 1<<slot`; parser `0x84de` loops 11 blocks -> output `out+0x12c0+0x30*i` with 7-byte header + ten 32-bit words (p7..p46; packing `(p8<<24)\|(p7<<16)\|p9\|(p10<<8)`) |
| `0x4c` | yes | 10 | `S+0x11ee` (`0x99e2`) | pre `0x97b2`: first time sets flag base+`0x1e42a8=1` and clears slot counter; post `0x9fe0`: `S+0x1c=1`; parser `0x859c`: p0 -> `out+0x7d`, 32-bit p1..4 -> `out+0x74`, 32-bit p5..8 -> `out+0x78`, p9 -> `out+0x7c` |
| `0x4d` | yes | 47/sat | `S+0x11f8 + 47*slot` (`0x99f0`, counter capped: slot>=10 rejected at `0x975e`) | post `0x9fe8`: `S+0x20 |= 1<<slot`; parser `0x85f8` loops 10 blocks -> output `out+0x14d0+0x30*i`, same 7-byte header + ten 32-bit words as `0x4b` |

### 5.3 Outgoing command builders (AP -> chip)

All complete-frame builders go through `func_22f66` (header builder,
`0x22f66`) and `func_22df4` (serialiser, `0x22df4`), called from:

- `func_9424` (`0x9424`): `r0` = command + `0x200` (wire type
  `0xfe00|cmd`), `r1` = payload length (< `0x800`), `r2` = payload.
  Callers (from `BL` scan): cmd `0x01` at `0x91d4c`; `0x02` at
  `0x91f5e`/`0x92020`; `0x03` at `0x921d2`/`0x922a8`; `0x04` at `0x917e8`;
  `0x05` at `0x91b24`; `0x07` at `0x91876/0x91894/0x918b2/0x918ce`;
  `0x08` at `0x4b3a`/`0x10e16`; `0x09` at `0x20156`; `0x0a` at `0x22b4e`;
  `0x0f` at `0x99c7e`; `0x10` at `0x91496`.
- `func_22fe2` (`0x22fe2`): alternate builder/serialiser (payload length
  passed as pair count ×2); callers: `0x61ee` sends cmd `0x08` (built by
  `func_521c`, 106-byte payload), `0x6534` sends cmd `0x0c` inside
  `func_521c` (payload 0x2bc or 0x578 bytes per fragment; stepper at
  `0x64aa`).
- `func_949c` (`0x949c`): variadic uint16-pair helper over `func_9424`.
  Callers send cmds `0x05`, `0x06`, `0x08`, `0x10` and one `0x1c`
  (`0x114e8`, `r1=0`, empty payload).  No caller in `libmnl` builds any id
  `0x14..0x4d` other than this empty `0x1c`.

Thus in the `0x14..0x4d` range only `0x1c` has a (zero-length) outbound
builder; all other ids in that range are receive-only (or unhandled).  Lower
ids `0x01..0x10` are reflected in the mnld-side handshake in §6.

### 5.4 Navigation bits (task 2)

**Broadcast navigation message words arrive from the chip; they are not
decoded into ephemeris parameters by the DSP.**  Evidence:

- Message id `0x2b` carries a 46-byte block per satellite: 6 header bytes
  plus ten 32-bit words in payload bytes `6..45` (table §5.2).  The slot
  bitmap `S+0x28` is filled by its post handler `0x9f80`.
- The state parser `func_7b40` at `0x8224`-`0x8306` reads those words and
  stores a 0x30-byte navigation record per satellite at
  `out+0xae0+0x30*i`; it also keeps a count at `out+0xd`.  The conversion
  from bytes to words is a simple byte reorder (`0x82b6`-`0x82de`), with no
  Hamming/parity check or ephemeris bitfield extraction there (the parity
  check exists elsewhere, `0x83d14`; word format in §10.5).
- `mtk_gps_get_navigation_event` (`0xedd8`) walks the per-satellite records
  (stride `0x30`, flag byte `+0xd`, type `+0xf`), copies 10 32-bit words
  (40 bytes) into the A11 navigation-message payload and returns it to
  mnld, which forwards it to the HAL as `0x77` (`AUDIT` / `re-gps` spec).
- `mtk_gps_get_word_parity` (`0xf5b8`) only copies 26 halfwords + 26 parity
  bytes already stored in the engine context (`ctx+0x5e8`, `ctx+0x61c`) and
  one uint32 (`ctx+0x650`); no parity polynomial is computed in libmnl.
  Track-assist logging `$PMTK013,...,TLM,%08X,HOW,%08X` (`0x138940`, used by
  `0x99f90`) also consumes already-received TLM/HOW words.  The
  `#DEPH`/PMTK path (`0x84270`, called from `0x18580`) only logs/forwards
  injected parameter words from the PMTK/AGPS input path.
- Therefore the bit-level `gps_decode_subframe`-like work is on the
  DSP/firmware side (or in an ephemeris consumer outside the recovered
  receive path); libmnl's visible contract is raw 10-word subframes
  (`0x2b`, and the similar 7-byte-header + 10-word blocks `0x4b/0x4d`),
  not decoded ephemeris fields.  What would settle the remaining AP-side
  decoder location is a trace of which function consumes `out+0xae0` beyond
  `mtk_gps_get_navigation_event`; no entry point for field extraction was
  found in this round.

## 6. Emulated start-up sequence on `/dev/stpgps` (superseded by §7)

This section records what an emulated run produced in the previous round and
what `tests/startup_vector.h` contains.  The recording of the real daemon
(§7 and `NOTES-recording.md`) shows the same first frames and continues past
them; the differences are listed in `NOTES-recording.md` §9.

The scratch emulation (an `LD_PRELOAD` shim kept out of the repository)
interposed `open/ioctl/read/write` for `/dev/stpgps`, redirected `/data` and
`/sys/class/gpsdrv/gps/*`, provided the 52-byte GPS NVRAM record with
non-zero `gps_tcxo_hz` at offset `0x18`, supplied property
`persist.mtk.wcn.combo.chipid=0x6735`, sent HAL init `0x00` then start `0x03`
to `/data/gps_mnl/hal2mnld`, and answered chip frames with synthetic
`0x31` (to `0x08`, 10 zero bytes) and `0x32` (to each `0x0c`, echoing the
fragment sequence bytes).  On a clean CT07 kernel `/dev/gps` has no driver
node; the shim supplied `/dev/null` for mnld's `/dev/gps` open (mnld's NMEA
path, no chip bytes), and returned 0 for the two STPGPS ioctls it issues
(10 = `COMBO_IOC_RTC_FLAG`, 11 = `COMBO_IOC_CO_CLOCK_FLAG`).

Opening `/dev/stpgps` itself is the power-on step: the kernel driver calls
`mtk_wcn_wmt_func_on(WMTDRV_TYPE_GPS)` and sends the WMT function-control
packet over STP (`SPEC.md` §1.4); there is no separate userspace power frame.
The resulting `/dev/stpgps` writes, in order, are committed as
`tests/startup_vector.h` (31 complete wire frames, hex).  Summary:

1. one frame cmd `0x08`, payload 106 bytes (`0x08` builder `func_521c`
   `0x521c`; payload starts `1a 00 00 00 00 00 c3 01 a5 02 00 00 00 00 ...`;
   includes chip/NVRAM-derived config fields);
2. twenty-eight frames cmd `0x0c` (payload first two bytes are LE16 sequence
   `01 00` through `1c 00`, payloads ~1394..1408 bytes; `func_521c`
   `0x6534` builds fragments from a runtime buffer; payload sizes vary with
   `func_8a540` escaping; example first frame wire length 1419 bytes);
3. one frame cmd `0x05`, payload 5 bytes `32 00 00 01 00` (wire 15 bytes);
4. one frame cmd `0x05`, payload 2 bytes `04 00` (wire 12 bytes).

`tests/test_gnss.c::test_startup_vector` deframes the vector, checks
sequence/ids and verifies `chip_encode_frame()` reproduces every wire frame
byte-for-byte.  Note that the `0x0c` fragment bodies are a runtime memory
image (addresses are ASLR-dependent); they are a regression vector for the
encoder, not a portable protocol constant.  The huge TX payloads (up to
~1408 bytes) exceed the receiver validator cap (`CHIP_MAX_PAYLOAD=1014`)
but are below the stock sender's `< 0x800` check; `CHIP_TX_MAX_PAYLOAD` is
therefore 0x7ff while `CHIP_MAX_PAYLOAD` remains the RX cap.

Time/position aiding and ephemeris injection are separate from this binary
startup burst: `mtk_gps_set_time` (`0xc264`), `mtk_gps_set_position`
(`0xc1c4`) and `mtk_gps_set_ephemeris` (`0xc338`) build an internal PMTK
`0xe2` command (subtypes 8/7/6, 0xdc-byte buffer) and enqueue it through
`0x9304`; our emulated run of mnld/HAL `0x46`/`0x47` messages did not reach
the binary writer before the engine was torn down, so the concrete
`/dev/stpgps` frames for aiding/ephemeris remain unknown (needs a complete
chip-reply/emulation run or a phone recording).  The static entry points and
argument sizes are recorded here.

### 5.5 Per-id index (every id `0x14..0x4d`)

| id | direction / builder | parser/handler (address) | payload / result |
|---:|---|---|---|
| `0x14` | receive only | func_95c4 handler 0x9854; post 0x9e22; parser 0x7b40 none | len 4; S+0x31 |
| `0x15` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x16` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x17` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x18` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x19` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x1a` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x1b` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x1c` | receive: unhandled; outbound empty payload via func_949c (`0x949c`; call `0x114e8`, `r0=0x1c`, `r1=0`) | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x1d` | receive only | func_95c4 handler 0x9c8a; post 0x9e2a / table 0x9e44; parser none | len 2; S+0x35 |
| `0x1e` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x1f` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x20` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x21` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x22` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x23` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x24` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x25` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x26` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x27` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x28` | receive only | func_95c4 handler 0x985a; post 0x9f5e; parser 0x7b40:0x7b60 | len 8; S+0x37 |
| `0x29` | receive only | pre 0x95f4; handler 0x9864/0x993e; post 0x9f66; parser 0x7b40:0x7bd0 | len 57; S+0x3f+57*ch |
| `0x2a` | receive only | handler 0x9948; post 0x9f78; parser 0x7b40:0x81ec | len 11; S+0x75f |
| `0x2b` | receive only | handler 0x9954; post 0x9f80; parser 0x7b40:0x8224 | len 46; S+0x76a+46*slot |
| `0x2c` | receive only | pre 0x95e2; handler 0x99fe; post 0xa012; parser 0x7b40 | len 44; S+0xf32 |
| `0x2d` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x2e` | receive only | handler 0x9b06; post 0xa004; parser 0x7b40 | len 40; S+0xf62 |
| `0x2f` | receive only | pre 0x9768; table 0x9b14/0x9b20; post 0xa01c | len var; G_cfg+sub-table |
| `0x30` | receive only | handler 0x9c4c; post 0xa0fc; parser none | len 61; S+0xf8a |
| `0x31` | receive only | handler 0x9c7a; post 0x9dc6; parser none | len 10; G_cfg+0x1e7 |
| `0x32` | receive only | handler 0x9c8a; post 0x9e00; parser none | len 2; S+0x35 |
| `0x33` | receive only | handler 0x9c7a; post 0x9da6; parser none | len 10; G_cfg+0x1e7 |
| `0x34` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x35` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x36` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x37` | receive only | handler 0x9966; post 0x9d76; parser none | len 70; S+0xeec |
| `0x38` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x39` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x3a` | receive only | handler 0x99a6; post 0x9fac; parser 0x7b40:0x83dc | len 5; S+0xe23 |
| `0x3b` | receive only | handler 0x99b2; post 0x9fb4; parser 0x7b40:0x8408 | len 14; S+0xe28+14*slot |
| `0x3c` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x3d` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x3e` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x3f` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x40` | receive only | handler 0x9978; post 0x9f92; parser 0x7b40:0x8308 | len 13; S+0xc16 |
| `0x41` | receive only | handler 0x9986; post 0x9f9a; parser 0x7b40:0x833a | len 32; S+0xc23+32*slot |
| `0x42` | receive only | handler 0x9998; post 0x9ffa; parser 0x7b40 | len 24; S+0xfc7 |
| `0x43` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x44` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x45` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x46` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x47` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x48` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x49` | receive: unhandled; no builder found | default `func_95c4:0x9c5c` (`UdefCmd` log, no copy) | none |
| `0x4a` | receive only | handler 0x99c0; post 0x9fc6; parser 0x7b40:0x8482 | len 10; S+0xfdf |
| `0x4b` | receive only | handler 0x99ce; post 0x9fce; parser 0x7b40:0x84de | len 47; S+0xfe9+47*slot |
| `0x4c` | receive only | pre 0x97b2; handler 0x99e2; post 0x9fe0; parser 0x7b40:0x859c | len 10; S+0x11ee |
| `0x4d` | receive only | handler 0x99f0; post 0x9fe8; parser 0x7b40:0x85f8 | len 47; S+0x11f8+47*slot |

## 7. The real start-up, cycle and shutdown (from a recording of the stock daemon)

`NOTES-recording.md` has the counts and the evidence; this section is the
contract the replacement daemon implements.  The recording is one cold and one
warm session on the phone, indoors, no fix.

### 7.1 Order of operations

Start, as one sequence (each item is one syscall or a small group of them):

1. `open(pwrctl)`, `write("2")`, `close` after about 340 ms.
2. `open("/data/misc/gps/mnl.prop")`, `open("/sbin/mnl.prop")`: usually
   `ENOENT`.
3. `open("/sys/class/BOOT/BOOT/boot/boot_mode")`, read 2 bytes.
4. NVRAM: `APCFG/APRDEB/GPS` opened and scanned byte by byte, then the 52-byte
   record read after a seek to offset 52; `APCFG/APRDCL/FILE_VER` read at
   offsets 3774 and 3844.
5. `open("/data/nvram/md/NVRAM/CALIBRAT/EL6N_000")`, read 16 bytes.
6. `open(chip_dev, O_RDWR|O_LARGEFILE)`.
7. `ioctl(chip, 11)`, `ioctl(chip, 10)`, `ioctl(chip, 9)`.  The recording's
   answers are 3, 0 and 1.
8. `open(nmea_dev)`.
9. `ARC.BIN` (4, 44, 16 bytes in three opens), `mtkgps.dat` (28960),
   `BEE.BIN` (512), `cache.dat` (28960).
10. `write(state, "2")`.
11. termios probe round: `TCGETS`, `TCSETS`, `TCFLSH` (all `ENOTTY`).
12. Frame `0x08`/106; the chip answers `0x31`/10.
13. Engine download: frames `0x0c`, 2-byte sequence + 1400 or 700 bytes
    (the last one the rest), each answered by `0x32`/2; 45 frames for the
    61440-byte image (§7.2).
14. termios probe round; frame `0x05`/5; answer `0x2c`/44.
15. Engine start burst: `0x05`/9, `0x05`/5 ×5, then the first cycle group with
    two extra frames: `0x00`/4, `0x01`/17, `0x03`/2, `0x03`/94, `0x04`/28,
    `0x08`/10, `0x08`/4, `0x1c`/0, `0x05`/2.
16. First NMEA write; then the cycle: each chip epoch (`0x28` ... `0x2c`) is
    followed by one group `0x00`/4, `0x01`/17, `0x03`/2, `0x03`/94, `0x08`/10,
    `0x1c`/0, `0x05`/2; after the first of these groups, once, `0x08`/2
    (answered by `0x14`/4).

Stop: frame `0x05`/2 (`04 00`), write the cached files back, close the NMEA device, close
the chip device, `write(pwrctl, "0")`, `write(state, "0")`, one `0x41` message
to the HAL.

The warm start is the same sequence; the engine download happens every time.

### 7.2 The frames and what libmnl puts in them

Derived from the builders in the stock `libmnl.so` (addresses below) and
checked by running the stock `mnld` + `libmnl.so` under the emulator
(every chip id of §7.4, synthetic NVRAM records, a fixed date): the open daemon
produces the same bytes (`tests/mnld_diff.sh`).  Run with the phone's own
NVRAM record and chip answers, the stock code reproduces the recorded frames
from `0x08`/106 through the burst, except the `0x01`/17 time field.  Split order below means a
32-bit value `v` stored as bytes `v>>16, v>>24, v, v>>8` (two halfwords, high
first; `chip_wr_split32`).

**`0x08`/106, start-up configuration** (`func_521c`, sent at `0x61ee` through
`func_22fe2`).  Inputs: the NVRAM GPS record (TCXO frequency at offset `0x18`,
LNA mode at `0x21`; nothing else in the record changes the frame), the chip
id, the image and two tables in `libmnl.so` (rodata `0xbb180`, 810 bytes: ten
72-byte rows, ten u32 clock thresholds, five float clocks, three u16[5]
tables), and the 8 bytes in front of the image.

| offset | content | source |
|---:|---|---|
| 0 | 26 | constant, `0x5c74` |
| 2..5 | 0 | download number and baud code (0 on the STP link), `0x5c70`.. |
| 6..7, 8..9 | TCXO / 57600, TCXO / 38400 (288 and 426 for 16.368 MHz) | `func_4df0` `0x4fc8`, `0x4ee0` |
| 10..13 | 0 | `0x5c9a`.. |
| 14..21 | the 8 bytes in front of the engine image | `0x5ae8`; the download starts 8 bytes on (`0x5af0`) |
| 22..23 | number of download frames, halves included (45) | `0x5c08` |
| 28 | 5 | constant |
| 30..57 | 14 halfwords from `func_4df0(flags, 0, TCXO)`: a step value per clock range (157 for 26 MHz exactly), 1571.328 MHz / TCXO as 8.24 fixed point, step / TCXO x 3142.656 / 16, `flags` (bit 2 = LNA mode 1, `0x5a4a`), two values from the u16 tables for listed clocks or computed for others, 2^24 x 4.092 / MHz, 2^24 x 3.069 / MHz, 2^26 x 1.023 / MHz (each as high, low halfword), TCXO / 1000 - 1; rounding by `func_2b670` | `0x4df0`-`0x5186` |
| 58..59 | GNSS mode: 3 for chip `0x0321` (5 for `0x0335`, 0 for `0x6735`) | chip key, `0x5330`.. |
| 60 | 1 if the configuration byte 23 is `0xfe` (not on this phone) | `0x4e7e` |
| 62..97 | the table row whose threshold is within 2 ppm of the TCXO (`func_4d10`): halfwords 0-4 and 9-17 of the row's 4-byte entries, bytes 5-8 | `0x4d10`-`0x4dcc` |
| 98..105 | `HIJKLMNO` | constants, `0x6002`-`0x6068` |

A TCXO with no matching threshold makes `func_4d10` read past its table into
the stack (16.368 MHz does); the open daemon leaves those bytes zero.

**`0x0c`, download** (`func_521c` `0x5af4`-`0x5c06`, sender `0x6534`).  The
image is cut into 1400-byte chunks (`(size + 1391) / 1400` of them, the last
one takes the rest).  A chunk with 14 or more bytes that the framing has to
escape (`0xAA`, `0xDE`, counted by `func_51e8`) goes as two 700-byte frames.
The phone's image has one such chunk (the 17th, 14 escapes), hence 45 frames
with frames 17 and 18 of 700 bytes and the last of 1240.  Each frame is the
LE16 number from 1 and the bytes.

**`0x05`, subcommands** (`func_91a6c`: subcommand byte, then one or two 32-bit
arguments in split order).

| frame | bytes | sender |
|---|---|---|
| after the download | `32` + 1 | `0x19db8` |
| burst 1 | `0a` + 0 + 0 (05/9) | `0x112e4` |
| burst 2..6 | `32`+0, `36`+0, `2a`+0, `34`+1, `15`+2 | `0x79b1e`, `0x79254`, `0x781d8`, `0x4f6e6`, `0x1135a` |
| end of each group | `29 00` (05/2) | `0x114f2` |
| stop | `04 00` (05/2) | `0x62c2`, `0x68de`, `0x19816` |

**The cycle group** (`func_10a68`, called at `0x114e0` once per chip epoch):

| frame | content | source |
|---|---|---|
| `0x00`/4 | next receiver tick: the tick of the last `0x2c` + 1000 ms, split order | `0x10d7a` -> `func_919b8` |
| `0x01`/17 | `[4..5]` = `ed 24` (an engine word, constant in every run and on the phone); `[11..14]` = GPS time of week / 1.5 s, split order (system time, GPS = UTC + 18 s in every run, -1 when the engine has no time); `[6..10]`, `[15..16]` per-satellite fields, 0 with nothing tracked | `func_91b88` `0x91bc2`-`0x91d4c` |
| `0x03`/2 | list type 0, empty: `00 00` | `0x921d2` |
| `0x03`/94 | list type 1: `01 2e`, then 46 (id, system) pairs: the 32 GPS PRNs in libmnl's search order (rodata `0x1b7634`), system `0x01`; GLONASS 1..14, system `0x10` | `0x922a8` |
| `0x04`/28 | 28 x `ff`, first group only | `func_914e0` |
| `0x08`/10 | `06 00 10 a8 e8 03 ff ff ff ff` | `0x10dc0`-`0x10e16` |
| `0x08`/4 | `10 00 10 00`, first group only | `0x10e94` |
| `0x1c`/0 | empty | `0x114e8` |
| `0x05`/2 | `29 00` | `0x114f2` |

**`0x08`/2** `18 00` (`0x67bc`), once after the first group following the burst.

What is proven and what is not:

- Proven by execution: every frame above from the stock code for the same
  inputs (the diff test, six NVRAM variants for `0x08`/106).
- Read from the code and confirmed by runs, not understood: the meaning of
  most fields (the chip's use of the clock block and table row, the constant
  `0x24ed`, the `0x08`/10 words).  The GLONASS part of the `0x03`/94 list is
  taken from the emulated output; the code that fills it was not located.
- Time fields: the stock engine's `0x01`/17 time runs about 1.5 s ahead of the
  system clock in the emulator; the diff test allows 3 s.  The 18 s offset is
  what the library uses for every date tried (2007-2028).
- The per-satellite fields of `0x01`/17 and the `0x02`/20 frames
  (`0x91f5e`, `0x92020`) are only filled once the engine tracks satellites;
  the open daemon sends the empty form.

### 7.3 Sizes

- The receive side never exceeds 512 bytes per `read()`, and a frame is
  regularly split across two reads.
- The seven 1 Hz frames are one `write()` of 199 or 200 bytes; the open
  daemon writes the first group (nine frames) the same way.
- Download frames are one `write()` each, 708..1424 wire bytes.

### 7.4 What depends on the chip and on the libmnl build

The stock daemon takes the chip id from `persist.mtk.wcn.combo.chipid`, which the
WMT loader publishes from the kernel, and libmnl selects by it.  Seen by running
the stock daemon once per id and reading what it sends:

| chip id | SoC | image | GNSS mode (58..59) | clock flags | frame `0x03` list |
|---|---|---|---|---|---|
| `0x0321` | MT6735, MT6737T | 61440 bytes, 45 frames | 3 | LNA bit only | 32 GPS + 14 GLONASS (`03`/94) |
| `0x0337` | MT6753 | the same image | 3 | LNA bit only | the same |
| `0x0335` | MT6735M, MT6737M | 45056 bytes, its own | 5 | bit 2 always set | 32 GPS only (`03`/66) |

Everything else in the exchange is the same for the three.

Two libmnl builds are known (`platform/*/gnss_releases.h`).  The Android 6 one
is the same file on the Ctyon CT07 and, as shipped, on the Meizu M5c.  The
Android 7 one has the same two tables and the same image for `0x0321` and
`0x0337`, a newer image for `0x0335`, and sends one frame more in the engine
start, before subcommand `0x15`: `05`/5 with subcommand `0x0f` and the value
1000.  Its `mnld` also talks to another HAL (`components/gps/SPEC.md` §10.2);
the open daemon always speaks the protocol of §8.2, so it goes with the open GPS
HAL or with a stock HAL of that generation.

With an unlisted build or chip there is no image: nothing is downloaded, and the
log has the hash of the file or the chip id.

## 8. The two interfaces towards the rest of the system

### 8.1 `/dev/gps`: NMEA

The daemon writes NMEA text; the GPS HAL reads it back through the same
character device (`components/gps` reads it in its state thread).  One write per
second, 326 bytes on this phone, eight sentences in this order:

| sentence | bytes with CR LF | fields |
|---|---:|---|
| `$GNGGA` | 69 | time, lat, N/S, lon, E/W, quality, satellites used, HDOP, altitude, geoid |
| `$GPGSA` | 45 | mode `A`, fix type, twelve SV slots, PDOP, HDOP, VDOP |
| `$GLGSA` | 45 | the same for GLONASS |
| `$GPGSV` | 17 | sentences, index, in view |
| `$GLGSV` | 17 | the same for GLONASS |
| `$GNRMC` | 71 | time, status, lat, N/S, lon, E/W, speed, course, date, mode |
| `$GNVTG` | 39 | course and speed in knots and km/h |
| `$GNACCURACY` | 23 | MediaTek's own sentence, one value in metres |

Numbers are plain NMEA with the field widths above; the values come from the
daemon's own state.

### 8.2 The HAL sockets

Both are `AF_UNIX` `SOCK_DGRAM`, one message per datagram, no framing and no
checksum.  They live in `/data/gps_mnl/` (the directory is a configuration key
in the replacement, so tests can move it).

mnld -> HAL (`mnld2hal`): a 1024-byte buffer, zero-padded, first little-endian
word = message id.  Ids this daemon sends: `0x42` (status), `0xeb` (location,
when there is a fix), `0x0a` (NMEA, if a HAL asks for it that way), and `0x41`
(going away) at exit.  The recording shows `0xe9`, `0xea` and `0x41` from the
stock daemon; `components/gps` parses the same table (`components/gps/SPEC.md`
§5.2), which is where the field layouts live.

HAL -> mnld (`hal2mnld`), two encodings on the same socket, both visible in the
recording (the stock daemon reads this socket with `read()` into a 1024-byte
buffer):

- **one byte**: `0x00` init, `0x01` cleanup, `0x02` stop, `0x03` start, `0x05`..
  `0x09` delete aiding data (`components/gps/SPEC.md` §5.1).  The recording has
  seven of these in two sessions: `0x00` twice before the first start, `0x01`
  once, `0x03` at each start, `0x02` at each stop.
- **a message**: the first little-endian word is the id, the arguments follow
  as in `components/gps/SPEC.md` §5.1.  The recording has eight: `0x83`
  (set id) six times and `0x84` (SUPL server) twice, each read as 1024 bytes.

Delete-aiding requests truncate the cached data files; the daemon does not
decode or synthesise their contents.  The aiding messages (`0x46`, `0x47`,
`0x7d`..`0x89`) are accepted and logged but not applied, because how the engine
takes aided time, position or SUPL data is not recovered (section 9).

The AGPS daemon link is a third encoding, on its own socket
(`/data/agps_supl/`): 48-byte messages with `0xfc` as the second word every two
seconds and 12-byte `{u32 1, u32 id, u32 arg}` messages asking the daemon for a
set id (`0xe9`) or a reference location (`0xea`), which mnld then forwards to
the HAL in the 1024-byte form.  This daemon does not open that socket.

## 9. The replacement daemon and its deliberate differences

`src/mnld/` builds the module `mnld`, installed as `/system/xbin/mnld` in place
of the stock binary.  Files: `mnld_main.c` (configuration, the order of
operations, the cycle loop), `mnld_chip.c` (device, ioctls, termios probe,
frames, download, receive dispatch), `mnld_frames.c` (the payloads of §7.2), `mnld_hal.c` (the two sockets),
`mnld_nmea.c` (the sentence writer).  Everything is configuration-driven
(`/vendor/etc/mtkoss/gnss.conf`; see `devices/ctyon-ct07/gnss/gnss.conf`).

Deliberate differences, each one a place where the replacement does not behave
like the blob:

1. **Payloads come from libmnl's builders, for the chips of §7.4.**  The frames
   of §7.2 are built as libmnl builds them; the tables and the image header
   are read at run time from the phone's `libmnl.so`
   (`chip.tables_file`, `chip.config_table_offset`/`_sha256`,
   `chip.sv_order_offset`/`_sha256`).  Without them the table fields of
   `0x08`/106 are zero and the `0x03`/94 list falls back to PRN order 1..32;
   both are logged.  The per-satellite fields stay empty (the daemon does
   not run libmnl's tracking state).
2. **The engine download comes from a file.**  `chip.download_file` names an
   image; without one the download is skipped and logged.  The CT07
   configuration points at the phone's own `libmnl.so`, checked by hash.
3. **The cached navigation data is read but never rewritten.**  The stock daemon
   truncates and rewrites `mtkgps.dat`, `cache.dat` and `mnl_nlp.dat` at every
   stop; this daemon has no fresh model to write and leaves the previous
   contents in place.  Delete-aiding requests still truncate them.
4. **No AGPS daemon link.**  `mtk_agpsd`, the SUPL sockets and the PMTK
   exchange are out of scope here (`SPEC.md` §8.2 of `components/gps` covers
   them); the daemon neither opens nor writes `mnl_to_agps`.
5. **Its own solver, not the engine's.**  Positions come from `gnss_fix.c`
   (§10.6): GPS L1 only, one epoch at a time, no filter, no aiding, no velocity
   (RMC/VTG speed and course stay empty).  The engine's own selection of the
   receive-time channel and its smoothing are not reproduced.
6. **Cycle timing.**  Like libmnl, the daemon sends one group per chip epoch
   (`0x2c`); if the chip stays quiet for 1.5 x `chip.tick_ms` it sends one
   anyway, with the tick one period on.  The burst follows the `0x2c`
   answer at once (the stock engine waits about 240 ms in the emulator).
7. **Aiding messages are accepted and not applied.**  The HAL's `0x46`
   (inject time), `0x47` (inject location) and `0x7d`..`0x89` (SUPL) messages
   are logged and dropped: the engine's aiding path is not recovered, and this
   daemon does not synthesise aiding data it cannot verify.

## 10. Measurements, pseudoranges and the fix (round 3)

This section supersedes the "units unknown" notes on `0x28`, `0x29`, `0x2a`,
`0x2b` and `0x2c` in §5.2 and §5.4.  Addresses are `libmnl.so` offsets.
"Stock-tested" means `tests/test_meas.c` calls the stock function under `run32`
and compares it with `src/`; "engine run" means the whole stock engine
(`mnld` + `libmnl.so` under the emulator, outside this repository's tests) was
fed frames of a made-up sky and inspected with a debugger.

### 10.1 Obfuscation of the receive direction

After the post-download `0x05`/5, `BinyCtl` (`0x8a0a4`) runs `0x958e`
(`b = ror3(b) ^ 0x59`, `chip_obfuscate`) over every received payload: the flag
is the u16 at engine base `+0x2525ea`, which stops being 1 once the download
is done.  So the chip sends `chip_deobfuscate(clear)` and the AP recovers
`clear = chip_obfuscate(wire)`.  This is why the recorded `0x29` blocks looked
wrong (`NOTES-recording.md` §3.5): byte 1 taking exactly the 32 values
`2 + 8k` is the image of the values 0..31 under the chip's transform, and once
the payloads are de-obfuscated every recorded `0x29` block has a one-bit
system byte, every `0x28` tick is 1000 ms after the previous one and every
per-cycle `0x2c` repeats the tick of its `0x28` (counts in
`NOTES-recording.md` §3.5).  The daemon de-obfuscates from that point on
(`st->rx_obfuscated`).

### 10.2 The epoch

One epoch is `0x28`, the `0x29` blocks, optional `0x2a` + `0x2b` blocks,
`0x30`, then `0x2c` (`0x7b40` turns the queued copies into one engine record;
`0x757c` copies it into the engine).

- `0x28`/8: bytes 1..4 (split order, below) are the receiver millisecond tick
  ("TTK" in the engine's debug output); `0x7b40` stores it at `out+0x44`,
  `0x757c` reads it back from there.  Stock-tested.
- `0x2c`/44: bytes 0..3 (split) repeat the epoch's tick; the engine logs
  `DtNxtMM` when they do not.  Bytes 40..43 are read as a second tick by the
  `TkDltIn` debug path; the recording never has the tick there, its meaning is
  not settled.
- Split order, used by every 32-bit field below: the value is
  `p[1]<<24 | p[0]<<16 | p[3]<<8 | p[2]` (`chip_rd_split32`).

### 10.3 The `0x29` channel block (57 bytes)

`B0` is the channel slot (`0x95c4` remaps 32..36; 37 and 48 are the two
special blocks of the chip-specific branch `0x9908`, present in every recorded
cycle).  The rest, with the record field `0x7b40` writes (R1 = `out+0x5cc+0x24*i`,
R2 = `out+0xcc+0x28*i`); every row is stock-tested by `test_meas_stock_fields`
(random blocks through `0x95c4` + `0x7b40`, then the records are compared):

| bytes | field | unit / use | record |
|---|---|---|---|
| 1 | satellite id | PRN for GPS | R1+1 |
| 2 | system | 1 GPS, 2 SBAS, 4 Galileo, 8 QZSS, 16 GLONASS, 32 BeiDou | R1+0 |
| 3 | C/N0 | dB-Hz (`mtk_gps_get_measurement` `0xe080` reports it unchanged) | R1+4 |
| 4, 5 | not known | | R1+6, R1+2 |
| 6 | quality | the pseudorange gate needs > 63, or > 48 with C/N0 > 23 | R1+7 |
| 7..8 | sync flags | level from `0x345f4` (below) | R1+10 |
| 9..10 | not known | | R1+12 |
| 12..13 | lock time | ms; 0 = not usable | R1+16 |
| 14..17 | not known | | R1+18, R1+20 |
| 18 | state | 5 = tracked (the only value `0x354b0` uses) | R1+22 |
| 19..20 | not known | | R2+0x0c |
| 21..24 | epochs | count of 1.5 s periods in the week (split) | R2+0x10 |
| 25..28 | chips | C/A chips since that epoch (split) | R2+0x14 |
| 29..30 | chip fraction | 2^-16 chip | R2+0x02 |
| 31..34 | range rate | 2^-16 m/s, positive when closing (`get_measurement` reports `-v/65536` m/s) | R2+0x1c |
| 35..38 | carrier phase | whole L1 cycles (split) | R2+0x24 |
| 39..40 | carrier phase fraction | 2^-16 cycle | R2+0x04 |
| 41..56 | not known | | R2+0x06, R2+0x01, R1+8, R1+32, R1+28, R1+30/R2+0x20, R2+0x18, R1+24 |

Sync level (`0x345f4`, stock-tested on 4000 random flag/state pairs): 17, 16,
15, 14, 13, 12, 11, 10 when `flags & m == m` for `m` = `0x888`, `0x088`,
`0x848`, `0x048`, `0x028`, `0x018`, `0x00c`, `0x00a` (first match); otherwise
2 if `state - 4 <= 1`, else 1; 0 for an empty slot.  `0x354b0` forms a
pseudorange only above level 9 (`0x36a08`); `mtk_gps_get_measurement` marks a
measurement valid when `flags & 0x308 == 0x308`.

### 10.4 Transmit time, receive time, pseudorange

- Transmit time (`0x34170`, GPS; called from `0x354b0` with R2+0x10, R2+0x14,
  R2+0x02): `t_tx = epochs*1.5 + (chips + frac/65536)/1023000`, reduced into
  the week.  `chip_meas_tx_time` performs the same operations in the same
  order and matches the stock function bit for bit on 2000 random inputs,
  including the week edges.
- Receive time: `0x35268` (called once, from `0x36308`) sets
  `t_rx = round(t_tx*1000 + 75) / 1000` from one channel; afterwards the engine
  advances `t_rx` by the tick difference.  In the engine run the channel was
  the one with the earliest transmit time or the last one (both gave the same
  millisecond); the selection (`0x343a4`) is not decoded.  `gnss_fix.c` uses
  the earliest transmit time in each epoch and solves for the clock bias, so
  the choice moves only the bias, not the position.
- Pseudorange (`0x36e34`-`0x36e52`): `(t_rx - t_tx) * c`, `t_rx` the double at
  engine `+0xe98`.  Engine run: 385 pseudoranges read at `0x36e52` agree with
  `(t_rx - t_tx(fields)) * c` within 0.5 mm.

### 10.5 Navigation words: `0x2a` + `0x2b`

- `0x2a`/11 opens a group: byte 0 low 5 bits = number of `0x2b` blocks that
  follow (`out+0x49`), bytes 1..4 (split) = tick (`out+0x50`); it also resets
  the shared slot counter and sets `out+2`, without which `0x757c` ignores the
  navigation records.
- `0x2b`/46: bytes 0..1 not known, bytes 2..3 little-endian satellite id,
  byte 4 subframe/page id, bytes 6..45 ten words (split order).
- Word format (what libmnl's own word decoder `0x83dd0` and parity check
  `0x83d14` expect): bit 31 = D29\*, bit 30 = D30\* of the previous word,
  bits 29..6 = the 24 data bits as transmitted (inverted when D30\* is 1),
  bits 5..0 = the parity bits.  `0x83dd0` undoes the inversion and `0x83d14`
  checks the six IS-GPS-200 parity equations; `gps_word_from_chip` does both
  and is stock-tested against `0x83d14` on 3000 words plus one flipped bit
  each.
- The `0x2b` path fills `mtk_gps_get_navigation_event` (`0xedd8`) only; in the
  engine run its words did not reach libmnl's ephemeris store (the bit decoder
  `0x83dd0` is fed from a separate ring, caller `0x8394c`, not decoded).
  Ephemeris injected through `mtk_gps_nmea_input` (`0x1df3c`,
  `$PMTK710`) was accepted (`$PMTK001,710,3`), but libmnl still did not fix
  in the engine run; its own position output was therefore not compared.

### 10.6 What the open side does with it

`chip_meas_decode`/`chip_meas_usable`/`chip_meas_tx_time` (chip_stream.c),
`gps_word_from_chip` + `gps_eph_builder_add` (ephemeris.c: subframes 1-3 of
one IODE give an ephemeris) and `gnss_fix_epoch` (gnss_fix.c: pseudoranges as
in 10.4, satellite position at the transmit time, Earth rotation during the
flight, four weighted least-squares passes through `pvt.c`, elevation and
DOP).  A fix is reported only with at least four satellites, a residual RMS
under 100 m, PDOP under 20 and a plausible height; otherwise the NMEA keeps
the "no fix" placeholders.  A fix is dropped when three NMEA cycles pass
without a closed epoch.

### 10.7 Corrected in this round

- `ephemeris.c` subframe 1 was not laid out as IS-GPS-200 (IODC LSBs and
  T_GD in word 4, t_oc/a_f2/a_f1 misplaced, URA/health shifted); libmnl's
  `$PMTK710` path rejected it (`710,2`).  Words 3, 7, 8, 9, 10 now follow the
  ICD and libmnl accepts the same ephemeris (`710,3`).
- `gps_sv_position` now adds the relativistic clock term
  `-4.442807633e-10 * e * sqrt(A) * sin(E)`.
