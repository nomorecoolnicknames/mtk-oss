# thermal — specification

Blobs under study: the stock `bin/thermal`, `bin/thermald` and
`bin/thermal_manager` from the reference phone's Android 6 system image, all
32-bit ARM and stripped. Addresses below are link-time virtual addresses with
the Thumb bit cleared (`.text` of `thermal` starts at 0x0c7c, of `thermald` at
0x0c94, of `thermal_manager` at 0x08a8). The `.plt` layout of each binary is a
20-byte header followed by 12-byte entries in `.rel.plt` order, so a `bl` to
`plt + 20 + 12*n` is import *n*. Kernel line references are to the 3.18 kernel
tree named in `platform/mt6735-k3.18/thermal_kernel.h`.

## 0. Summary and verdict

| blob | size | what it is | kernel interface it uses | verdict |
|---|---|---|---|---|
| `bin/thermald` | 17920 | registers a pid, on SIGIO broadcasts `android.intent.action.THERMAL_WARNING` / `..._THERMAL_DIAG` to the framework | `/proc/driver/thermal/clsd_pid`, `/proc/driver/thermal/clmutt_tmd_pid` | no replacement, delete |
| `bin/thermal` | 31244 | "thermal_repeater": registers a pid, forwards modem thermal thresholds/temperatures between the kernel and the modem over `rild-oem`, throttles network/CCCI channels on request | `/proc/driver/thermal/clwmt_pid`, `clmutt_tm_pid`, `tm_3Gpid`, `/proc/amddulthro/tm_pid`, `mdm_mdinfo*`, `/sys/kernel/ccci/version`, `/sys/class/net/*/operstate` | no replacement, delete |
| `bin/thermal_manager` | 18152 | vendor thermal *policy* engine: `dlopen("/system/lib/libmtcloader.so")`, pushes trip points and cooler bindings from `/etc/.tp/*.conf` | (none directly; the library writes `/proc/driver/thermal/...`) | cannot run at all; delete |

The short version is in section 6: none of the three sets a limit, a threshold
or a trip point itself, and the two that do anything at all only react to
kernel signals that this kernel never raises on this image.

## 1. Method

For each blob: `readelf` for layout and imports, `strings`/`.rodata` dump, a
Thumb disassembly with literal pools resolved and `bl` targets mapped to PLT
symbols, and a run under the emulation harness against the phone's system
tree. Every branch is described below with its binary address; the test only
exercises the paths reachable without a modem, binder or fabricated
`siginfo_t` (section 8).

## 2. Common ground: the kernel interface

The reference kernel enables `CONFIG_THERMAL=y`, `CONFIG_MTK_THERMAL_PA_VIA_ATCMD=y`,
`CONFIG_MTK_COMBO_WIFI=y` and `CONFIG_MTK_PLATFORM="mt6735"`. With those,
`drivers/misc/mediatek/thermal/` builds:

| proc/sysfs node | created at | built on this kernel? |
|---|---|---|
| `/proc/driver/thermal/clsd_pid`, `clsd_rst`, `clsd_dbt` | `mtk_cooler_shutdown.c:374`, `:382`, `:390`; `MTK_COOLER_SHUTDOWN_SIGNAL` is defined at `:17` | yes (`thermal/Makefile:10`, `obj-$(CONFIG_THERMAL)`) |
| `/proc/driver/thermal/clmutt_tm_pid` | `common/coolers/mtk_cooler_mutt.c:752` | **no**: guarded by `FEATURE_MUTT_V2`, which is 0 at `mt6735/inc/mt_cooler_setting.h:9` |
| `/proc/driver/thermal/clmutt_tmd_pid` | `common/coolers/mtk_cooler_mutt.c:758` | **no**: guarded by `FEATURE_THERMAL_DIAG`, which is 0 at `mt6735/inc/mt_cooler_setting.h:13` |
| `/proc/driver/thermal/clwmt_pid` | `common/thermal_zones/mtk_ts_wmt.c:1688` | yes (`common/thermal_zones/Makefile:38-40`, `CONFIG_MTK_COMBO_WIFI`) |
| `/proc/driver/thermal/mdm_sw`, `mdm_value`, `mdm_timeout`, `mdm_mdinfo`, `mdm_mdinfoex`, `mdm_mdinfoex_thre` | `common/thermal_zones/mtk_ts_pa_thput.c:536`, `:539`, `:542`, `:547`, `:553`, `:559` | yes; the last three under `MTK_TS_PA_THPUT_VIA_ATCMD == 1` (`:25-29`, `:545-563`) |
| `/proc/driver/thermal/tm_3Gpid` | `common/coolers/mtk_cooler_3Gmutt.c:492` | **no** — `common/coolers/Makefile:30` is commented out for mt6735 (only `mt6580` builds it at `:48`) |
| `/proc/amddulthro/tm_pid` | `common/coolers/mtk_cooler_amddulthro.c:677` | **no** — commented out at `common/coolers/Makefile:22` for mt6735 |
| `/sys/kernel/ccci/version` | — | **no** — the 3.18 CCCI driver creates no `/sys/kernel/ccci`: `ccci_core.c:364` comments out the sysfs init and `:367` calls `ccci_subsys_kernel_init()`, which only does DTSI/debug setup (`port_kernel.c:3335-3341`) |

