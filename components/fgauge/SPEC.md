# libfgauge.so + fuelgauged — specification

Blobs under study:

- `system/lib/libfgauge.so` (87808 bytes, ARM EABI5, C++, DT_NEEDED `libcutils.so`,
  `libutils.so`, `libc++.so`, `libdl.so`, `libc.so`, `libm.so`).
- `system/bin/fuelgauged` (13880 bytes, ARM EABI5, DT_NEEDED `libcutils.so`,
  `libutils.so`, `libdl.so`, `libc++.so`, `libc.so`, `libm.so`).

Line references are to the MediaTek 3.18 kernel tree. Addresses are virtual
addresses in the blobs' `.text`.

**Conclusion first:** on a kernel built without `CONFIG_MTK_HAFG_20` the pair
does nothing useful and cannot reach the kernel. The kernel's own software
fuel gauge owns the battery model and publishes state of charge; the userspace
library's only kernel interface, the `NETLINK_FGD` socket, does not exist, so
even `socket()` fails. The recommendation is to delete `bin/fuelgauged` and
`lib/libfgauge.so` and drop the init service and its dead attribute writes
(`patches/0001-drop-fuelgauged.patch`). If the init service is kept, this
component builds a `fuelgauged` that logs why it does nothing and exits 0.

## 1. `fuelgauged` is a loader

`fuelgauged` imports `dlopen`, `dlsym`, `dlerror`, `dlclose`, `open`, `write`,
`close`, `fcntl`, `__android_log_print`, `__libc_init` and the C++ runtime
support symbols. Its strings are:

```
/system/lib/libfgauge.so
<5>MTK_FG: Can't load library: %s
<5>MTK_FG: load 'libfgauge_setup' error: %s
/dev/kmsg
```

It opens `/dev/kmsg` for its log mirroring, `dlopen()`s
`/system/lib/libfgauge.so`, resolves `libfgauge_setup`, calls it once, and logs
failures through `__android_log_print` and `/dev/kmsg`. It has no loop of its
own: the library runs the daemon logic and blocks waiting for the kernel. A
failed `dlopen`/`dlsym` is the only path that returns from `main`.

## 2. `libfgauge` interface

`libfgauge_setup` is the entry point the daemon resolves (`0x45b0`). It
initialises a mutex and the library log, calls `fglog_init` / `fglog_set_level`,
calls `init_socket` (`0x48fc`), runs the initialization and algorithm-start
functions, and waits for a kernel notification before closing the socket and
returning. Other exported entry points include `fglog_*`, `fg_main_flow`,
`fg_suspend_flow`, `fg_resume_flow`, `fgauge_get_profile`,
`fgauge_read_d_by_v`, `fgauge_compensate_by_di`, `get_rtc_soc`,
`set_fg_soc`, `uisoc_smooth_tracking` and the rest of MediaTek's userspace
fuel-gauge engine. The complete exported-symbol table is read from the phone's
own copy by `tools/fgauge-extract.py` at build/test time (a device names the
stock file in `BoardConfig.mk` as `MTKOSS_fgauge_STOCK_LIB`; tests fall back to
`$MTKOSS_SYSROOT/system/lib/libfgauge.so`; the generated header stays in the
build/test output directory and is never committed).

Its own kernel interface is:

- `/dev/kmsg`, opened `O_WRONLY` by `fglog_init` (`0x4624`) for log mirroring;
- one netlink socket (`init_socket`, `0x48fc`): `socket(AF_NETLINK, SOCK_DGRAM,
  NETLINK_FGD)` — blob `0x4902`–`0x490a` passes 16, 2 and 26;
- if the socket succeeds, `bind()` to `struct sockaddr_nl` of length 12 with
  `nl_pid = getpid()` (`0x497c`–`0x49cc`), then `sendmsg`/`recvmsg` of
  `struct fgd_nl_msg_t` messages (`send_nl_message` `0x47e8`,
  `receiving_nl_thread` `0x4a94`).

No properties, no other device nodes, no child processes and no threads are
created by the library before the socket step.

### `struct fgd_nl_msg_t`

Defined once in `drivers/misc/mediatek/include/mt-plat/battery_meter.h:23-31`:

