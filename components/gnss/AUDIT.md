# Audit of kernel answers used by this stream

The committed tests (`tests/run.sh`) do **not** interpose or emulate the kernel:
they call the stock `libmnl.so` functions directly under `run32` and compare the
wire codec, deframer and obfuscator against them.  The kernel facts below are
the ones used in `SPEC.md` and in the boundary assumptions of any future
`/dev/stpgps` harness; they are checked against the kernel source of the
running CT07 kernel (the phone's kernel source tree).

An exploratory `LD_PRELOAD` run of `mnld` (kept in the scratch output directory,
not committed) only emulated `/dev/stpgps` for the fixed 6-byte 3332 reply and
redirected `/sys/class/gpsdrv/gps/*`, `/data/*`; it is not part of the proof.
On a clean CT07 kernel `/sys/class/gpsdrv/gps/*` does not exist because the
legacy `gps.c` driver is not built, so no answers from that shim are used by
the codec or by the replacement.

## 1. Configuration and device node

| Claim | Kernel evidence |
|---|---|
| CT07 is a CONSYS_6735 combo build with the STP GPS driver | `arch/arm/configs/ct07_defconfig:263-266` (`CONFIG_MTK_COMBO=y`, `CONFIG_MTK_COMBO_CHIP_CONSYS_6735=y`, `CONFIG_MTK_COMBO_GPS=y`); chip string `CONSYS_6735` at `drivers/misc/mediatek/connectivity/Kconfig:86-92,119-133` |
| `stp_chrdev_gps.c` is built for `CONFIG_MTK_COMBO_GPS`, legacy `gps.c` only for `CONFIG_MTK_GPS` | `drivers/misc/mediatek/connectivity/gps/Makefile:50-51`; `CONFIG_MTK_GPS` is not in `ct07_defconfig` |
| Node is major 191 minor 0, class/device `stpgps`, dynamic node creation enabled for CONSYS | `.../connectivity/gps/Makefile:39-42` (`WMT_CREATE_NODE_DYNAMIC=1`); `stp_chrdev_gps.c:35-36,487-518` |
| Userspace sees `/dev/stpgps` mode 0660 owner/group gps | `device-a11-open/rootdir/ueventd.mt6735.rc:30`; the mknod/chown lines in `init.project.rc:31,74,80` are commented out |
| Driver is registered by `do_gps_drv_init()` via `mtk_wcn_stpgps_drv_init()` because connectivity is built with `MTK_WCN_REMOVE_KERNEL_MODULE` | `.../connectivity/Makefile:5`; `.../common/common_detect/drv_init/gps_drv_init.c:28`; `.../common/common_detect/drv_init/inc/gps_drv_init.h:18`; `stp_chrdev_gps.c:556-568` |

## 2. `/dev/stpgps` file operations

| Claim | Kernel evidence |
|---|---|
| `open` turns on WMT GPS, fails `-ENODEV` if WMT or STP is not ready, rejects during reset with `-EPERM`, PID 1 bypasses, registers callback, initialises semaphores | `stp_chrdev_gps.c:389-436` |
| `write` caps the user copy at `MTKSTP_BUFFER_SIZE`, returns `-EFAULT` for count <= 0 or copy fault, `-ENOSPC` if STP accepts 0 bytes, otherwise the STP positive return | `stp_chrdev_gps.c:108-172` |
| `read` clamps count to `MTKSTP_BUFFER_SIZE`, blocks interruptibly in `wait_event_interruptible`, returns wait result on signal, copies at most returned bytes | `stp_chrdev_gps.c:174-252` |
| No `poll` method | `stp_chrdev_gps.c:465-473` |
| `release` unregisters callbacks, calls WMT GPS off, maps failure to `-EIO`, rejects during reset, PID 1 bypass | `stp_chrdev_gps.c:438-463` |
| Reset callback toggles `retflag` on WMTRESET start/end messages | `stp_chrdev_gps.c:355-387` |
| Event callback only sets `flag` and wakes `GPS_wq` | `stp_chrdev_gps.c:475-481` |
| **Buffer bug:** on CT07 `STP_GPS_BUFFER_SIZE` is 2048 (`CONFIG_MTK_GMO_RAM_OPTIMIZE=y`, `CONFIG_MT_ENG_BUILD` unset), while write/read still allow up to `MTKSTP_BUFFER_SIZE` (16384) into `o_buf`/`i_buf` | `stp_chrdev_gps.c:82-88,119-121,183-189`; `arch/arm/configs/ct07_defconfig:432` |

The last row is a kernel overrun risk: a replacement userspace must keep its
reads/writes below 2048 bytes (stock libmnl reads 0x200 at a time and its
largest frame is under 512 bytes, so stock paths stay safe).

## 3. Ioctl numbers and return values

| cmd | Claim | Kernel evidence |
|---:|---|---|
| 0, 1 | Always `-EINVAL`; STP enable/raw calls are compiled out | `stp_chrdev_gps.c:265-278` |
| 6 | Copies 4-byte `ENUM_WMTHWVER_TYPE_T` from `mtk_wcn_wmt_hwver_get()`, `-EFAULT` on fault | `stp_chrdev_gps.c:280-289`; return type `wmt_exp.c:250-261`; enum size 4 in `wmt_exp.h:122-131` |
| 7 | Copies 4-byte `UINT32` from `mtk_wcn_wmt_ic_info_get(WMTCHIN_HWVER)` | `stp_chrdev_gps.c:290-298`; `wmt_exp.h:170-177` |
| 8 | Copies 4-byte `UINT32` from `mtk_wcn_wmt_ic_info_get(WMTCHIN_FWVER)` | `stp_chrdev_gps.c:300-308` |
| 9 | Only reads efuse on `CONFIG_ARCH_MT6735`; other builds leave return 0 after logging | `stp_chrdev_gps.c:321-333` |
| 10 | Returns 0 (`rtc_GPS_low_power_detected()` stubbed to 0/false) | `stp_chrdev_gps.c:96-107,309-314` |
| 11 | Returns `mtk_wcn_wmt_co_clock_flag_get()` because `SOC_CO_CLOCK_FLAG=1` | `stp_chrdev_gps.c:315-320`; `gps/Makefile:39-40` |
| other | `-EFAULT` | `stp_chrdev_gps.c:335-338` |

`compat_ioctl` forwards to the same function (`stp_chrdev_gps.c:345-353`).
The legacy `gps.c` ioctls/sysfs are irrelevant on CT07 because that file is
not built (`gps.c:704-711,909-918`; Makefile line 51).

## 4. Power control through WMT

| Claim | Kernel evidence |
|---|---|
| GPS driver type is enum value 2 | `.../common/conn_soc/include/wmt_exp.h:107-117` |
| `mtk_wcn_wmt_func_on/off` send `WMT_OPID_FUNC_ON/OFF` | `.../common/conn_soc/linux/pri/wmt_exp.c:84-167` |
| Function control builds a 6-byte WMT command PDU (`PKT_TYPE_CMD`, `OPCODE_FUNC_CTRL`, type, on/off) over STP and expects a 5-byte event with status 0 | `.../common/conn_soc/core/wmt_core.c:343-422` |

## 5. STP transport framing

| Claim | Kernel evidence |
|---|---|
| Active implementation is conn_soc STP; task index GPS=2; buffer 16384 | `.../common/conn_soc/include/stp_exp.h:39-54`; Makefile selection `.../common/Makefile` (`CONSYS_%` -> `conn_soc/`) |
| UART full-set TX header bytes and CRC16 placement | `.../common/conn_soc/core/stp_core.c:2558-2607`; header formulas lines 2570-2573, CRC lines 2585-2589 |
| CRC16 algorithm/table (reflected, initial 0) | `.../common/conn_soc/linux/pub/osal.c:59-68,299-310`, checked in `stp_core.c:258-277` |
| Window size 7 and header/CRC sizes | `.../common/conn_soc/core/include/stp_core.h:112-121` |
| NAK disabled and delimiter disabled (static variables never changed) | `stp_core.c:40-44,1868-1871,2576-2579` |
| RX full-set state machine: sync `10xxxxxx`, seq/ack, type/length nibbles, header checksum, length <= 2048, payload, CRC, process | `stp_core.c:1790-2050` (sync 1822-1828, type 1866-1884, length 1887-1905, header sum 1920-1972, data 1975-2020, CRC 2021-2040) |
| Packet acceptance/queue/ACK and GPS queue-full flush | `stp_core.c:972-1178`, flush at 1109-1111 and 3086-3093 |
| `mtk_wcn_stp_receive_data` ring copy with wraparound | `stp_core.c:2713-2777` |
| Event callback registration flushes that type's RX queue | `.../common/conn_soc/linux/pri/stp_exp.c:200-216` |
| Kernel does not inspect/modify GPS payload; only 4-byte STP header, CRC16, ACK control are added/stripped | TX copies user buffer verbatim at `stp_core.c:2582-2583`; RX copies payload to ring at 1992-1998/2012-2013 and `stp_process_packet` queues it at 1043-1055 |

## 6. Not verified against hardware

No phone is attached, so the following remain unverified by execution and are
marked unknown in `SPEC.md`/`NOTES.md`: actual `/dev/stpgps` traffic on CT07,
whether the GPS DSP uses any escaping/obfuscation on received payloads, the
complete command payload field maps, and real integration with WMT power/reset
timing.  The offline codec tests prove byte-level identity with the stock
libmnl framing functions and the known 117-byte 3332 command vector, not
behaviour of the real chip.

## 7. Emulation shim used for the start-up vector (round 2)

The start-up vector in `tests/startup_vector.h` came from running stock
`xbin/mnld` under `run32` with a scratch `LD_PRELOAD` shim (kept outside the
the scratch directory, not part of the replacement).
Every answer the shim gave to the guest is either checked against the kernel
source or is explicitly synthetic:

| Shim behaviour | Kernel fact / qualification |
|---|---|
| `open("/dev/stpgps")` returns an fd backed by `/dev/null`, with `O_RDWR`/`O_NONBLOCK` flags accepted | CT07 has the STP GPS node `/dev/stpgps` (`stp_chrdev_gps.c:487-518`); shim does not emulate STP framing, it intercepts the byte stream directly. |
| `ioctl(req=10)` returns 0 | `COMBO_IOC_RTC_FLAG`: `rtc_GPS_low_power_detected()` is stubbed to 0/false (`stp_chrdev_gps.c:96-107,309-314`), so 0 matches. |
| `ioctl(req=11)` returns 0 | `COMBO_IOC_CO_CLOCK_FLAG` returns `mtk_wcn_wmt_co_clock_flag_get()` (`stp_chrdev_gps.c:315-320`); the real value depends on WMT state, not known without the combo driver.  The shim's 0 is synthetic (it affects mnld's clock-type branch, not the binary frame layout). |
| ioctls `0x5401/0x5402/0x540b` (TCGETS/TCSETS/TCFLSH) succeed | libmnl's `open_uart`/`set_baud` path (`libmnl.so:0x12c98,0x12d74`); on CT07 `/dev/stpgps` is not a tty, but the shim accepts them to keep libmnl on its binary port path; stock mnld skips the 3332 UART handshake for `/dev/stpgps` (`mnld:0x55f0`). |
| `open("/dev/gps")` returns `/dev/null` | **Not a kernel device on CT07**: the legacy `gps.c` driver is not built and no `/dev/gps` node is created by the kernel; mnld's open is an optional NMEA/sysfs path.  No chip-stream bytes depend on its content; failure is not used as evidence. |
| `/sys/class/gpsdrv/gps/*` files redirected to scratch files | Same legacy `gps.c` path, not built on CT07 (`gps/Makefile:50-51`, no `CONFIG_MTK_GPS`); values only keep mnld init calls non-fatal and are not used as kernel answers. |
| `NVM_GetFileDesc(lid=0x32)` returns a 52-byte record with `/dev/stpgps` at offset 0 and synthetic non-zero `gps_tcxo_hz` at 0x18 | The 52-byte record layout and offsets 0/0x18/0x1c/0x20/0x21 are from `mnld:0x4748`/`0x484c-0x48ce`/`0x55f0`.  The tcxo values are **synthetic** (zero values caused a divide-by-zero in mnld's init); they are not claimed to be CT07 NVRAM values.  They only affect dynamic fields in the `0x08` start-up payload. |
| property `persist.mtk.wcn.combo.chipid` = `0x6735` | CT07 is a CONSYS_6735 combo build (`ct07_defconfig:263-266`, `Kconfig:86-92`), while `0x3332` selects MT3332 UART paths in libmnl; 0x6735 is the real family id. |
| chip replies `0x31` (to `0x08`, 10 zero bytes) and `0x32` (to `0x0c`, echo of fragment sequence bytes) | Synthetic ACK frames chosen from the stock parser flags: post `0x9dc6` clears `G_flag` bit `0x8000` (the `0x08` wait bit at `0x61e4`), post `0x9e00` clears bit `0x20` (the `0x0c` wait bit at `0x6528`) and stores `LE16(p0..1)` which the loop compares with its fragment sequence at `0x65a6-0x65c8`.  They are **not** captured chip replies; real status/version fields are unknown. |
| `read` returns truncated synthetic frames split across calls as needed | Matches the kernel's opaque byte-stream contract `stp_chrdev_gps.c:174-252`; not a claim about real STP packet boundaries. |

The emulation proves only which bytes libmnl would put on the wire given these
inputs and the stock parser state; it does not prove the real hardware's
answers, tcxo values, or that a phone completes start-up with these bytes.

## 8. The mnld harness: every answer the emulated kernel gives

`tests/mnld_shim.c` is the emulated kernel of the daemon tests.  It answers two
device nodes and maps the sysfs attributes to files; nothing else is
intercepted, so the daemon runs its real code.  Each answer below cites the
kernel line that gives the same answer on the phone, or says that it is
synthetic and why that cannot change what is compared.

| Answer the shim gives | Why the kernel gives the same | 
|---|---|
| `open("/dev/stpgps", O_RDWR|O_LARGEFILE)` succeeds | The node exists as a character device major 191 minor 0, permissions `0660 gps gps` (`stp_chrdev_gps.c:35-36,77-80,487-518`; `device-a11-open/rootdir/ueventd.mt6735.rc:30`).  `GPS_open` accepts `O_RDWR` without `O_NONBLOCK` (`stp_chrdev_gps.c:389-436`) and the recording confirms both the path and the flags. |
| the descriptor is a plain byte stream: `read` returns at most the bytes available, `write` accepts any length | `GPS_read` copies at most `count` bytes out of the STP ring and blocks for more (`stp_chrdev_gps.c:174-252`); `GPS_write` passes the buffer to `mtk_wcn_stp_send_data` (`stp_chrdev_gps.c:108-172`).  The kernel adds its own 4-byte STP header and CRC, which userspace never sees (`stp_core.c:2558-2607`) — the shim models the userspace side of that boundary, which is what the recording shows. |
| `ioctl(fd, 11)` returns 3 | `COMBO_IOC_CO_CLOCK_FLAG`: `retval = mtk_wcn_wmt_co_clock_flag_get()` under `SOC_CO_CLOCK_FLAG` (`stp_chrdev_gps.c:315-320`).  3 is the value the recording captured, so this is the recorded answer, not a guess. |
| `ioctl(fd, 10)` returns 0 | `COMBO_IOC_RTC_FLAG`: `rtc_GPS_low_power_detected()` is stubbed to 0 (`stp_chrdev_gps.c:96-107,309-314`).  The recording's 0 agrees. |
| `ioctl(fd, 9)` returns 1 | `COMBO_IOC_D1_EFUSE_GET` returns the efuse word when `CONFIG_ARCH_MT6735` is defined (`stp_chrdev_gps.c:321-334`).  The recording's nonzero (1) proves the option is set in this build and is the value used. |
| any other ioctl fails with `EFAULT` | The driver's `default:` branch sets `retval = -EFAULT` (`stp_chrdev_gps.c:336-339`).  The recording shows `ioctl(12, TCGETS) = -1 EFAULT`, i.e. the termios probes fail exactly this way, not with `ENOTTY`. |
| `open("/dev/gps")` succeeds and accepts writes | `/dev/gps` is a character device of the legacy GPS driver, which is built on this phone (see SPEC.md §1.6: `ct07_go_defconfig:264` + `Kconfig:278-280` `select MTK_GPS` + `gps/Makefile:51`).  The driver keeps a 4096-byte buffer (`gps.c` `dat_buf`) that a reader drains; the shim's socketpair gives the same contract for the writer.  The recording shows the write sizes and the sentence set, which is what the test compares. |
| `/sys/class/gpsdrv/gps/{pwrctl,state}` exist and accept `write` | Same driver: attributes at `gps.c:704-711`, created by `class_create(THIS_MODULE, "gpsdrv")` and `device_create(..., "gps")`; the recording opens all five and their writes are the values the test checks. |
| the `state` attribute can be read back and returns the byte that was written | The driver stores the value it was given; the recording reads `"2"` back on every cycle, which is what the shim's file does. |
| chip replies: `0x31`/10 to `0x08`/106, `0x32`/2 to each `0x0c` fragment (echoing the sequence), `0x2c`/44 to `0x05`/5, and a per-cycle set `0x28`/8, `0x29`/57 ×4, `0x30`/57, `0x2c`/44 after each `0x1c` | **Synthetic in content, recorded in shape.**  The sizes, ids and the order are the ones the recording shows (NOTES-recording.md §2, §4, §6); the payload bytes are generated by the shim (counters and channel numbers), and no recorded payload is used.  The test therefore compares structure, never values, and this is the only part of the harness that is not a kernel answer — the kernel does not produce chip frames at all. |

| with `MNLD_SHIM_SKY` set (second run): per cycle `0x28`/8, one `0x29`/57 per made-up satellite above 10 degrees, on the first cycle `0x2a`/11 and the `0x2b`/46 navigation blocks, then `0x30`/57 and `0x2c`/44, obfuscated as after the download | **Synthetic in content and shape**, generated by `tests/sky.c` from a made-up receiver and made-up orbits.  The field layout is the one libmnl reads (`SPEC.md` §10), not one seen from the real chip; this run proves the daemon's decoding and solving, not the chip. |

What the harness cannot prove: that the real chip accepts the frames the
replacement sends.  The emulated chip only answers what the recording shows it
answers to the frames the stock daemon sends.  For the daemon's own frames the
shim is deliberately permissive, so a wrong payload size would show up as a
mismatch against `tests/mnld_tx_expected.txt`, but a wrong payload *content*
would not: the sizes and ids are the proof, the contents are not.

The same limit applies to the NMEA comparison: the shim captures text, and the
test checks the sentence set and order against the recording.  Field values are
this daemon's own.