All of these live under `/proc/driver/thermal` created by
`mtk_thermal_get_proc_drv_therm_dir_entry()` (`mtk_thermal_monitor.c:2510`)
except `/proc/amddulthro`, made in `mtk_cooler_amddulthro.c:671`.

The kernel ABI values above are in `platform/mt6735-k3.18/thermal_kernel.h`.
Values that can differ between phones are read at run time from
`/vendor/etc/mtkoss/thermal.conf` through `mtkoss_config_load("thermal")`,
with the platform defaults in that header; the keys, their defaults and the
`BoardConfig.mk` variable for the stock binary's CCCI table are documented in
`CONFIG.md`.

Every `*_pid` node is a `kstrtouint()` of the written decimal text into a
static PID (`mtk_cooler_shutdown.c:129`, `mtk_cooler_mutt.c:271`,
`mtk_ts_wmt.c:1344`). The kernel then, when the corresponding cooling device
changes state, looks the pid up with `find_vpid()` and sends `SIGIO` with a
filled `siginfo_t`. Nothing else is carried on that channel: the pid cannot
set a threshold, a trip point or a current.

The `siginfo_t` fields are the whole protocol:

| node | signal sender | `si_code` | `si_errno` |
|---|---|---|---|
| `clsd_pid` | `mtk_cooler_shutdown.c:228-232` (`_mtk_cl_sd_send_signal`) | `1` | `0` |
| `clmutt_tmd_pid` | `mtk_cooler_mutt.c:141-145` (`clmutt_send_tmd_signal`) | `2` = UL data back, `3` = no UL data (`:113-114`) | `0` |
| `clmutt_tm_pid` | `mtk_cooler_mutt.c:238-242` (`clmutt_send_tm_signal`) | `0` = MD on, `1` = MD off (`:240`) | `3` (`TM_CLIENT_clmutt`, `:213`) |
| `clwmt_pid` | `mtk_ts_wmt.c:744-748` (`wmt_send_signal`) | throughput level | `0` |

The kernel only updates its own cooler state when the signal was delivered
(`mtk_cooler_mutt.c:221-237`; `mtk_cooler_shutdown.c:220-233`). A missing or
uncooperative daemon leaves the state at 0, i.e. "not throttled", and the
thermal core tries again on its next poll. No limit is raised and no threshold
is widened by the absence of the daemon.

Node permissions and ownership match the modes passed to `proc_create()`:
the pid files are `S_IWGRP` with `proc_set_user(uid 0, gid 1000)` (for example
`mtk_cooler_shutdown.c:59-60,374-379`), so the daemons running as uid/group
`system` may write them; `mdm_mdinfoex_thre` is `S_IRUGO` only (`:559-562`),
and sysfs `operstate` is `DEVICE_ATTR_RO` (`net/core/net-sysfs.c:273,418`),
so both are read-only 0444. `proc_reg_write()` returns the handler's count
(`fs/proc/inode.c:217-229`), `proc_reg_unlocked_ioctl()` starts at `-ENOTTY`
(`:245-255`) and `proc_reg_poll()` starts at `DEFAULT_POLLMASK` (`:231-243`).

## 3. `bin/thermald` (17920 bytes)

### 3.1 Files and imports