```c
#define FGD_NL_MSG_T_HDR_LEN 12
#define FGD_NL_MSG_MAX_LEN   9200
struct fgd_nl_msg_t {
    unsigned int fgd_cmd;           /* +0x00 */
    unsigned int fgd_data_len;      /* +0x04 */
    unsigned int fgd_ret_data_len;  /* +0x08 */
    char fgd_data[FGD_NL_MSG_MAX_LEN];
};
```

The values are in `platform/mt6735-k3.18/fgauge_kernel.h`. The command
numbering is in an inactive commented-out enum in `battery_meter_fg_20.c:500-534`
and in the library's own headers; no message is sent on this kernel because the
socket call fails first, so the command payload does not affect the replacement.

## 3. The kernel side of the socket is not built

`NETLINK_FGD` (protocol 26) is created in exactly one place:

```
drivers/power/mediatek/battery_meter_fg_20.c:63    #define NETLINK_FGD 26
drivers/power/mediatek/battery_meter_fg_20.c:4298  daemo_nl_sk = netlink_kernel_create(&init_net, NETLINK_FGD, &cfg);
```

That file is compiled only when `CONFIG_MTK_HAFG_20=y`
(`drivers/power/mediatek/Makefile:7-11`):

```make
ifeq ($(CONFIG_MTK_HAFG_20),y)
	obj-$(CONFIG_MTK_SMART_BATTERY) += battery_meter_fg_20.o battery_common_fg_20.o
else
	obj-$(CONFIG_MTK_SMART_BATTERY) += battery_meter.o battery_common.o
endif
```

The phone's kernel configuration sets `CONFIG_MTK_SMART_BATTERY=y`
(`arch/arm64/configs/ct07_go_defconfig:330`; the 32-bit copy
`arch/arm/configs/ct07_defconfig:334` does the same) and leaves
`CONFIG_MTK_HAFG_20` unset. The kernel therefore builds `battery_meter.o` and
`battery_common.o`, and no kernel socket is registered for protocol 26.

The consequence is at `socket()` itself. `netlink_create()` rejects a protocol
with no registered handler with `-EPROTONOSUPPORT`
(`net/netlink/af_netlink.c:614-638`: `request_module` at `:624`, then the
unregistered check at `:628-632`). The stock `init_socket` sees the negative
return and logs:

```
SOCKET af=16 type=2 proto=26 => EPROTONOSUPPORT
<3>MTK_FG: get control socket error, reason:Protocol not supported
```

It never reaches `bind`, `sendmsg` or `recvmsg`. After the failed socket and its
log lines the library logs `FG_DAEMON_CMD_SET_DAEMON_PID` and blocks forever
waiting for a kernel notification that cannot arrive; in the emulation it stays
alive until the test's timeout kills it. This is why the pair is dead on this
kernel, not a retry loop (the earlier stream note described a socket that
succeeded and `sendmsg` returning `ECONNREFUSED`; the kernel source shows the
failure happens one call earlier).

## 4. Sysfs attributes and init integration

The `FG_daemon_log_level` and `FG_daemon_disable` attributes belong to the
HAFG_20 platform driver:

```
drivers/power/mediatek/battery_meter_fg_20.c:3078  DEVICE_ATTR(FG_daemon_log_level, 0664, ...)
drivers/power/mediatek/battery_meter_fg_20.c:3105  DEVICE_ATTR(FG_daemon_disable, 0664, ...)
drivers/power/mediatek/battery_meter_fg_20.c:3205  device_create_file(&(dev->dev), &dev_attr_FG_daemon_log_level);
drivers/power/mediatek/battery_meter_fg_20.c:3206  device_create_file(&(dev->dev), &dev_attr_FG_daemon_disable);
```

Because that driver is not built, `battery_meter.c`'s platform device exists
(`battery_meter.c:4748`, `:4772`) but those two files do not. The init script
writes them anyway (`init.mt6735.rc:35-36`, `:39-42`, `:44-47`); those writes
fail with `ENOENT`, as they already do today.

The same init script starts the service from `on charger`
(`init.mt6735.rc:47`) and defines:

```
service fuelgauged /system/bin/fuelgauged
    class main
    user system
    group system
```