`.rodata` (file offset 0x2b7c) holds, in order:
`/proc/driver/thermal/clsd_pid`, `/proc/driver/thermal/clmutt_tmd_pid`,
`thermald`, `START+++++++++ %d`, `Fail to write %d to %s %x`,
`Success to write %d to %s`, `Enter infinite loop`,
`sendBroadcastMessage(): Action: %s, Value: %d `, `activity`,
`android.app.IActivityManager`, `type`,
`sendBroadcastMessage(%s) caught exception %d`,
`getService() couldn't find activity service!`,
`android.intent.action.THERMAL_WARNING`,
`thermal shutdown signal received, si_signo=%d, si_code=%d`,
`android.intent.action.THERMAL_DIAG`, the two `TMD_Alert_*` messages,
`what!!!`.

`NEEDED`: `libcutils.so`, `libc.so`, `libutils.so`. The binder imports are the
`android::Parcel`/`String16`/`defaultServiceManager` group, i.e. built against
the private binder API, not `libbinder`'s `IBinder` interface;
`sendBroadcastMessage` at 0x0f68 talks to `activity` /
`android.app.IActivityManager` by hand, writing the interface token, the action
`String16` and one `int32`. **Guess**: the third argument of the transaction
is the value from the signal, as the log line prints it.

### 3.2 Function map (from `.ARM.exidx`)

| address | role |
|---|---|
| 0x0c94 | `main` |
| 0x0f68 | `sendBroadcastMessage(action, value)` |
| 0x11d0 | SIGIO handler (`SA_SIGINFO`) |
| 0x2390-0x2a34 | C++ runtime / `_start` support |

### 3.3 `main` 0x0c94

```
log(LOG_INFO, "thermald", "START+++++++++ %d", getpid())        ; 0x0cec
fd_csd  = open("/proc/driver/thermal/clsd_pid",      O_RDWR)    ; 0x0cbc, :0x0cca
fd_tmd  = open("/proc/driver/thermal/clmutt_tmd_pid", O_RDWR)   ; 0x0cca
sigemptyset(&sa.sa_mask); sa.sa_handler = 0x11d0; sa.sa_flags = SA_SIGINFO(4)
sigaction(SIGIO /*29*/, &sa, NULL)                              ; 0x0d12
sprintf(buf, "%d", getpid()); len = strlen(buf)
if (fd_csd >= 0) { if (write(fd_csd, buf, len) > 0) log("Success to write %d to %s") else log("Fail to write %d to %s %x"); close(fd_csd); }
same for fd_tmd                                                  ; 0x0d6a..0x0db6
log(LOG_INFO, "thermald", "Enter infinite loop")                ; 0x0dc4
for (;;) sleep(100);                                             ; 0x0dc8
```

Both opens are `O_RDWR` (flags 2). The pid text has no trailing newline (the
length is `strlen`, and the kernel's `kstrtouint` does not need one). Each write
is guarded by `fd >= 0`; a failed write is logged and the daemon continues.
On the reference kernel `clsd_pid` exists and `clmutt_tmd_pid` does not, so
only the first registration is written there.

### 3.4 SIGIO handler 0x11d0

`siginfo_t` layout as used: `si_signo` at +0, `si_errno` at +4, `si_code` at
+8 (the handler reads `[r1]` and `[r1,#8]`).

```
if (si_signo != SIGIO)                 -> log "what!!!" and return
if (si_code == 1) { sendBroadcastMessage("android.intent.action.THERMAL_WARNING", si_code);
                    log "thermal shutdown signal received, si_signo=%d, si_code=%d" }
if (si_code == 2) { sendBroadcastMessage("android.intent.action.THERMAL_DIAG", 0);
                    log "TMD_Alert_ULdataBack ..." }
if (si_code == 3) { sendBroadcastMessage("android.intent.action.THERMAL_DIAG", 1);
                    log "TMD_Alert_NOULdata ..." }
```

That is exactly the three `si_code` values `mtk_cooler_shutdown.c:230` and
`mtk_cooler_mutt.c:113-114` produce (section 2). `si_errno` is not examined.

### 3.5 Does anything listen?

The broadcasts are the only output of the daemon beyond the pid write.
Searching the framework, apps, priv-apps and etc of the LineageOS 16 tree for
`THERMAL_WARNING` or `THERMAL_DIAG` finds no package, jar or sepolicy label
that receives or declares either action. **Guess**: on the vendor Android 6
image a MediaTek framework service consumed them; that service is not in the
Android 11 image either.

## 4. `bin/thermal` (31244 bytes) - "thermal_repeater"

### 4.1 Files, imports, strings

`.rodata` (file offset 0x39e8): the LOG_TAG `thermal_repeater`,
`setMdTpThreshold`, `recvMdThermalInfo`, `MdToggle`, `queryMdThermalInfo`,
`sigpipe test recv sig = %d`, `/sys/kernel/ccci/version`,
`Can't open %s: %s`, `Can't read %s: %s`, `down`, `RildConnect %s`,
`rild-oem`, `[%s] ret=%d, strLen=%d, %s`, `ERROR`, `URC,%d,%d`,
`[%s] sensor=%d temp=%d`, `/proc/driver/thermal/mdm_mdinfoex`, `%d,%d`, the
`sscanf` formats `%d,%d,%d,%d,%d,%d`, `%d,%d,,%d,%d,%d` and `%d,%d,%d,%d`,
`/proc/driver/thermal/mdm_mdinfo`, `/dev/null`,
`fail to timer_settime base_timer`, `invalid level %d, ignored`,
`set_md_toggle_throttle cur=%d set=%d`, `MDTM_TOG,%d`,
`oh, %s (%d)%s`, `reset_timers_3Gmd unlimit`, `CMD MODE %s %d`,
`/proc/driver/thermal/clwmt_pid`, `START+++++++++ %d`,
`Fail to write %d to %s %x`, `Success to write %d to %s`,
`/proc/driver/thermal/clmutt_tm_pid`, `/proc/amddulthro/tm_pid`,
`/proc/driver/thermal/tm_3Gpid`, `/proc/driver/thermal/mdm_mdinfoex_thre`,
`Can't open/read mdinfoex_thre: %s`, `%d,%d,%d,`, `socket %d`,
`THERMAL,%d,0,%d,%d\n`, `THERMAL,%d,%d\n`, `Fail to select. error (%d)`,
`END-----------`, `select timeout`.

`.data` at virtual address 0x6000 holds a CCCI port table: five 0xe4-byte
records, each a 32-bit record id followed by seven 32-byte NUL-padded
device-node paths (`/dev/...` or empty). The table exists only inside the
stock binary; `tools/thermal-extract.py` scans the ELF sections of the file
named by the device's `MTKOSS_thermal_CCCI_PORTS` in `BoardConfig.mk` (tests
fall back to `$MTKOSS_SYSROOT/system/bin/thermal`), validates the five-record
shape and emits `thermal_ccci_ports.h` at build/test time. No copy of the
table is stored in this repository and the replacement does not use it (there
is no daemon).

`NEEDED`: `libcutils.so`, `libc.so`, `libnetutils.so`. The two `libnetutils`
imports are `ifc_set_throttle` and `ifc_set_txq_state`.

### 4.2 Function map

| address | role |
|---|---|
| 0x0c7c | `main` |
| 0x1508 | SIGPIPE handler: `log("sigpipe test recv sig = %d")` |
| 0x1520 | `get_ccci_version()` |
| 0x155c | throttle the four `ccemni0..3` interfaces |
| 0x1660 | open the `rild-oem` socket (`socket_local_client`) |
| 0x1670 | receive and parse one `rild-oem` message (`recvMdThermalInfo`) |
| 0x1974 | set the CCCI port TX queue state for one device node (`ifc_set_txq_state`) |
| 0x1aac | SIGIO handler (`SA_SIGINFO`) |
| 0x1fcc | `timer_create` notification function (**guess**: periodic re-apply of 0x1974) |

### 4.3 Two modes

`main` branches on `argc == 3` (0x0c80):

**Command mode** (`thermal <iface> <n>`), 0x0c96-0x0d3a: copies `argv[1]` into
a 16-byte buffer, `atoi(argv[2])`, logs `CMD MODE %s %d`, then walks two name
tables in steps of 0x11 bytes:

* against `wlan0` (0x081e0, 3 entries) - on a prefix match
  `ifc_set_throttle(name, n*1000, n*1000)`;
* against `ccemni0` (0x082f0, 4 entries) - on a prefix match
  `ifc_set_throttle(name, -1, n)`.

Then it returns 0. No file is opened and no pid is registered. **Guess**: this
is a hook an `init.rc` script would use; nothing in the reference device tree
calls it.