(`init.mt6735.rc:1106-1109`). It also `chmod 0666`s `/dev/kmsg` before starting
it (`init.mt6735.rc:27` and `:45`). The kernel creates `/dev/kmsg` as memory
device minor 11, mode 0644 (`drivers/char/mem.c:826,842`); `devkmsg_write`
accepts a userspace write and returns its length (`kernel/printk/printk.c:659-706`).
So on the phone the library can log to `/dev/kmsg`, but it still has no netlink
socket and never gets any battery data.

## 5. The kernel already owns the software gauge

The built-in software gauge computes state of charge in
`drivers/power/mediatek/battery_meter.c` (`gFG_capacity`,
`gFG_capacity_by_c`, `gFG_capacity_by_v`, `fgauge_read_capacity_by_v`) and
`battery_common.c`; the battery frame reports it as
`POWER_SUPPLY_PROP_CAPACITY`:

```
drivers/power/mediatek/battery_common.c:1638-1640  bat_data->BAT_CAPACITY = BMT_status.UI_SOC;
drivers/power/mediatek/battery_common.c:594-595    case POWER_SUPPLY_PROP_CAPACITY: val->intval = data->BAT_CAPACITY;
```

The userspace pair is an optional second implementation that this kernel was
never built to talk to. Implementing it would create a second source of truth
for charging and heat with no way to validate it against the kernel's model, so
it is deliberately not reimplemented.

## 6. Decision and how to remove the pair

- **Do not reimplement the fuel-gauge algorithm.** Delete `bin/fuelgauged` and
  `lib/libfgauge.so`, drop the `fuelgauged` service, the `start fuelgauged`
  line and the `FG_daemon_log_level`/`FG_daemon_disable` writes from the device
  init script, and remove both files from `proprietary-files.txt`. The hunks are
  in `patches/0001-drop-fuelgauged.patch`.
- If the init service is kept for now, build this component's `fuelgauged`
  instead of the blob: it logs one line and exits 0, touches no device and
  cannot occupy the charger-mode slot. It does not replace `libfgauge.so`;
  nothing in the image imports that library.

## Deliberate differences

Each difference from the stock implementation is intentional and has a reason.
Everything else in the contract above is matched or removed.

- **`fuelgauged` exits instead of loading the library and blocking.** The stock
  daemon `dlopen`s `libfgauge.so`, calls `libfgauge_setup()`, which fails
  `socket(AF_NETLINK, SOCK_DGRAM, 26)` with `EPROTONOSUPPORT` and then waits for
  a kernel notification forever. The replacement does not `dlopen` the library
  or call setup; it logs one message and returns 0. Reason: safety and
  availability — the stock path has no kernel channel and cannot affect
  charging, and an exiting daemon cannot hold a charger-mode slot. The init
  service must then be `oneshot`, or init restarts it every 5 s.
- **Logging path and message text differ.** The stock daemon and library write
  their diagnostics to `/dev/kmsg`; the replacement emits one info line through
  `__android_log_print` and does not open `/dev/kmsg`. Reason: the replacement
  is a single no-op notice and avoids touching any device node; log text and
  destination are not part of the charging contract.
- **No `libfgauge.so` replacement is shipped.** The stock library is deleted
  with the daemon (see `patches/0001-drop-fuelgauged.patch`). Reason: it has no
  kernel interface on this kernel and nothing in the image imports it; a stub
  would only preserve dead code.
- **No calibration-profile upload or netlink protocol implementation.** The
  stock library's only kernel channel is the absent `NETLINK_FGD` socket, and
  its payload/profile is not observable on this kernel (the socket fails before
  any message); the replacement does not create a second battery model.
  Reason: data integrity — charging limits and battery state remain owned by
  the kernel software gauge.
- **No identity, modem, telephony or emergency-call behaviour is touched.**
  The component performs no IMEI, MAC, serial-number or identity changes and
  does not dial, send messages or touch emergency calls.

## Emulated kernel answers

The differential test's emulator answers the kernel interfaces the pair uses
with the values below; `tests/run.sh` checks each answer against the kernel
source.