**Daemon mode** (any other argc, i.e. the service start):

```
fd = open("/proc/driver/thermal/clwmt_pid", O_RDWR)     ; 0x0d54, no fd check
log("START+++++++++ %d", getpid())
sa.sa_handler = 0x1aac; sa.sa_flags = SA_SIGINFO; sigaction(SIGIO, &sa, 0)
sprintf(buf, "%d", getpid()); write(fd, buf, strlen(buf)); close(fd)
                                                        ; and the same for
                                                        ;   /proc/driver/thermal/clmutt_tm_pid
                                                        ;   /proc/amddulthro/tm_pid
                                                        ;   /proc/driver/thermal/tm_3Gpid
                                                        ;   (the last is guarded by fd >= 0)
timer_create(CLOCK_REALTIME, {notify=0x1fcc}, &timerid)  ; 0x0f3e, failure only logged
signal(SIGPIPE, 0x1508)                                  ; 0x0f72
sleep(60)                                               ; 0x0f62
for (;;) {                                              ; 0x0f86
    access("/proc/driver/thermal/mdm_mdinfoex_thre", R_OK)
    if (ok) { open/read 0x4f bytes; sscanf("%d,%d,%d,") into three ints; }
    for (s = 0; s < 3; s++) {                           ; 0x102a
        sock = rild_oem_connect();  if (sock < 0) { sleep(5); retry }
        if (sock != last[s]) send(sock, {4-byte length}{payload "THERMAL,%d,0,%d,%d\n"})
        send(sock, {4-byte length}{payload "THERMAL,%d,%d\n"})   ; query
        ... select() on the socket, on readable: recv_and_parse(sock, -1)
    }
    close(sock);                                        ; 0x12c0
}
```

On the reference kernel only `clwmt_pid` of those four exists (section 2), so
only that one registration is written.

The message framing on `rild-oem` is a 4-byte length word followed by the
text; the daemon sends the length in its own `send()` (0x10c2, 0x10d2) and the
payload in a third `send()` (0x10e2). Partial sends produce `-2`, `-3`, `-4`
error codes which are logged as `oh, %s (%d)%s` with the function tag
(`setMdTpThreshold` at 0x1120, `queryMdThermalInfo` at 0x122c).

`get_ccci_version()` (0x1520) opens `/sys/kernel/ccci/version`, reads two bytes
and returns `buf[0]-'0'`; on open failure it returns 1, on an empty read 0. On
this kernel the node does not exist, so it always returns 1.

### 4.4 SIGIO handler 0x1aac

`si_signo` must be SIGIO. It then dispatches on `si_errno` (the second word of
the `ldm.w r1, {r2, r5}` at 0x1ac2) with `si_code` in `r4`:

| `si_errno` | client | action |
|---|---|---|
| 0 | `clwmt` (WMT/Wi-Fi) | clamp `si_code` up to 1000 (0x1ae0-0x1aea); if it changed since the last one, for `i` in 0..2 read `/sys/class/net/wlan<0..2>/operstate` and, if it does not read `up`, `ifc_set_throttle("wlan<i>", v, v)`; then 0x155c with the value |
| 1 | `mdulthro` | cache check; `v == 0 -> v = 1`; 0x155c(v) |
| 2 | `mddlthro`/`dtxpwr` | cache check; for `si_code` in 1..8: 0x155c(-1) and two `timer_settime()` calls on the `base_timer`; logs `fail to timer_settime base_timer` on error |
| 3 | `clmutt` | MD on/off toggle: logs `set_md_toggle_throttle cur=%d set=%d` and sends `MDTM_TOG,%d` to the modem over `rild-oem` |
| other | - | `what!!!` |

0x155c walks `/sys/class/net/ccemni<0..3>/operstate` (stride 0x32) and, when
the interface is not `down`, calls `ifc_set_throttle("ccemni<i>", -1, level)`.

`si_errno == 3` and `si_code` in {0,1} are what `clmutt_send_tm_signal()` sends
(`mtk_cooler_mutt.c:187` neighbourhood, :238-242); `si_errno == 0` matches
`wmt_send_signal()` (`mtk_ts_wmt.c:721-755`).

**Important**: the handler's value never becomes a *thermal* limit. It is
passed to `libnetutils`' `ifc_set_throttle(ifname, rx_kbps, tx_kbps)` /
`ifc_set_txq_state()`. 0x1974 selects one of the `.data` 0xe4-byte records by
`(si_errno, ccci_version)` and calls `ifc_set_txq_state` on a **device node**
(`/dev/ccci_ioctl0`, `/dev/ttyC0`, ...), with `/dev/null` mapped to `NULL`. The
stock `libnetutils.so` must therefore be the MediaTek-patched one whose
`ifc_set_txq_state()` accepts a CCCI port node. The AOSP `libnetutils` in an
Android 11 tree has no such overload (**guess**: it would fail with
`EINVAL`/`ENODEV`).

### 4.5 Blob bug found while testing

The `Fail to write` log of the `amddulthro` registration prints the *previous*
path: the literal loaded at 0x0e7a is 0x03c6c =
`/proc/driver/thermal/clwmt_pid`, not the amddulthro node it just tried to
write (0x0e86 `str r3, [sp]`). Harmless, but it means the stock logs cannot be
used to tell which node was missing.

## 5. `bin/thermal_manager` (18152 bytes)

`main` at 0x08a8, `libc++.so` + `libdl.so` + `libcutils.so`:

```
log(LOG_INFO, "thermal_manager", "thermal_manager Service started!, argc %d", argc)
for (i = 0; i < argc; i++) log("... argv[%d] %s")
h = dlopen("/system/lib/libmtcloader.so", RTLD_NOW=0? /* arg 2 is 0 */)   ; 0x0902
log("thermal_manager dlopen")
if (!h) { log("thermal_manager can't load library: %s", dlerror()); return -1; }   ; 0x0928
loadmtc = dlsym(h, "loadmtc")                                  ; 0x0934
if (!loadmtc) { log("thermal_manager loadmtc error: %s", dlerror()); dlclose(h); return -1; }
if (argc == 2)      ret = loadmtc(argv[1]);                    ; "[backward-compatiable] change thermal policy"
else if (argc >= 3) { property_get("thermal.manager.data", "0 0 0 0 -1 0");
                      sscanf(..., "%d %d %d %d %d %d", ...);   ; load_propertydata
                      ... open("/etc/.tp/.<policy>", "r") for thermal_policy_00..03,
                      enable/disable, property_set("thermal.manager.data", ...) }
else                ret = loadmtc("/etc/.tp/thermal.conf");    ; 0x0c2c, "loadmtc  etc .tp thermal.conf"
dlclose(h); return ret;
```

The service line in the reference `init.mt6735.rc` starts it with no
arguments, so it takes the `argc < 2` path, i.e.
`loadmtc("/etc/.tp/thermal.conf")`.

Neither dependency exists in the LineageOS 16 tree this project builds on:

* `/system/lib/libmtcloader.so` - absent; the `dlopen()` fails, `main` returns
  -1 before it ever touches a file or a property. Observed under the emulation
  harness: the program exits with status 255 and its only I/O is the failed
  `open()` of the library.
* `/etc/.tp/` (and so `/etc/.tp/thermal.conf`) - absent.
* The reference device tree's `proprietary-files.txt` lists
  `bin/thermal_manager` but not `lib/libmtcloader.so`, and no `.tp` file.
  Whether the stock Android 6 image on the phone shipped them is **unknown**;
  it would be settled by listing `/system/lib` and `/system/etc/.tp` of that
  image. On the image we have, the blob cannot work.

### 5.1 The Android 11 tree already carries this program

`vendor/mediatek/thermal_managerlib/thermal_manager.c` (144 lines, built
32-bit as `thermal_manager`) is the source of the same program:
`dlopen("libmtcloader.so", RTLD_NOW)`, `dlsym("loadmtc")`, `argc == 2` ->
`loadmtc(argv[1])`, `argc == 3` -> `change_policy(argv[1], atoi(argv[2]))`,
otherwise `loadmtc("/vendor/etc/.tp/thermal.conf")`. It depends on exactly the
same two things we do not have: `libmtcloader.so` and a `.tp` policy tree
(there at `/vendor/etc/.tp`, here at `/etc/.tp`). So dropping the blob removes
nothing that the Android 11 tree would otherwise provide; if a policy library
and tree are obtained later, the A11 module is the one to fix.

## 6. What the kernel does without these three daemons

### 6.1 Thermal protection is entirely in-kernel