| answer | emulator | kernel evidence | test |
|---|---|---|---|
| `socket(AF_NETLINK, SOCK_DGRAM, 26)` | `-1/EPROTONOSUPPORT` | `net/netlink/af_netlink.c:614-638`; only `battery_meter_fg_20.c:4298` registers protocol 26, built only for `CONFIG_MTK_HAFG_20` (`drivers/power/mediatek/Makefile:7-11`), which `ct07_go_defconfig:330` does not set | `answers` probe + socket checks in `run.sh` |
| `socket(AF_NETLINK, SOCK_RAW, 26)` | `-1/EPROTONOSUPPORT` | same unregistered-protocol check after the type check at `af_netlink.c:614-617,628-632` | `answers` probe |
| `open("/dev/kmsg", O_WRONLY)` | fd | memory device minor 11 (`drivers/char/mem.c:826,842`); init `chmod 0666 /dev/kmsg` (`init.mt6735.rc:27,45`) and the service runs as uid system (`:1106-1109`) | `answers` probe + stock library trace |
| `write(/dev/kmsg, len)` | `len` | `kernel/printk/printk.c:659-706` returns the original `len` | `answers` probe + stock library trace |
| `open("/sys/devices/platform/battery_meter/FG_daemon_log_level", O_WRONLY)` | `-1/ENOENT` | created only by `battery_meter_fg_20.c:3205`, driver not built | `answers` probe |
| `access("/sys/devices/platform/battery_meter/FG_daemon_log_level", W_OK)` | `-1/ENOENT` | same absent node | `answers` probe |
| `open("/sys/devices/platform/battery_meter/FG_daemon_disable", O_WRONLY)` | `-1/ENOENT` | created only by `battery_meter_fg_20.c:3206`, driver not built | `answers` probe |

The test world is the phone's `$MTKOSS_SYSROOT/system` tree plus these answers:
`/dev/kmsg` is writable (the init script's charger-mode state), the HAFG_20
attributes are absent, and protocol 26 has no handler. These phone-dependent
facts are the `fgauge.conf` keys `kmsg_writable`, `has_daemon_attrs` and
`has_netlink_fgd` documented in `CONFIG.md`; a missing configuration file
gives the platform defaults (`kmsg_writable = false`, both HAFG_20 keys
`false`), and the test checks that documented difference explicitly. `BIND`,
`SENDMSG` and `RECVMSG` are never reached after the failed socket; if either
binary reaches them the test fails.

## Verified and unknown

Verified in emulation against the stock blobs:

- the stock daemon and the stock library opened `/dev/kmsg`, called
  `socket(AF_NETLINK, SOCK_DGRAM, 26)`, received `EPROTONOSUPPORT`, logged the
  error and the `SET_DAEMON_PID` line to `/dev/kmsg`, and then stayed blocked
  until killed;
- neither the stock pair nor the replacement wrote any
  `/sys/devices/platform/battery_meter` attribute, any charging parameter, or
  any accepted netlink message;
- the replacement exits 0, logs one line, and makes no kernel call beyond
  liblog's logging path (interposed as a log record).

Not verified, and what would settle each:

- **A kernel with `CONFIG_MTK_HAFG_20=y`**: the stock netlink interface would
  exist and the pair would be live. This component deliberately does not
  replace it; run the stock stack on such a phone or implement and test the
  protocol against that kernel before enabling this replacement there.
- **The exact purpose of the stock library's algorithm and its profile
  upload**: unobservable on this kernel because the socket fails before any
  message; not needed for the no-op replacement.
- **Whether anything on the phone starts `fuelgauged` outside `on charger`**:
  the device's init scripts start it only from `on charger`; a different init
  script must be inspected when porting.

## Corrections to the stream's earlier notes

- `init_socket` calls `socket(AF_NETLINK, SOCK_DGRAM, 26)` (blob `0x4902`–`0x490a`),
  not `SOCK_RAW` (which is type 3 on Linux/ARM), and the kernel fails that call
  with `EPROTONOSUPPORT` because protocol 26 is unregistered
  (`af_netlink.c:617-638`). The earlier emulation that returned a fake socket fd
  and showed `sendmsg`/`ECONNREFUSED` was not the phone's kernel behavior.
- After that socket failure the stock library logs and blocks waiting for a
  kernel notification; it does not retry the upload forever. The replacement's
  no-op behavior is still the right choice for the same reason: the kernel
  interface does not exist.
- `init_socket`'s `bind`/`sendmsg` path is never reached on this kernel; the
  message command numbers and profile contents are not part of the phone
  behavior and are not stored in this repository.