`mtk_ts_cpu.c` registers the CPU zone with compiled-in defaults and no help from
userspace: trips `117000, 100000, 85000, 75000, 65000` u°C (`:106`), `num_trip
= 5` (`:118`), and the cooling-device names `mtktscpu-sysrst`, `cpu02`,
`cpu15`, `cpu22`, `cpu28` (`:127-132`). Binding is automatic:
`thermal_core.c:293-314` (`bind_tz`) calls `tz->ops->bind` for every registered
cooling device, and MediaTek's `.bind` op (`mtk_ts_cpu.c:415-463`) maps a
cooling device name onto a trip index. So on the reference phone, without any
userspace:

| trip | temperature | cooler | effect |
|---|---|---|---|
| 0 | 117 °C | `mtktscpu-sysrst` | `mtk_cooler_sysrst.c:44-61` writes to address 0 to trigger a data abort, i.e. an immediate reset (the arm64 branch at `:57`) |
| 1..4 | 100/85/75/65 °C | `cpu02`/`cpu15`/`cpu22`/`cpu28` | CPU frequency caps via `mtk_cooler_dtm.c` |

`mtk_cooler_kshutdown.c:53-60` (`mtk-cl-kshutdownNN` -> `machine_power_off()`)
and `mtk_cooler_shutdown.c:261-303` (`mtk-cl-shutdownNN` -> SIGIO to
`clsd_pid`) exist as well, but no zone's default bind list names either of
them: the only default bindings in the whole tree are `mtkts*-sysrst`, `cpuNN`,
`mtktswmt-paN`; no zone names `mtk-cl-mutt*`, `mtk-cl-noIMS`, `mtk-cl-mdoff`
or `mtk-cl-wmt` at all. Those coolers are only ever driven through their
`/proc/driver/thermal/...` and `/proc/mtkthermal/...` (de)register/set
interfaces, i.e. by a policy engine.

### 6.2 The modem-side throttle the kernel does by itself

`mtk_cooler_mutt.c:472-490` pushes the uplink-throttling bitmask to the modem
directly over CCCI (`exec_ccci_kern_func_by_md_id(MD_SYS1, ID_THROTTLING_CFG,
...), 4 bytes`). No userspace process is involved. Only two actions need
userspace: powering the modem off / forcing "no IMS" (`mtk_cl_mutt_set_onIMS`,
:345-388, driven by the `mtk-cl-mdoff`/`mtk-cl-noIMS` coolers, forwarding
`si_errno=3` to `bin/thermal`, which would then send `MDTM_TOG,1` to the
modem), and the `clmutt_tmd_pid` notification to `bin/thermald`. Both are
behind coolers nothing binds (6.1), and both mutt pid files are compiled out on
this kernel anyway (section 2).

### 6.3 Consequence

* `thermal_manager` cannot run: it needs a library and a config tree that are
  not in the image. The kernel therefore runs with its compiled-in trips and
  bindings - the defaults that a failing policy engine leaves behind.
* `thermald` and `thermal` register pids in proc files that only produce a
  signal for coolers that nothing binds, and `thermald`'s broadcast has no
  receiver. Their entire observable effect on the kernel is one `write()` of
  their own pid per existing pid node.
* Writing a pid is not a limit, a threshold or a trip point. Removing the two
  daemons cannot raise a limit or widen a threshold: the only bytes they ever
  send to the kernel are decimal renderings of their own pid, and the kernel
  state they influence (`cl_dev_mdoff_state`, `sd_happened`) does not change
  when the signal is not delivered - the framework simply retries.

## 7. Deliberate differences

1. **None of the three stock programs is replaced or run.** The replacement is
   "no daemon" (`nop.c` exists only for the differential test and is not
   installed by `Android.mk`; `component.mk` installs only an empty phony
   package so the device can list the component). The stock daemons' only kernel writes are their
   own pid into `/proc/driver/thermal/*_pid`; deleting them removes those
   registrations and the SIGIO handlers. Reason: the handlers sit behind
   coolers no thermal zone binds, the framework broadcast has no receiver, and
   writing a pid changes no thermal limit. Device trees drop the three service
   definitions and the three binary entries.
2. **No userspace thermal policy, modem power-off/IMS toggle, or Wi-Fi/CCCI TX
   throttling is reimplemented.** Reason: the policy needs `libmtcloader.so`
   and `.tp` files that do not exist in this image; the other two need the
   vendor `rild-oem` protocol, a modem that answers `THERMAL,...` commands and
   MediaTek's patched `libnetutils` semantics for device-node arguments. None
   of that can be verified without the phone, and guessing a throttle could
   leave the modem or CPU unprotected. The stock binaries cannot do these on
   this image either (sections 5, 6).
3. **No framework broadcasts are sent.** `android.intent.action.THERMAL_WARNING`
   and `..._THERMAL_DIAG` have no receiver in the image (section 3.5).

No safety, identity or emergency-call behaviour is added, changed or bypassed;
the component removes userspace daemons and leaves the kernel's built-in
thermal protection untouched.

## 8. Differential test

`tests/run.sh <outdir>` builds everything, then:

* checks the emulator's answers against the kernel ABI with
  `tests/answers.c`: missing proc path -> `ENOENT`, read-only `mdm_mdinfoex_thre`
  refuses `O_RDWR` with `EACCES`, readable content matches, writable pid file
  accepts a write returning the byte count, `access()` answers match, an
  unmodelled ioctl is `-ENOTTY`, and `poll()` returns `DEFAULT_POLLMASK`;
* compiles the configuration path (`-DMTKOSS_CONFIG_DIR=...`) to a test
  directory, installs `devices/${MTKOSS_DEVICE}/thermal/*.conf` there and
  checks that `mtkoss_config_load("thermal")` returns the reference values;
  a second, empty directory exercises the platform defaults (`CONFIG.md`),
  confirms they reproduce the reference fixture and answers, and a temporary
  override file confirms that `thermal.conf` keys take effect;
* extracts the CCCI port table from the file named by
  `MTKOSS_thermal_CCCI_PORTS` (or `$MTKOSS_SYSROOT/system/bin/thermal`) with
  `tools/thermal-extract.py` and checks the generated table's shape (five
  records, seven slots, `/dev/` paths);
* renders virtual device trees from the platform header and the configured
  values: `board` (the nodes the reference kernel creates), `all_pid` (a wider
  board that also creates the mutt and 3G/amddulthro pid files) and
  `noconfig` (the reference board from platform defaults alone);
* runs the stock blobs and `nop.c` over each tree with the emulator recording
  every kernel-boundary call, and checks:
  * the replacement writes nothing to the kernel and touches no fixture node;
  * every stock kernel write goes to a pid registration file from the fixture;
  * every value written is a decimal equal to the process's own pid logged at
    start-up;
  * the stock binaries' writes do not get `EACCES` from nodes the kernel marks
    writable for them;
  * `thermal_manager` exits 255 after failing to load `libmtcloader.so`, and
    writes nothing before giving up.

What it cannot do, and therefore does not claim: deliver `SIGIO` with an
arbitrary `si_errno`/`si_code` (userspace cannot fabricate `siginfo_t` for
`kill()`/`sigqueue()`), provide a binder `activity` service, or provide a real
modem behind `rild-oem`. The signal handlers and modem loops are covered by
reading (sections 3.4 and 4.4), not by comparison.

## 9. Unknowns

* The exact `sendBroadcastMessage()` binder transaction layout (0x0f68). Not
  needed: nothing in the image receives the action (3.5).
* The three `sscanf` variants in `bin/thermal`'s receive path (0x1670) - which
  one is used for which modem firmware. **Guess**: selected by
  `get_ccci_version()` or by the number of fields present.
* The unit of the value in `clwmt_pid`'s `si_code` (`wmt_send_signal`'s
  `level`). The daemon clamps it to >= 1000 (0x1ae0) and passes it as both rx
  and tx to `ifc_set_throttle`, so it is presumably Kbps; not proven.
* What `ifc_set_txq_state()` does with a `/dev/ccci_*` path in the stock
  `libnetutils.so` (ioctl number and structure unknown; would be settled by
  disassembling `libnetutils.so`).
* Whether the stock Android 6 image shipped `libmtcloader.so` and `/etc/.tp`.
* Whether `bin/thermal` ever ran successfully on the hardware: it needs the
  `/sys/kernel/ccci` sysfs, absent from the running 3.18 kernel, and the
  `/proc/amddulthro` and `tm_3Gpid` nodes, also absent. It tolerates all three.
