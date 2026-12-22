# CCCI component specification

This file merges the specifications of the six modem-control replacements in
`components/ccci/`:

- `muxreport`: one-shot CCCI start/stop/reset ioctl client
- `md_ctrl`: the vold encryption gate in front of muxreport
- `libccci_util`: the CCCI/CCD helper library
- `ccci_mdinit`: modem monitor, status and start-time supervisor
- `gsm0710muxd`: GSM 07.10 multiplexer
- `ccci_fsd`: modem file-system proxy, including its wire protocol

Every claim cites the stock binary address, the kernel file and line, or a
differential test.  Kernel ABI, sysfs and framework names shared by the MT6735
family are in `platform/mt6735-k3.18/ccci*.h`; per-phone values are read from
`/vendor/etc/mtkoss/ccci.conf` as documented in `CONFIG.md`, with the reference
phone's overrides in `devices/ctyon-ct07/ccci/ccci.conf`.  The stock port-name
table is generated at build time by `tools/ccci-port-table.py` from the file
named by `MTKOSS_ccci_MUXREPORT` in `BoardConfig.mk`.

## Deliberate differences

Each difference below is intentional and listed with its reason.  Everything
else in the differential contract is matched.

- `ccci_fsd` refuses any symbolic link below a partition root with `-18`;
  the stock daemon follows links outside the partition (safety).
- `ccci_fsd` never opens `/dev/otp` and refuses OTP/eFuse operations with the
  codes the stock daemon returns when `/dev/otp` is absent (safety: no eFuse
  changes).
- `ccci_fsd` refuses `Restore` (`0x1021`); it needs libnvram's undocumented
  binary region format (data integrity).
- `ccci_fsd` implements `Move` with flag 1 as `rename()`; the stock daemon
  copies through a temporary file with the same modem-visible result and
  without a data-loss window (data integrity).
- `ccci_fsd` implements the ECCCI transport only, not the dual_ccci `mmap`
  path; this kernel has only the ECCCI transport (port_char.c:563-919).
- `ccci_fsd` writes wake locks directly to `/sys/power/wake_lock` and
  `/sys/power/wake_unlock` instead of through libhardware_legacy.
- `ccci_mdinit` skips libmtk_drvb's signed-binary/devinfo anti-tamper check;
  the replacement is not signed and the check is not part of modem setup.
- `ccci_mdinit` pauses 100 ms between failed monitor reads and exits after 50
  failures; the stock daemon retries a broken read forever in a busy loop
  (safety: no core-burning loop, init sees the failure).
- `ccci_mdinit` sends the real AP time in the time-sync ioctls; the stock
  daemon calls `gettimeofday` with swapped arguments and sends an uninitialised
  stack word (data integrity).
- `ccci_mdinit` does not push `CCCI_IOC_SET_MD_SBP_CFG`; the SBP record
  interpretation is unknown and a wrong value would sign the modem incorrectly
  (data integrity; the kernel supplies the configured default).
- `ccci_mdinit` does not reproduce the undocumented 2 s `check_to_restart_md`
  timer callback or the mdlog config-file write; the immediate handlers and
  recovery chains are implemented and compared.
- `gsm0710muxd` uses one `select()` loop instead of per-role threads and
  buffers frames for a slow pty reader rather than dropping them; the pty
  master is non-blocking with a per-channel pending buffer (data integrity).
- `gsm0710muxd` does not implement the unused `-m advanced` framing path,
  watchdog/ping timers, SIGALRM force-assert reporting, the MD2 second mux
  instance, or the dead `/dev/socket/qemud` path; the device rc uses
  `-m basic` and no timers.
- `libccci_util` `__xlog_buf_printf` writes through liblog instead of the
  stock private pmsg backend, and does not implement the per-tag xlog level
  table, `xlogf_set_level`/`xlogf_tag_set_level`, or the compiled-in
  `__android_log_*` copy; no shipped consumer binds those symbols.
- `md_ctrl` adapts the seven-argument logwrap call to Android 11's
  `logwrap_fork_execvp()`; the arguments and observable behaviour are the
  same.
- The test harness compares the distinct control-channel frames in
  `gsm0710muxd` rather than repeated MSC flow-control updates, because the
  repetition depends on pty drain timing and the replacement deliberately
  buffers more than the stock daemon (see gsm0710muxd section 10).  It also
  ignores the stock daemon's two force-assert report property writes when its
  DISC teardown races its per-channel reader thread.



# Part I: muxreport



# muxreport — specification recovered from `bin/muxreport`

Blob: `$MTKOSS_SYSROOT/system/bin/muxreport`, 26700 bytes, ELF32 ARM, Thumb-2,
PIE, stripped, `lang c++` (it carries an unreachable copy of libc++abi/libunwind).
Compiled with `GCC: (GNU) 4.9.x-google` per `.comment`.

All addresses below are virtual addresses of that file. `FUN_x` names come from
`.ARM.exidx`; `+0xNN` is an offset inside the named function.

## 1. What it is

A one-shot command-line tool that drives the MediaTek CCCI modem state machine by
`ioctl()` on the CCCI "ioctl" character device. It is not a daemon and has no
networking, no RIL traffic, no AT traffic: it takes a *case number*, maps it to a
CCCI ioctl request, and performs exactly one ioctl.

Entry point: `main` = `FUN_000008a8` (`.ARM.exidx` start `0x8a8`, ends `0xaf0`).

Reachable code is only: `main`, `FUN_00000c6c` (md1 flag), `FUN_00000cbc` (md2 flag),
`FUN_00000d0c` (md5 flag), `FUN_00000d5c` (ioctl wrapper) plus the out-of-line
blocks of those. Everything from `0x1030` to `0x27e0` is unreachable: 34 of the 39
`.ARM.exidx` functions are never called from `main` directly or transitively, and
the `.rodata` in that range is `external/libcxxabi/src/Unwind/...` text
(`0x2be6..0x3226`), i.e. statically linked libc++abi. Evidence: call-graph closure
from `0x8a8` = {0x8a8, 0xc6c, 0xcbc, 0xd0c, 0xd5c}.

## 2. Command line

```
muxreport [case]
```

`main` (`0x8aa`: `cmp r0,#1`; `0x8be`: `ble`):

```c
if (argc > 1)  ccci_case = atoi(argv[1]);
else {
    char buf[92];
    memset(buf, 0, sizeof buf);                       /* 0x8c8: movs r2,#0x5c */
    property_get("ril.mux.report.case", buf, "");     /* 0x8d6; default at 0x25da = "" */
    ccci_case = atoi(buf);
}
```

The property name is at `0x2a5e`, the empty-string default at `0x25da` (a lone NUL
byte between `"ro.crypto.state"` and `"vold.decrypt"` in the same string pool).

It then logs and prints, unconditionally (`0x8ee..0x8fc`):

```c
__android_log_print(3, "RIL_Mux", "Invoke mux app mechanism with case=%d\n", ccci_case);
printf("Invoke mux app mechanism with case=%d\n", ccci_case);
```

* tag `"RIL_Mux"` = `0x297c`, format `0x2a72`.
* `__android_log_print` first argument is the *priority*, `3` = `ANDROID_LOG_DEBUG`
  (`0x8f2`). Every log line in this binary uses priority 3; md_ctrl, by contrast,
  uses `__android_log_buf_print(LOG_ID_SYSTEM, prio, ...)` (see md_ctrl.SPEC.md).

Then the three MD-enable flags (`0x900..0x91c`):

```c
md1 = FUN_00000c6c(); md2 = FUN_00000cbc(); md5 = FUN_00000d0c();
__android_log_print(3, "RIL_Mux", "MD info: MD1:%d MD2:%d MD5:%d\n", md1, md2, md5);
```

and the flags are recomputed once more at `0x924..0x934`; if all three are 0:

```c
__android_log_print(3, "RIL_Mux",
    "Invoke mux app mechanism not supported due for WIFI only projects");  /* 0x2ab8 */
return 0;
```

(`0x936..0x93e`: no `printf`, no output on stdout.)

### 2.1 MD-enable flags — `FUN_00000c6c` / `FUN_00000cbc` / `FUN_00000d0c`

Each is 84 bytes of identical shape (`0xc6c`, `0xcbc`, `0xd0c`):

```c
static int mdN_enable(void) {
    char buf[92];
    memset(buf, 0, sizeof buf);                  /* 0xc74: movs r2,#0x5c */
    property_get("ro.mtk_enable_mdN", buf, "0"); /* default ptr 0x2953 = "0" */
    return atoi(buf) == 1;                       /* 0xc9a..0xca0 */
}
```

Properties: `ro.mtk_enable_md1` `0x2941`, `ro.mtk_enable_md2` `0x2955`,
`ro.mtk_enable_md5` `0x2967`; each is 17 bytes and they are adjacent, so the single
shared default pointer `0x2953` (the byte `'0'` after the first string's NUL) is
used by all three (`0xc88`/`0xcd8`/`0xd28` all load literal `0x1cc3`/`0x1c73`/
`0x1c23`, and each resolves to `0x2953`).

The `==1` test is the compiler idiom `subs r1,r0,#1; rsbs r0,r1,#0; adcs r0,r1`
(`0xc9a..0xca0`), which yields `(atoi(buf)-1 == 0)`. So **any value other than the
integer 1 disables that modem**, including `2`, `-1` and the empty string.

The device tree sets `ro.mtk_enable_md1=1` (`device-ct07/device.mk:203`); md2 and
md5 are not set, so on this device md1 is the only enabled modem.

## 3. Case dispatch

`0x940`: `subs r0,r4,#1; cmp r0,#0x11; bhi default` — i.e. cases 0 and >18 go to
the default arm; cases 1..18 index a byte table at `0x94c` (`tbb [pc,r0]` at
`0x948`). Decoded table:

| case | target | action |
|------|--------|--------|
| 1 | `0x95e` | `md_ioctl(CCCI_IOC_FORCE_MD_ASSERT, 1)` |
| 2 | `0x966` | `md_ioctl(CCCI_IOC_MD_RESET, 2)` |
| 3 | `0x96e` | `puts("Stop modem")`, `md_ioctl(CCCI_IOC_SEND_STOP_MD_REQUEST, 3)` |
| 4 | `0x97c` | `puts("Start modem")`, `md_ioctl(CCCI_IOC_SEND_START_MD_REQUEST, 4)` |
| 5 | `0x98c` | if `md2 \|\| md5` → `md_ioctl(CCCI_IOC_FORCE_MD_ASSERT, 5)`; else log+printf "Not support mux app mechanism with case=%d\n" with 5 |
| 6 | `0x9be` | `property_set("ril.mux.report.case", "6")`, then `md_ioctl(CCCI_IOC_MD_RESET, 6)` |
| 7 | `0x96e` | *same block as 3*: `puts("Stop modem")` again, then `md_ioctl(..., 7)` |
| 8 | `0x97c` | *same block as 4*: `puts("Start modem")` again, then `md_ioctl(..., 8)` |
| 9..13 | `0x9d6` | log "Switch modem, case=%d"; `md_ioctl(CCCI_IOC_RELOAD_MD_TYPE, case)`; on success `property_set("ril.mux.report.case","2")` then `md_ioctl(CCCI_IOC_MD_RESET, 2)`, log "Switch modem success"/"Switch modem fail" |
| 14..18 | `0xa2c` | log "Reload modem image, case=%d"; `md_ioctl(CCCI_IOC_RELOAD_MD_TYPE, case)`, log "Reload modem success"/"Reload modem fail" |
| 0, >=19 | `0xa5c` | if `argc > 1` `printf("Invalid muxreport with case=%d", case)`; log the same string |

Notes on exact call sites:

* case 3: `movw r0,#0x430a; mov r1,r4` (`0x976..0x98a`) — the *case number* is passed
  as the second argument, not a fixed 3/7. Case 7 reuses the same code at `0x96e`,
  so `"Stop modem"` is printed for both 3 and 7 (and `"Start modem"` for both 4
  and 8).
* case 6: `property_set` at `0x9c6` with value pointer `0x2b3d` = `"6"`; the
  ioctl request is `0x4300` (`0x9ca`) and the index `6` (`0x9ce`).
* case 9..13 success path sets `ril.mux.report.case` to `"2"` (`0xa00`, value ptr
  `0x2b56` = `"2"`) and then resets the modem with request `0x4300`, index `2`
  (`0xa06`).
* the default arm prints only when `argc > 1` (`0xa5c: cmp r8,#1; ble 0xa6c`), i.e.
  a property-driven invalid case is logged but not printed.
* `md_ioctl()`'s return value is ignored for cases 1..8 and 14..18; only cases
  9..13 branch on it.

### 3.1 Log/print strings (exact bytes, `\n` shown explicitly)

```
0x2afa "Stop modem"                                             (puts, adds \n)
0x2b05 "Start modem"
0x2b11 "Not support mux app mechanism with case=%d\n"
0x2b3f "Switch modem, case=%d\n"
0x2b58 "Switch modem success\n"
0x2b6e "Switch modem fail\n"
0x2b81 "Reload modem fail\n"
0x2b94 "Reload modem image, case=%d\n"
0x2bb1 "Reload modem success\n"
0x2bc7 "Invalid muxreport with case=%d"                          (no \n)
```

## 4. The ioctl wrapper — `FUN_00000d5c(unsigned request, int index)`

`.ARM.exidx` does not start a function at `0xd5c` (the entry at `0xd3c` runs over
it); `0xd5c` is nonetheless the only entry: it is reached from `main` at
`0x9d0/0x9ee/0xa06/0xa46`.

Pseudo-code, with the exact control flow:

```c
static int md_ioctl(unsigned int request, int index)
{
    char path[32];
    int id = -1;                            /* 0xd6a/0xd76: stack slot sp+8 */
    memset(path, 0, sizeof path);           /* 0xd84 */

    if ((unsigned)(index - 1) > 17)         /* 0xd88/0xd8c */
        goto not_supported;

    bit = 1u << (index - 1);                /* 0xd92/0xd94 */
    if (bit & 0x3ff0f) {                    /* 0xd90 constant 0x3ff0f */
        /* indices 1..4 and 9..18 */
        if (md1_enable()) {
            switch (md_type()) {            /* 0xdaa -> FUN_00000c30 */
            case 1: dev = "/dev/ccci_uem_tx";  break;  /* 0xfa4, +0xe8 */
            case 2: dev = "/dev/ccci_ioctl0";  break;  /* 0xdc2, +0x108 */
            case 3: dev = "/dev/ccci_ioctl0";  break;  /* 0xfac, +0x128 */
            case 4: dev = NULL;                break;  /* 0xdcc */
            case 5: dev = "/dev/ccci_ioctl0";  break;  /* 0xfac, +0x128 */
            default: dev = NULL;
            }
            log = "MD1 IOCTL [%s, %d, %d]";
        } else if (md5_enable()) {          /* 0xdec */
            dev = (md_type() == 5) ? "/dev/emd_ctl1" : "/dev/eemcs_muxrp";
            log = "MD5 IOCTL [%s, %d, %d]";
        } else {
            log_invalid_md(request, index); /* 0xe46 */
            return -1;
        }
    } else if (bit & 0xf0) {                /* 0xd9a, indices 5..8 */
        if (md2_enable()) {                 /* 0xe5e */
            dev = "/dev/ccci2_ioctl0";      /* 0xe66, +0x148 */
            log = "MD2 IOCTL [%s, %d, %d]";
        } else if (md5_enable()) {          /* 0xe40 */
            dev = (md_type() == 5) ? "/dev/emd_ctl1" : "/dev/eemcs_muxrp";
            log = "MD5 IOCTL [%s, %d, %d]";
        } else {
            log_invalid_md(request, index);
            return -1;
        }
    } else {
not_supported:
        __android_log_print(3, "RIL_Mux",
            "Not supported request and index [%d, %d]", request, index); /* 0xef2 */
        dev = ...;                          /* no assignment: falls into open() */
    }
    if (dev && !strcmp(dev, "/dev/null"))   /* 0xfb4 */
        dev = NULL;
    snprintf(path, sizeof path, "%s", dev); /* 0xdce, format 0x2979 = "%s" */
    __android_log_print(3, "RIL_Mux", log, path, request, index);        /* 0xde8 */
    fd = open(path, O_RDWR | O_NONBLOCK);   /* 0xf04, flags 0x802 */
    if (fd < 0) {
        __android_log_print(3, "RIL_Mux", "id=%d with index=%d", fd, index); /* 0xf12 */
        __android_log_assert(NULL, "RIL_Mux", "ASSERT!!!!");              /* 0xf30 */
    }
    switch (index) {                        /* 0xf34..0xf6e */
    case  9: case 14: id = 3; break;
    case 10: case 15: id = 4; break;
    case 11: case 16: id = 5; break;
    case 12: case 17: id = 6; break;
    case 13: case 18: id = 7; break;
    }
    ret = ioctl(fd, request, &id);          /* 0xf76 */
    __android_log_print(3, "RIL_Mux", "ret_val=%d with index=%d", ret, index); /* 0xf82 */
    close(fd);                              /* 0xf90 */
    return ret;
}
```

Facts that matter and are easy to get wrong:

* **There is no retry loop anywhere.** The function is straight-line: one `open`,
  one `ioctl`, one `close`. There is no loop around
  `CCCI_IOC_SEND_START_MD_REQUEST` (case 4/8), no sleep, no second attempt. The
  backward branches in the listing at `0xf9e..0xfb2` are the `open` failure tail,
  not a loop.
* The mask `0x3ff0f` is a 32-bit literal at `0xd90` (`.text` literal pool, word at
  `0xfcc` = `0x0003ff0f`). Bits 0..3 and 8..17 are set, bits 4..7 are clear; the
  second test `tst r1,#0xf0` (`0xd9a`) is how indices 5..8 are separated.
* The `open()` failure path is fatal: `__android_log_assert(cond = NULL, ...)`
  always aborts (`0xf2a: movs r0,#0` before the call). Exit status is that of
  `SIGABRT`.
* The third argument of every `ioctl()` is a pointer to the `id` variable
  (`add r2, sp, #8`), even for the `_IO()` requests that ignore it, and `id`
  starts at `-1`. For indices 9..18 it carries 3..7, which is the value
  `CCCI_IOC_RELOAD_MD_TYPE` reads with `copy_from_user` (see §5).
* Device selection depends on `md_type()` **and** on which property flag is set;
  the same index therefore opens a different node on md1/md2/md5-only devices.
* A "NULL" selection is not skipped: `snprintf(path, 32, "%s", NULL)` is called
  and produces the literal text `(null)` (bionic vfprintf), which is then handed
  to `open()`, which fails, which aborts. Same for the not-supported arm, where
  `path` is still all-zero and `open("")` is attempted.

### 4.1 `FUN_00000c30` — modem type from sysfs

```c
static int md_type(void)              /* 0xc30, tail at 0xc54 */
{
    int fd = open("/sys/kernel/ccci/version", O_RDONLY);   /* 0xc34/0xc38 */
    char b[4];
    int n;
    if (fd < 0) return 1;             /* 0xc5c */
    n = read(fd, b, 2);               /* 0xc42/0xc44 */
    close(fd);
    if (n <= 0) return 0;             /* 0xc60 */
    return b[0] - '0';                /* 0xc54/0xc58 */
}
```

`read()` is asked for 2 bytes but only `b[0]` is used; the buffer is uninitialised
otherwise. Path string at `0x2928`.

The running kernel's `ccci_version_show()` returns `snprintf(buf,16,"%d\n",
ccci_port_ver)` with `ccci_port_ver = 3` and no caller of
`update_ccci_port_ver()` (`drivers/misc/mediatek/ccci_util/ccci_util_lib_sys.c:151`),
so on this device `md_type() == 3` and the md1 path always uses
`"/dev/ccci_ioctl0"` (`+0x128` slot).

## 5. ioctl numbers

`drivers/misc/mediatek/include/mt-plat/mt_ccci_common.h`, `CCCI_IOC_MAGIC 'C'`
(line 328). The requests the binary uses, all `_IO()` (direction/size bits zero, so
the encoded value is `0x4300 | nr`):

| constant | header line | value | used for |
|---|---|---|---|
| `CCCI_IOC_MD_RESET` | 329 | `0x4300` | cases 2, 6, and the reset half of 9..13 |
| `CCCI_IOC_FORCE_MD_ASSERT` | 333 | `0x4304` | cases 1, 5 |
| `CCCI_IOC_SEND_STOP_MD_REQUEST` | 339 | `0x430a` | cases 3, 7 |
| `CCCI_IOC_SEND_START_MD_REQUEST` | 340 | `0x430b` | cases 4, 8 |
| `CCCI_IOC_RELOAD_MD_TYPE` | 354 | `0x4319` | cases 9..18 |

Argument handling in the kernel (`drivers/misc/mediatek/eccci/port_char.c`):

* `CCCI_IOC_MD_RESET` — ignores `arg`, calls `md->ops->reset(md)` (line 569).
* `CCCI_IOC_FORCE_MD_ASSERT` — ignores `arg`, calls `md->ops->force_assert(md, ...)`
  (line 586).
* `CCCI_IOC_SEND_STOP_MD_REQUEST` — ignores `arg`; `reset` then `stop`
  (line 610).
* `CCCI_IOC_SEND_START_MD_REQUEST` — ignores `arg`; sends
  `CCCI_MD_MSG_START_MD_REQUEST` to the monitor channel (line 626).
* `CCCI_IOC_RELOAD_MD_TYPE` — `copy_from_user(&state, arg, 4)` (line 711), so the
  `int id` from userspace is an in-argument; 3..7 are `modem_wg`, `modem_tg`,
  `modem_lwg`, `modem_ltg`, `modem_sglte` of the `MD_LOAD_TYPE` enum
  (`mt_ccci_common.h:38..53`).

`/dev/ccci_ioctl0`/`ccci2_ioctl0` are the CCCI_DUMMY_CH character ports
(`drivers/misc/mediatek/eccci/port_cfg.c:30`, minor 12, `char_port_ops`).
`/dev/ccci_uem_tx`, `/dev/eemcs_muxrp`, `/dev/emd_ctl1`, `/dev/ccci3_*` do **not**
exist in this kernel: `ccci_uem_tx` appears only in the old `dual_ccci`
`ccci_mk_node.c:43`, which is not the driver in use.

## 6. The port-name table in `.data`

The 62 `/dev/...`, `ccmni*` strings are *not* in `libccci_util.so`; they are in
muxreport's `.data`, as a table of 38 rows of 228 bytes (`0xE4`), which exactly
fills `.data` (`38 * 0xE4 = 0x21D8` = `.data` size, `paddr 0x4000`/`vaddr 0x5000`):

```
struct port_row { int id; char name[7][32]; }   /* 228 bytes */
```

Row 0 starts at `0x5000`, row 1 at `0x50e4`, ... row 37 at `0x70f4`. `id` is
0,1,2,...,37 in order. The seven name slots are mostly `{MD1, MD1, MD1, MD2, MD3,
EEMCS, EMD}` variants; the exact meaning of the columns is **unknown** (guess:
per-MD-instance device names, because column 3/4 are `ccci2_*`/`ccci3_*` and
columns 5/6 are `eemcs_*`/`emd_*`). What would settle it: the vendor
`muxreport.c`/`ccci_port_name.c` source, or a blob that indexes the same table with
a computed row. The same table (identical bytes) is present in `bin/ccci_fsd`,
`bin/ccci_mdinit` and `bin/gsm0710muxd`, i.e. it is statically linked into each
binary, not exported by a library.

muxreport itself uses exactly six cells of row 1 (`id`=1, base `0x50e4`), addressed
as `base + const`:

| offset | address | content | used when |
|---|---|---|---|
| `+0x0e8` | `0x50e8` | `/dev/ccci_uem_tx` | md1 enabled, md_type 1 |
| `+0x108` | `0x5108` | `/dev/ccci_ioctl0` | md1 enabled, md_type 2 |
| `+0x128` | `0x5128` | `/dev/ccci_ioctl0` | md1 enabled, md_type 3 or 5 |
| `+0x148` | `0x5148` | `/dev/ccci2_ioctl0` | md2 enabled |
| `+0x188` | `0x5188` | `/dev/eemcs_muxrp` | md5 enabled, md_type != 5 |
| `+0x1a8` | `0x51a8` | `/dev/emd_ctl1` | md5 enabled, md_type == 5 |

The two `"/dev/null"` tests (`0xfb8`, `0xe16`, `0xec8`) compare against `0x299b`.
Rows whose cell is `/dev/null` are the "this modem variant does not have this port"
marker; for row 1 that is column 4 only.

## 7. Files, properties, threads, exit codes

Files opened:

* `/sys/kernel/ccci/version` — `O_RDONLY`, read 2 bytes, closed. Once per
  `md_ioctl()` call that reaches the md1 or md5 arm (not for the md2 arm).
* one CCCI device node per `md_ioctl()` — `O_RDWR|O_NONBLOCK` on
  `/dev/ccci_ioctl0` for the md1 case on this device.

Properties read: `ril.mux.report.case` (only when `argc <= 1`),
`ro.mtk_enable_md1`, `ro.mtk_enable_md2`, `ro.mtk_enable_md5`.
Properties written: `ril.mux.report.case` = `"6"` (case 6) or `"2"` (successful
case 9..13). No other side effects; no files written.

Threads: none. No signal handlers, no timers.

Exit codes: `main` returns 0 on every path (`0xa7e: movs r0,#0`). The only nonzero
termination is `SIGABRT` from `__android_log_assert` when the device node cannot be
opened (cases whose selected node is `(null)`, `""`, or a node that is absent).
No explicit `exit()` call exists.

## 8. How it is used on this device

* `rootdir/init.modem.rc:37` defines `service muxreport-daemon /system/bin/muxreport`
  with **no arguments**, `disabled`, `oneshot`; `init.modem.rc:88` starts it on
  `property:ril.muxreport=1`.
* `device-ct07/ril/libril/ril.cpp:735..743` sets `ril.mux.report.case=2` and
  `ctl.start=muxreport-daemon` for socket 2 when `ril.muxreport` is unset;
  `rootdir/init.ct07.rc:83` sets `ril.muxreport 0` at boot, which disables that
  block.
* `md_ctrl` (SPEC.md, md_ctrl) execs `/system/bin/muxreport` with `3`/`7`
  (stop) and `4`/`8` (start). Because `ro.mtk_enable_md2` and `ro.mtk_enable_md5`
  are unset on this device, cases 7 and 8 fall into the index-5..8 arm, find
  neither md2 nor md5 enabled, and return -1 after logging
  `"Invalid MD option! request: ..., index: 7/8"` **without touching a device
  node**. So half of what `md_ctrl` spawns is a no-op on a single-modem CT07.
* `ccci_mdinit` also logs `"set ril.mux.report.case 2"` (`bin/ccci_mdinit` at
  `0x2688`, `0x2698`), i.e. a third producer of the same trigger.

## 8.1 What the differential test pinned down

`tests/muxreport/` runs both binaries over 174 rows and compares exit status,
stdout and the harness journal (every open, read, ioctl with its argument word
before and after, every property read/write, every log call). Four details of the
first reading were wrong and were corrected by it:

1. `"Stop modem"` / `"Start modem"` are printed for cases 7 and 8 as well, not
   only 3 and 4 (§3, `0x96e`/`0x97c`).
2. `main` reads the three MD-enable properties **twice**: once for the
   `"MD info:"` log line (`0x900..0x91c`) and again, short-circuit, for the
   "no MD enabled" test (`0x924..0x934`). A replacement that caches the values
   produces a different number of `property_get` calls.
3. The `md_ioctl()` "not supported request and index" arm (`0xef2`) is
   unreachable from `main`: every call site passes 1..18, and the arm is only
   taken when `index-1 > 17`. It is implemented anyway because it is part of the
   function's contract.
4. `snprintf(path, 32, "%s", NULL)` really does produce the string `(null)`
   (bionic `vfprintf`), which is then passed to `open()` and to the
   `"MDx IOCTL [%s, ...]"` log line; the abort path that follows is identical in
   both binaries.

## 9. Unknowns

* The meaning of the 7 columns of the port table (see §6).
* Whether `CCCI_IOC_MD_RESET` with `id=-1` is meaningful to the kernel: the kernel
  ignores `arg` for that request, so it is not.
* The vendor source's intent for `md_type()==1 → /dev/ccci_uem_tx`; on a
  2G-only modem image the tool would open a node this kernel does not create and
  abort. Untested on hardware; only observable in the differential test through
  the faked sysfs file.



# Part II: md_ctrl



# md_ctrl — specification recovered from `bin/md_ctrl`

Blob: `$MTKOSS_SYSROOT/system/bin/md_ctrl`, 17920 bytes, ELF32 ARM, Thumb-2,
PIE, stripped, `lang c++`. Needs `liblogwrap.so`, `liblog.so`, `libcutils.so`,
`libc.so` (`DT_NEEDED` order: `libc++.so`, `libdl.so`, `libc.so`, `liblogwrap.so`,
`liblog.so`, `libcutils.so`).

Addresses below are virtual addresses in that file.

The decode provided with the task was verified instruction by instruction against
the listing; it is correct. Two details it does not state are given here (§3, §4).

## 1. Shape

A three-way gate in front of `muxreport`:

```
md_ctrl 0   -> stop the modem  -> exec /system/bin/muxreport 3 ; muxreport 7
md_ctrl 1   -> start the modem -> exec /system/bin/muxreport 4 ; muxreport 8
```

but only when the device is *not* in a state where CCCI is still waiting for
vold (i.e. not during the encryption transition). It never touches a device node
itself: its whole interaction with the system is three `property_get`, up to two
`property_set` and at most two `android_fork_execvp_ext`.

Entry point `main` = `FUN_0000075c`. Reachable code: `main` (`0x75c..0x8ea`),
`FUN_00000a90` (stop, `0xa90..0xb2c`) and `FUN_00000b2c` (start, `0xb2c..0xbb0`).
Everything from `0xbb0` on is unreachable libc++abi/libunwind code, same pattern
as muxreport.

## 2. `main(int argc, char **argv)`

```c
if (argc != 2) {                                                   /* 0x75e */
    fprintf(stderr, "%s\n%s\n",
        "usage: md_ctrl 0,   stop modem",                          /* 0x258b */
        "       md_ctrl 1,   start modem");                         /* 0x25aa */
    exit(1);                                                        /* 0x78c */
}
if ((unsigned char)(argv[1][0] - '0') > 1) { same three lines; }    /* 0x792..0x79c */
```

Format string is at `0x2584` and is exactly `"%s\n%s\n"` (bytes
`25 73 0a 25 73 0a 00`) — two strings each followed by one newline, not
`"%s\n%s\n\n"`. `argv[1][0]` is loaded with `ldrb` (`0x794`), so the comparison is
on an unsigned byte; only the first character is looked at, `"1garbage"` is
accepted.

```c
char crypto[92], decrypt[92], enctype[92];                          /* sp+0x10, +0x6c, +0xc8 */
property_get("ro.crypto.state",        crypto,  "");                /* 0x25ca, default 0x25da */
property_get("vold.decrypt",           decrypt, "");
property_get("vold.encryption.type",   enctype, "");                /* 0x25e8 */
__android_log_buf_print(LOG_ID_SYSTEM /*3*/, ANDROID_LOG_INFO /*4*/, "md_ctrl" /*0x2488*/,
    "ro.crypto.state=%s, vold.decrypt=%s, vold.encryption.type=%s, start/stop=%c",
    crypto, decrypt, enctype, argv[1][0]);                          /* 0x7f0 */
```

Empty-string default is one shared NUL byte at `0x25da`; the three buffers are
`0x5c` (92) bytes apart, which is `PROP_VALUE_MAX` for this platform.

```c
if (!crypto[0]) {                                                   /* 0x7f4 */
    LOGI("this is first boot and will to encrypt. set vold.encryption.type to default");
    property_set("vold.encryption.type", "default");                /* 0x80e */
    LOGI("ccci is waiting. No need to start/stop modem");           /* 0x81a */
    return -1;                                                      /* 0x8b2 */
}
if (!strcmp(crypto, "encrypted")) {                                 /* 0x824 */
    if (!strcmp(decrypt, "trigger_restart_min_framework")) {        /* 0x830 */
        property_set("vold.encryption.type", "not_default");        /* 0x83e */
        property_get("vold.encryption.type", enctype, "");          /* 0x848 */
    } else if (strcmp(enctype, "not_default") &&
               !strcmp(decrypt, "trigger_restart_framework")) {     /* 0x84e..0x864 */
        property_set("vold.encryption.type", "default");            /* 0x86c */
    }
    if (!strcmp(enctype, "not_default")) {                          /* 0x876 */
        if (!strcmp(decrypt, "trigger_restart_min_framework")) {    /* 0x882 */
            LOGE("encryption.type is NOT default. ccci is waiting. No need to start/stop modem");
            return -1;                                              /* 0x894 */
        }
    } else if (!strcmp(enctype, "default")) {                       /* 0x89c */
        LOGE("encryption.type is default. ccci is waiting. No need to start/stop modem");
        return -1;                                                  /* 0x8ac */
    }
}
if (argv[1][0] == '0') FUN_00000a90();                              /* 0x8c2 */
if (argv[1][0] == '1') FUN_00000b2c();                              /* 0x8d0 */
return 0;                                                           /* 0x8d4 */
```

All `__android_log_buf_print` calls use `bufID = 3` (`LOG_ID_SYSTEM`) and tag
`"md_ctrl"`; priority is 4 (`INFO`) except the three "ccci is waiting" messages,
which use 6 (`ERROR`): the first-boot one at `0x816`, "NOT default" at `0x88e`,
"default" at `0x8a8` — each preceded by `movs r1,#6`. The two
`"Use/Just use muxreport ..."` messages in stop/start use 3 (`DEBUG`), the four
`"... failed due to logwrap error"` messages use 6 (`ERROR`).

### 2.1 Two corrections to the decode supplied with the task

* **The `not_default` / `trigger_restart_min_framework` test is inverted** with
  respect to the supplied decode. `0x87c` calls `strcmp(decrypt,
  "trigger_restart_min_framework")` and `0x886` is `cbnz` to `0x8b8` (continue to
  stop/start) when it is **not equal**; the error path `0x888` is taken when it
  **is** equal. So while vold is in
  `trigger_restart_min_framework` and `vold.encryption.type` is `not_default`
  (which the branch at `0x838` has just written itself), the tool refuses to
  start or stop the modem. That is the coherent reading: the
  `min_framework` phase is exactly when CCCI must wait.
* The first-boot "ccci is waiting" message is logged at priority 6 (`ERROR`),
  not 4, and the usage format is `"%s\n%s\n"`.

Both points were found by the differential test (`tests/md_ctrl/`), which
compares the interposed `__android_log_buf_print` calls byte for byte.

## 3. Stop / start: `FUN_00000a90` / `FUN_00000b2c`

Identical except for the strings and the case numbers:

```c
static void stop_md(void)                                         /* 0xa90 */
{
    char *argv[2];
    int status;
    __android_log_buf_print(3, 3 /*DEBUG*/, "md_ctrl",
                            "Use muxreport to stop modem\n");     /* 0xa98, prio 3 */
    argv[0] = "/system/bin/muxreport";                            /* 0x24ad */
    argv[1] = "3";                                                /* 0x24c3 */
    if (android_fork_execvp_ext(2, argv, &status, 0, 1, 0, 0))    /* 0xac6 */
        __android_log_buf_print(3, 6, "md_ctrl",
                                "stop md1 failed due to logwrap error");
    argv[1] = "7";                                                /* 0x24ea */
    if (android_fork_execvp_ext(2, argv, &status, 0, 1, 0, 0))    /* 0xaf0 */
        __android_log_buf_print(3, 6, "md_ctrl",
                                "stop md2 failed due to logwrap error");
}
```

`FUN_00000b2c` is the same with `"Just use muxreport to start modem\n"` (`0x2511`,
also priority 3), `argv[1] = "4"` (`0x2534`), `"8"` (`0x255c`), and the two
`"start md1/md2 failed due to logwrap error"` messages (`0x2536`, `0x255e`).

### 3.1 The `android_fork_execvp_ext` call

The stack layout at the call site (`0xaac..0xac6`) is

```
r0 = 2                    argc
r1 = &argv[0]             argv  (argv[0] at sp+0x14, argv[1] at sp+0x18)
r2 = &status              status (sp+0x10)
r3 = 0
[sp+0]   = 1
[sp+4]   = 0
[sp+8]   = 0
```

i.e. seven arguments: `(2, argv, &status, 0, 1, 0, 0)`. Only two entries of
`argv` are written; `argv[2]` is never stored, consistent with
`logwrap.h`'s statement that "argv does not need to be NULL-terminated". The
second call reuses the same frame and only rewrites `argv[1]`
(`0xae6: str r2,[sp,#0x18]`), so the first element is not reloaded.

Note on the prototype: the Android 18.1 tree named in the task
(`.../system/core/logwrapper/include/logwrap/logwrap.h`) declares
`logwrap_fork_execvp(int argc, const char* const* argv, int* status, bool
forward_signals, int log_target, bool abbreviated, const char* file_path)` —
seven parameters, the 4th being the signal-forwarding flag, but it does *not*
declare `android_fork_execvp_ext` (that symbol was renamed in Android 9/10). The
seven-parameter shape and the value positions above are what the ABI carries, so
the call is modelled as

```c
int android_fork_execvp_ext(int argc, char *argv[], int *status,
                            int forward_signals, int log_target,
                            int abbreviated, const char *file_path);
```

with `(2, argv, &status, 0, /*log_target*/ 1, 0, NULL)`. `log_target = 1` is
`LOG_ALOG` (log the child's output to the Android log) in that header. The exact
parameter *names* in Android 6's `liblogwrap` are not recoverable from the stripped
`liblogwrap.so`; only the count and the values are.

`main` ignores both return values and exits 0 even if both execs fail.

## 4. Exit codes

| path | exit status |
|---|---|
| `argc != 2` | 1 (`exit(1)`) |
| `argv[1][0]-'0' > 1` | 1 |
| `ro.crypto.state` empty | 255 (`return -1`) |
| `vold.encryption.type == not_default && vold.decrypt != trigger_restart_min_framework` | 255 |
| `vold.encryption.type == default` | 255 |
| otherwise | 0 (whatever `muxreport` did; the child status is not propagated) |

## 5. Files, properties, threads

* Files: none opened by `md_ctrl` itself. `android_fork_execvp_ext` with
  `LOG_ALOG` opens a pty pair and forks `/system/bin/muxreport`; the child's
  output is logged, not forwarded to the caller's stdout/stderr.
* Properties read: `ro.crypto.state`, `vold.decrypt`, `vold.encryption.type`.
* Properties set: `vold.encryption.type` (`"default"` or `"not_default"`).
* Threads: none. No signal handlers.
* `main` has a stack protector (`__stack_chk_guard` at `0x4f9c`, 0x12c-byte frame)
  but no other hardening-relevant behaviour.

## 6. Where it is used

`rootdir/init.mt6735.rc:742` / `:747`:

```
service stop_modem  /system/bin/md_ctrl 0     (class main, disabled, oneshot)
service start_modem /system/bin/md_ctrl 1     (class main, disabled, oneshot)
```

started from `on property:vold.decrypt=trigger_shutdown_framework` (stop) and the
`trigger_restart_framework` transition (start). This is the classic
direct-boot/encryption handshake: while `vold.encryption.type` is `default` or
vold is still deciding, the modem is left alone.

## 7. Unknowns

* The exact Android 6 `liblogwrap` prototype (names only; see §3.1).
* Whether `muxreport` was intended to be found at `/system/bin/muxreport` on a
  64-bit system image; the path is hardcoded.



# Part III: libccci_util



# libccci_util.so — specification recovered from `lib/libccci_util.so`

Blob: `$MTKOSS_SYSROOT/system/lib/libccci_util.so`, 22032 bytes, ELF32 ARM,
Thumb-2, shared object, stripped (all exported symbols are in `.dynsym` with
sizes), `lang c++`. `DT_NEEDED`: `libdl.so`, `libc.so`, `libc++.so`, `libm.so`
(note: **no** `liblog.so`, **no** `libcutils.so`).

## 0. Scope note

`libccci_util.so` contains **no** device-node name at all.
`grep -c ttyC0 lib/libccci_util.so` = 0; its whole `.rodata` device path set is
`/dev/pmsg0`, `/dev/socket/logdw`, `/proc/xlog/setfil` (the log back ends). The
port table is statically linked into each consumer instead (`bin/muxreport`
`.data` `0x5000..0x71d8`, and identical copies in `bin/ccci_fsd`,
`bin/ccci_mdinit`, `bin/gsm0710muxd`; see SPEC.md, muxreport section 6).

## 1. Exported symbols

`rz-bin -s` / `.dynsym`, with `st_size`:

| address | size | symbol | group |
|---|---|---|---|
| `0x135c` | 452 | `query_kcfg_setting` | kcfg |
| `0x1520` | 280 | `query_prj_cfg_setting` | project config |
| `0x1670` | 48 | `property_get` | property |
| `0x1760` | 212 | `property_get_bool` | property |
| `0x1834` | 34 | `property_get_int64` | property |
| `0x1856` | 42 | `property_get_int32` | property |
| `0x1880` | 4 | `property_set` | property |
| `0x1884` | 28 | `property_list` | property |
| `0x23b4` | 184 | `__xlog_buf_printf` | log |
| `0x1d20`..`0x211c` | 60..312 | `__android_log_dev_available`, `__android_log_close`, `__android_log_buf_write`, `__android_log_write`, `__android_log_vprint`, `__android_log_print`, `__android_log_buf_print`, `__android_log_assert`, `__android_log_bwrite`, `__android_log_btwrite`, `__android_log_bswrite` | log |
| `0x211c`..`0x2348` | 22..108 | `xlogf_set_level`, `xlogf_get_level`, `xlogf_tag_set_level`, `xlogf_native_tag_is_on`, `xlogf_native_xtag_is_on`, `xlogf_java_tag_is_on`, `xlogf_java_xtag_is_on` | xlog levels |
| `0x6010` (`.data`) | 4 | `write_to_log` | log (function pointer) |
| `0x1258`..`0x1270` | | `dladdr`, `__snprintf_chk`, `__gnu_Unwind_Find_exidx` | libc++abi |

The `__android_log_*` block is a **compiled-in copy of bionic's liblog** (the
`/dev/socket/logdw`, `/dev/pmsg0`, `HTC_RIL`, `CDMA`, `PHONE`, `use-Rlog/RLOG-%s`
strings belong to it), and `write_to_log` is liblog's internal function pointer.
`xlogf_*` is MTK's xlog level filter that sits on top of it and talks to
`/proc/xlog/setfil`.

## 2. Which exports anything actually binds to

A consumer's undefined symbol binds to the first library in its `DT_NEEDED` order
that exports it. Doing that resolution over the phone tree:

| consumer | `DT_NEEDED` (order) | symbols that resolve into `libccci_util.so` |
|---|---|---|
| `bin/ccci_mdinit` | libcutils, liblog, libc, libnvram, **libccci_util**, libhardware_legacy, libaed, libmtk_drvb, libc++, libdl, libm | `query_kcfg_setting`, `query_prj_cfg_setting` |
| `bin/emdlogger1` | libutils, libcutils, libselinux, **libccci_util**, libmdloggerrecycle, libc++, libdl, libc, libm | `query_kcfg_setting`, `__xlog_buf_printf` |
| `lib/librpc.so` | liblog, libcutils, libc2kutils, **libccci_util**, libc++, libdl, libc, libm | `query_prj_cfg_setting` |

`property_get`/`property_set` are exported by `libcutils.so`, which precedes
`libccci_util.so` in all three, so nothing binds to this library's copies
(`lib/libcutils.so` exports `property_get`, `property_set`, `property_get_bool`,
`property_list`; `lib/libc.so` exports only `__system_property_get/set`).
`emdlogger1` does not need `liblog.so` at all, which is why it takes
`__xlog_buf_printf` from here (that is the only reason its `libccci_util.so`
precedes `libc.so`, and it is the only consumer for which symbol *order* matters).

Consequence for the replacement: **three symbols are load-bearing**
(`query_kcfg_setting`, `query_prj_cfg_setting`, `__xlog_buf_printf`). The rest are
exported for ABI parity, and the `__android_log_*` block is not reimplemented
(see §7).

## 3. `query_kcfg_setting(const char *name, char *buf, int len)` — `0x135c`

Returns 0 if found, -1 if not found / open failed, -2 if malloc failed, -3 if read
failed. Writes the value with `snprintf(buf, len, "%s", value)` (format `"%s"` at
`0x3eae`), so `buf` is always NUL-terminated and truncated to `len-1`.

```c
int query_kcfg_setting(const char *name, char *buf, int len)
{
    int fd = open("/sys/kernel/ccci/kcfg_setting", O_RDONLY);      /* 0x1378, path 0x3e24 */
    if (fd < 0) {                                                  /* 0x1382 */
        log_e("ccci_lib", "open sys file fail(%d)", errno);         /* 0x384..0x394, tag 0x3e42 */
        return -1;
    }
    char *p = malloc(0x1000);                                      /* 0x13a2 */
    if (!p) { log_e("ccci_lib","allock memory fail"); close(fd); return -2; }
    int n = read(fd, p, 0x1000);                                   /* 0x13cc */
    if (n <= 0) { log_e("ccci_lib","read info fail ret%d(%d)", n, errno); ret = -3; goto out; }
    log_d("ccci_lib", "read info:%s", p);                          /* 0x1402 (prio 3 = DEBUG) */
    log_d("ccci_lib", "parse_info name:%s", name);                 /* 0x1410 */
    char key[32], value[32];                                       /* sp+0x1c, sp+0x3c */
    int state = 0, idx = 0;
    for (char *q = p; q < p + n; q++) {                             /* 0x1414..0x14c8 */
        switch (state) {                                            /* tbb at 0x1428 */
        case 0:                                                     /* 0x142e */
            if (*q == '[') { state = 1; idx = 0; }
            break;
        case 1:                                                     /* 0x143a */
            if (*q == ']')          { key[idx] = 0; state = 2; idx = 0; }
            else if (*q == '\r' || *q == '\n') { state = 0; idx = 0; }
            else                    { key[idx++] = *q; }
            break;
        case 2:                                                     /* 0x1462 */
            if (*q == ':') { value[0] = 0; state = 3; }
            break;
        case 3:                                                     /* 0x1470 */
            if (*q == '\r' || *q == '\n') { value[idx] = 0; idx = 0; goto matched; }
            value[idx++] = *q;
            break;
        }
        continue;
matched:
        if (!strcmp(key, name)) {                                   /* 0x149c */
            snprintf(buf, len, "%s", value);                        /* 0x14b6 */
            ret = 0; goto out;
        }
        state = 0; idx = 0;
    }
    ret = -1;
out:
    free(p); close(fd);
    return ret;
}
```

Details that are easy to get wrong:

* `read()`'s result is the loop bound; the buffer is **not** NUL-terminated and
  the parser never relies on one. There is no newline needed after the last
  `[key]:value` line — the loop simply ends (`0x14ca` → `-1`).
* The `tbb` dispatch table is at `0x1428`, bytes `03 09 1d 24 34`, i.e. states
  0,1,2,3 map to `0x142e`, `0x143a`, `0x1462`, `0x1470`; state 4 (`0x1490`) is the
  compare block, reached by fall-through.
* `key` and `value` are 32 bytes each (`0x3c-0x1c` and the following 32) and
  **there is no bound check** on `idx`: a kcfg line longer than 31 characters in
  either field overflows the neighbouring stack buffer. Reproduced faithfully.
* Only the first matching key wins; parsing stops there.
* `key` is compared *without* the brackets, so the caller passes `"modem en"`, not
  `"[modem en]"`.
* The value is the rest of the line verbatim, including trailing spaces.

The file format is produced by
`drivers/misc/mediatek/ccci_util/ccci_util_lib_sys.c:503` (`kcfg_setting_show`):

```
[modem num]:1
[modem en]:1-0-0-0-0
[EVDO_DT_SUPPORT]:0
[MTK_LTE_DC_SUPPORT]:1
total:NN
```

(`[MTK_ECCI_C2K]:1` is only emitted when `CONFIG_MTK_ECCCI_C2K` is set.)
`[modem en]` is the per-MD enable string, so `query_kcfg_setting("modem en", ...)`
is how the daemons learn which modems the kernel enabled.

## 4. `query_prj_cfg_setting(const char *name, char *buf, int len)` — `0x1520`

No file is opened; three project-configuration names are hardcoded, and two of
them are answered from properties:

```c
int query_prj_cfg_setting(const char *name, char *buf, int len)
{
    char tmp[92];
    int ret;
    memset(tmp, 0, sizeof tmp);                                    /* 0x153e */
    if (!strcmp(name, "BOOTUP_MODE_SLOT1")) {                      /* 0x3eb1 */
        snprintf(buf, len, "%s", "0");   ret = 0;                  /* 0x3ec3 = "0" */
    } else if (!strcmp(name, "BOOTUP_MODE_SLOT2")) {                /* 0x3ec5 */
        snprintf(buf, len, "%s", "1");   ret = 0;                  /* 0x3ed7 = "1" */
    } else if (!strcmp(name, "MTK_IMS_SUPPORT")) {                  /* 0x3ed9 */
        property_get("ro.mtk_ims_support", tmp, "");               /* 0x3ee9, 0x1594 */
        if (!strcmp(tmp, "1")) { snprintf(buf, len, "%s", "1"); ret = 0; }  /* 0x15a4 */
        else ret = -1;                                             /* 0x15c0 */
    } else if (!strcmp(name, "MTK_VOLTE_SUPPORT")) {                /* 0x3efd */
        property_get("ro.mtk_volte_support", tmp, "");             /* 0x3f0f, 0x15d0 */
        if (!strcmp(tmp, "1")) { snprintf(buf, len, "%s", "1"); ret = 0; }
        else ret = -1;
    } else ret = -1;                                               /* 0x15c0 */
    return ret;
}
```

* the property default is `""` (pointer `0x3efc` is a NUL byte), and the comparison
  is with the exact string `"1"` (`0x3ed7`), so `"true"` or `"yes"` yields `-1`;
* on `-1` the buffer is left untouched;
* the `BOOTUP_MODE_SLOT*` answers are constants, not property lookups;
* the early `else` arms fall through to the `-1` return, they do not fall into the
  next test.

## 5. Property wrappers

```c
int property_get(const char *key, char *value, const char *default_value)  /* 0x1670 */
{
    int len = __system_property_get(key, value);     /* 0x1676 */
    if (len > 0) return len;                          /* 0x167c */
    if (default_value) {                              /* 0x167e */
        len = strlen(default_value);                  /* 0x1682 */
        if (len >= 91) len = 91;                      /* 0x1686 PROP_VALUE_MAX-1 */
        memcpy(value, default_value, len);
        value[len] = 0;                               /* 0x169a */
    }
    return len;                                       /* 0x169e */
}
```

`property_get_bool(const char *key, int default_value)` — `0x1760`, exactly the
AOSP `cutils` implementation: `property_get(key, tmp, "")`; if the result length
is 1 then `'0'`/`'n'` → 0, `'1'`/`'y'` → 1; if length < 1 → `default_value`;
otherwise `strcmp` against `"no"`/`"false"`/`"off"` → 0 and
`"yes"`/`"true"`/`"on"` → 1, anything else → `default_value`
(strings at `0x3f24`, `0x3f27`, `0x3f2d`, `0x3f31`, `0x3f35`, `0x3f3a`).

`property_set` — `0x1880`, 4 bytes, an unconditional jump to the
`__system_property_set` PLT stub (`0x3bd4`), i.e.
`return __system_property_set(key, value);`, which on this platform is
`int __system_property_set(const char*, const char*)`.

`property_get_int32` — `0x1856`; `property_get_int64` — `0x1834`; both forward to
one shared helper at `0x16a0` that does `property_get` + `strtoimax` with
`errno`/range checks and the caller's default. `property_list` — `0x1884`,
forwards to `__system_property_foreach`.

None of these five is bound by any blob in the tree (§2).

## 6. `__xlog_buf_printf` — `0x23b4`, and the xlog level filter

```c
struct xlog_record {                 /* inferred, see below */
    const char *tag_str;             /* +0 */
    const char *fmt_str;             /* +4 */
    int         prio;                /* +8 */
};

int __xlog_buf_printf(int log_id, const struct xlog_record *rec, ...)
{
    char tmp[1024];
    const char *tag = rec->tag_str ? rec->tag_str : "";      /* 0x23d4..0x23d8 */
    if (!xlogf_native_xtag_is_on(tag, rec->prio))            /* 0x23de, PLT 0x121c */
        return -1;                                           /* 0x2440 */
    vsnprintf(tmp, sizeof tmp, rec->fmt_str, ap);            /* 0x23fa, size 0x400 */
    /* three iovecs: {&prio,1}, {tag,strlen(tag)+1}, {tmp,strlen(tmp)+1} */
    ret = write_to_log(log_id, vec, 3);                      /* 0x2434, via [0x5f08] */
    if (rec->prio == 7) abort();                             /* 0x2436: FATAL */
    return ret;
}
```

Evidence for the shape: the function is variadic from `r1` (it spills `r1..r3` at
`0x23b4` so the `va_list` starts at the second argument), it dereferences its
second argument as a 3-word struct (`[r0]` at `0x23ce`, `[r1,#8]` at `0x23da`,
`[r0,#4]` at `0x23e4`), it formats with `[rec+4]` as the format string, and it
builds `iovec[0] = {&rec[2], 1}`, `iovec[1] = {tag, strlen(tag)+1}`,
`iovec[2] = {tmp, strlen(tmp)+1}` before calling the `write_to_log` pointer
(`0x5f08` → the exported `write_to_log` object at `0x6010`). `prio == 7`
(`ANDROID_LOG_FATAL`) aborts, exactly as bionic's `__android_log_buf_write` does.

The level filter chain:

```c
xlogf_native_xtag_is_on(tag, level)      /* 0x231c */
    = level >= ((xlog_tag_levels(tag) >> 12) & 0xf);      /* 0x2324 ubfx #12,#4 */
```

The four helpers read one nibble of the same packed word each - verified in the
disassembly rather than assumed:

| helper | stock | nibble | instruction |
|---|---|---|---|
| `xlogf_native_tag_is_on` | `0x22f1` | bits 8..11 | `0x22f8 ubfx r0, r0, #8, #4` |
| `xlogf_native_xtag_is_on` | `0x231c` | bits 12..15 | `0x2324 ubfx r0, r0, #12, #4` |
| `xlogf_java_tag_is_on` | `0x2307` | bits 16..19 | `0x230a ubfx r0, r0, #16, #4` |
| `xlogf_java_xtag_is_on` | `0x2333` | bits 20..23 | `0x233a ubfx r0, r0, #20, #4` |

`xlog_tag_levels(tag)` (`0x2184`) walks a 10-slot table of `0x44`-byte records at
`.bss 0x6028/0x6030`, and on a miss opens `/proc/xlog/setfil`
(`0x2200`) and, if that open fails, calls `xlogf_get_level()` (`0x2154`).

`xlogf_get_level()` (`0x2154`) stores the packed default `0x00223222` at `sp+4`
*before* the `open()` (`0x2158/0x215e`), and when the open succeeds it runs
`ioctl(fd, 13, sp+4)` (`0x2168/0x216c`) before returning `sp+4` (`0x2176`), so
the value the kernel reports replaces the literal. The `-1` return belongs to
the neighbouring `xlogf_set_level` (`0x211c`, `0x2146 mov.w r4,#-1`).

`/proc/xlog/setfil` **does exist on this tree**: `drivers/misc/mediatek/xlog` is
built because `CONFIG_HAVE_XLOG_SUPPORT` (`xlog/Kconfig:1-3`) defaults to `y`
and `the phone kernel defconfig` does not override it; `xlog_filter.c:339-350` creates
`/proc/xlog/filter` (0400) and `/proc/xlog/setfil` (0444). `XLOGF_GET_LEVEL`
(`xlog_internal.h:17`) copies `xlog_global_tag_level`, which
`xlog_filter.c:20` initialises to `XLOGF_DEFAULT_LEVEL` = `0x00223222`
(`xlog_internal.h:13`), and which nothing changes unless
`XLOGF_SET_LEVEL`/`XLOGF_TAG_SET_LEVEL` is written. So the xtag threshold on
this device is `(0x00223222 >> 12) & 0xf == 3`: priorities 0, 1 and 2 are
dropped and 3 (`DEBUG`) and above pass. The replacement reads the same nibble
and the same ioctl, and the differential test pins the eight decisions
(`xlog threshold` cases).

Whether the level file exists changes how the stock walks its tag table (2 opens
per call with the file present, 2 failing opens with it absent), which is why
those cases compare stdout only.

Not reproduced, and latent because no blob imports it: the four `xlogf_*_is_on`
helpers are exported with the stock's names and nibbles, but the per-tag table
(`xlogf_tag_set_level`, `XLOGF_TAG_SET_LEVEL`) is not - every tag is judged by
the global word. Nothing on this device sets a per-tag level.

### 6.1 The write back end (observed, not reimplemented)

When the filter passes, the stock's private liblog writes an MTK `pmsg` record:
`open("/dev/pmsg0", O_WRONLY)` followed by five `writev()` calls carrying a
binary record (tag, message, priority byte). That was captured by the
differential harness (the `xlog write attempted` case). Reproducing the `pmsg` record layout
would mean reverse engineering the `xlog`/`pmsg` protocol, which has no effect on
modem control and cannot be verified without the device.

## 7. Scope of the replacement

Implemented (see `src/libccci_util/`):

| symbol | why |
|---|---|
| `query_kcfg_setting` | bound by `ccci_mdinit` and `emdlogger1` |
| `query_prj_cfg_setting` | bound by `ccci_mdinit` and `librpc.so` |
| `__xlog_buf_printf` | bound by `emdlogger1`; without it the stock `emdlogger1` fails to load |
| `xlogf_get_level`, `xlogf_native_tag_is_on`, `xlogf_native_xtag_is_on`, `xlogf_java_tag_is_on`, `xlogf_java_xtag_is_on` | the stock exports them and `__xlog_buf_printf` goes through `xlogf_native_xtag_is_on`; the differential test reads the filter decision through that symbol, so the nibble and the level ioctl are compared instead of assumed |
| `property_get`, `property_set`, `property_get_bool`, `property_get_int32`, `property_get_int64`, `property_list` | ABI parity, cheap, and `query_prj_cfg_setting` needs `property_get` internally |

Not implemented, deliberately:

* the `pmsg` write back end of §6.1 and the `__android_log_*` block. Reimplementing a
  second copy of liblog that loads before the real `liblog.so` would be a
  behavioural hazard (and no consumer binds to these symbols: `liblog.so`
  precedes `libccci_util.so` wherever both are needed). Our
  `__xlog_buf_printf` calls `__android_log_buf_write` from `liblog.so` instead of
  its own copy. The filter decision and the message text are identical to the
  stock; the device the record ends up on is not (logd instead of `/dev/pmsg0`),
  and the return value on a machine with neither back end differs
  (`-ENODEV` from liblog against `-ENOENT` from the stock's copy).
* `xlogf_set_level` and `xlogf_tag_set_level`, and the per-tag table they write.
  The `/proc/xlog` driver *is* built on this kernel (§6), so the level word the
  helpers read is the kernel's; what is missing is only the per-tag override,
  which nothing on this device sets. Writing `/proc/xlog/filter` would be a
  privilege escalation surface with no user here.

## 7.1 Load test against the stock blobs

Copying the build to a directory and putting it first in `LD_LIBRARY_PATH` makes
the stock consumers load it instead of `/system/lib/libccci_util.so`; the
loader resolves every symbol and the programs run:

```
mkdir -p "$OUT/compat"
cp "$OUT/libccci_util.so" "$OUT/compat/libccci_util.so"
run32 -strace -E LD_LIBRARY_PATH=$OUT/compat:/system/lib \
      "$MTKOSS_SYSROOT/system/bin/ccci_mdinit" 0
```

Observed: the trace opens
`$OUT/compat/libccci_util.so` and never
`/system/lib/libccci_util.so`, no "cannot locate symbol" diagnostic, and
`/sys/kernel/ccci/kcfg_setting` is opened twice (the two
`query_kcfg_setting()` calls in `ccci_mdinit`'s start-up path). `ccci_mdinit`
then loops in `nanosleep()` waiting for the modem, which is as far as it can get
without a device. `bin/emdlogger1` likewise loads our copy (it is the only
consumer of `__xlog_buf_printf`) and exits with the same status as with the
stock library on this host.

## 8. Unknowns

* The field order of `struct xlog_record` (`tag`, `fmt`, `prio`) is inferred from
  use, not from a header: `[rec+4]` is the `vsnprintf` format and `[rec+2]`'s low
  byte becomes `iovec[0]` (the priority byte that liblog prepends). A different
  order cannot be ruled out for the first two fields, but then `[rec+4]` would have
  to be the tag and `[rec+0]` the format, which contradicts `strlen(rec[0])` being
  used for the *tag* iovec length.
* The exact Android 6 `liblog` `write_to_log` signature (`(log_id_t, struct iovec
  *, size_t)`) is taken from bionic sources of that generation; it matches the
  argument positions observed (`r0 = log_id`, `r1 = vec`, `r2 = 3`).
* What `emdlogger1` passes as `rec` in practice (no call-site analysis was done;
  `emdlogger1` is not one of the blobs in this task).
* Whether the two `BOOTUP_MODE_SLOT*` answers are really constants or were meant
  to be slot-detection; the binary returns the constants.



# Part IV: ccci_mdinit



# bin/ccci_mdinit - specification

Subject: `/system/bin/ccci_mdinit` (76492 bytes, stripped, Thumb, PIE, Android 23,
GCC 4.9 libccci_util/libnvram/libcutils/liblog/libaed client).
Source of truth: the blob itself (addresses `FUN_xxxxxxxx+0xNN` are file-relative
virtual addresses from `tools/anndis.py`), the 3.18 kernel source tree
and the device tree.
Everything marked **verified-dyn** was observed with `run32` plus the LD_PRELOAD
world in `tests/ccci_mdinit/`; everything else is static reading and is marked so.

Nothing here was run on a phone.

---

## 1. What it is

`init.modem.rc` runs it once per boot (`rootdir/init.modem.rc:56`):

```
service ccci_mdinit /system/bin/ccci_mdinit 0
    user system
    group radio system
    class core
    oneshot
```

It is the only writer of `/sys/kernel/ccci/boot`, the only consumer of
`/dev/ccci_monitor`, and the publisher of the `mtk.md%d.status` property that
`init.ct07.rc:90` keys off (`on property:mtk.md1.status=ready / start gsm0710muxd`).
The `oneshot` flag is wrong for a long-running monitor, but the blob is a
supervisor loop that never returns on a healthy boot.

Imports (`rz-bin -i`): `open read write close ioctl property_get property_set
usleep sleep time gettimeofday pthread_create malloc free strcpy strcat strcmp
memcpy memset strtol atoi snprintf stat access mkdir umask perror ctime abort
__android_log_print` and, from vendor libraries, `NVM_GetFileDesc
NVM_CloseFileDesc NVM_GetLIDByName` (libnvram), `query_kcfg_setting
query_prj_cfg_setting release_wake_lock` (libccci_util), `sec_drv_base_check
sec_drv_info_update` (libmtk_drvb), `aee_system_exception` (libaed).

Function inventory: 84 entries in `.ARM.exidx` plus the two dozen functions the
compiler left out of the table; `main` alone is 11732 bytes (`FUN_00001028`,
`0x1028..0x3dfc`) and contains the whole message dispatcher inlined.

The port name table at `0x11000..0x12c00` and the `ccci_setting` helpers are
copies of the same code that ships in `libccci_util.so`; the daemon never
dlopens it, it links it.

---

## 2. From exec to the monitor loop

`main(argc, argv)` = `FUN_00001028`, frame `sp+0x8c`, md index kept in a global
(`0x1331c`, "g_md_index"; the log tag `ccci_mdinit(N)` and the property index
`N = md+1` are derived from it) and the modem status in a second global
(`0x1343c`, "g_md_status").

| # | step | evidence |
|---|---|---|
| 1 | logs the banner `md_init ver:1.20` through `__android_log_print` | `FUN_00001028+0x6`, string `0xe040` |
| 2 | `argc == 2` and `argv[1]` is `"0"`,`"1"` or `"2"` -> `g_md_index`; anything else logs `[Warning]wrong parameter, so use original version!` and uses 0 | `FUN_00001028+0x30..+0xa4`, string `0xe051`; strcmp literals at `0xce84`, `0xe085`, `0xe087` |
| 3 | `set_md_status(-2)` publishes `mtk.md<md+1>.status = "init"` | `FUN_000055f8`, status table `0xcaab..0xcaf2`; **verified-dyn**: `pset mtk.md1.status="init"` |
| 4 | `query_kcfg_setting("EVDO_DT_SUPPORT")`, then `("MTK_LTE_DC_SUPPORT")` | `FUN_00001028+0xda..+0x15c`; **verified-dyn**: two reads of `/sys/kernel/ccci/kcfg_setting` (89 bytes) |
| 5 | reads the CCCI port version: `open("/sys/kernel/ccci/version")`, `read(fd,buf,2)`, `close`, returns `buf[0]-'0'` (1 if open fails, 0 if the read is short) | `FUN_000040d0`; **verified-dyn**: three reads of 2 bytes, value used for the per-md name table |
| 6 | picks the per-modem device, firmware and service names from the port version + `g_md_index` (tables at `0x11000`, `/etc/firmware` at `0x11100`, service names at `0x10e00`) | **verified-dyn** with a debug `snprintf` shim: `"/dev/ccci_monitor"`, `"/dev/ccci_ioctl0"`, `"/data/ccci_cfg/settings"`, `"/sys/kernel/ccci/boot"` for md 0 |
| 7 | `property_get("ro.crypto.state")`, then waits (`wait_for_property`, 100 ms steps) for `service.nvram_init == "Ready"`; gives up after `waitmsec/100` loops and logs `Get nvram restore ready fail! Warning for nvram!` | `FUN_00004984` (crypto), `FUN_000046a8` (nvram), `FUN_000040ec` (wait); **verified-dyn**: `pget ro.crypto.state` then `pget service.nvram_init`, both satisfied before the next step |
| 8 | `set_md_status(-1)` -> `mtk.md<md+1>.status = "init_done"` | `FUN_00001028+0x6e2`; **verified-dyn** |
| 9 | `open(monitor_dev, O_RDWR)` in a 600 x `usleep(10000)` retry loop; on failure logs `open %s fail: %d`, calls `perror` and exits with status **255**, without issuing any ioctl | `FUN_00001028+0x750..+0x7da`, strings `0xe2b1`,`0xe2b3`; **verified-dyn**: exit status 255 for md 0 and md 1, `run32 -strace` shows no `ioctl` call at all on that path |
| 10 | probes the modem images: for each of `modem_1_{2g,3g,wg,tg,lwg,ltg,sglte}_n.img` it calls `access("/custom/etc/firmware/<name>")` then `access("/etc/firmware/<name>")` | `FUN_00005714`, strings `0x11000`,`0xcb33`,`0xcb45`; **verified-dyn**: 14 `access` calls in exactly that order |
| 11 | `ioctl(monitor_fd, CCCI_IOC_SET_MD_IMG_EXIST, &img_exist)` | `FUN_00001028+0x3f6`; ioctl `0x4004431d` = `_IOW('C',29,unsigned int)` (`mt_ccci_common.h:358`); **verified-dyn**: arg 0 with no image, 5 with `modem_1_lwg_n.img`, 6 with `modem_1_ltg_n.img` |
| 12 | stock only: `sec_drv_base_check` is imported from `libmtk_drvb.so` (PLT stub `0xfbc`, the only call site is `0xa3b6`); the `open` of `/sys/bus/platform/drivers/dev_info/dev_info` happens **inside that library** - the path string is not in the blob. When the check fails the daemon exits 1 or dies with SIGSEGV | `0xa3b6`; **verified-dyn**; see §7 |
| 13 | `open(boot_node, O_RDWR)` where `boot_node` is `/sys/kernel/ccci/boot` (or `/dev/ccci_sys_rx` in the C2K build), then `write(fd, "0"/"1"/"2", 1)` - the byte is `'0'+g_md_index` | `FUN_00001028+0x7a0..+0xa0`, `strcpy` at `0x16fe` into the boot path global, write at `0x1ac4`; string `0xe2a3` `boot modem%d` |
| 14 | closes the boot node, `ioctl(monitor_fd, CCCI_IOC_GET_MD_INFO, &state)` | `0x1b92`, `0x1c4e`; ioctl `0x80044308` = `_IOR('C',8,unsigned int)` |
| 15 | `ioctl(monitor_fd, CCCI_IOC_RELOAD_MD_TYPE, &md_type)` after reading the md type from NVRAM | `0x1938`; ioctl `0x4319` = `_IO('C',25)` |
| 16 | starts the time-sync support: `pthread_create` of `monitor_time_update_thread`, which opens `/dev/ccci_ipc_5` and drives `CCCI_IPC_UPDATE_TIME/W `0x5004`,`0x5005`,`0x5006` | `FUN_00001028+0x98a`, `FUN_00009e40`, `FUN_00009ee0`, `FUN_0000a0dc`, `FUN_0000a05c` |
| 17 | enters the monitor loop: `read(monitor_fd, &hdr, 16)` forever | `FUN_00001028+0x2a6..+0x2b4`; **verified-dyn** for the read size |

`FUN_000040b8` is a jump table, not code; `FUN_000040d0` above is the
`/sys/kernel/ccci/version` reader that the table's first entry points at.

### 2.1 Monitor packet format (kernel side)

`/dev/ccci_monitor` is port index 0 of the CCCI char-port table
(`port_cfg.c:18`, `port_char.c:163..239`). Every `read()` returns one
`struct ccci_header` (`mt_ccci_common.h:75`):

```
struct ccci_header { u32 data[0]; u32 data[1]; u16 channel; u16 seq_num:15, assert_bit:1; u32 reserved; } __packed;  /* 16 bytes */
```

For the monitor port the kernel rewrites the channel field of the copy it hands
to userspace to `CCCI_MONITOR_CH_ID` = `0xf0000000`, `data[0]` is
`CCCI_MAGIC_NUM` = `0xFFFFFFFF` and `data[1]` is a `CCCI_MD_MSG`
(`port_char.c:187..193`, `ccci_core.c:660..666`, `ccci_core.h:18`). The words are
native little-endian `u32`, so a `CCCI_MD_MSG_BOOT_UP` packet reaches userspace
as the bytes `ff ff ff ff 02 00 f5 fa 00 00 00 f0 00 00 00 00`; the test
scenarios spell packets out in that byte order.

The daemon reads exactly 16 bytes, rejects anything else with
`read CCCI data with unexpected size: %d` and reads again; it retries on
`EINTR` and on any other error (`FUN_00001028+0x2a6`). It then checks
`data[0] == 0xFFFFFFFF` and `channel == 0xf0000000`, logging
`[Error]Invalid pattern, data[0]:%08x channel:%08x` and dropping the message
otherwise (`0x3c6c`, string `0xe970`).

### 2.2 Message dispatch

Three messages are handled before the state machine
(`FUN_00001028+0x3e6..+0x552`):

| message | action | evidence |
|---|---|---|
| `CCCI_MD_MSG_SEND_BATTERY_INFO` `0xFAF5000E` | `ioctl(fd, CCCI_IOC_SEND_BATTERY_INFO, &0)` (`0x4315`), logs `send md battery info OK/fail: %d` | `0x2424` |
| `CCCI_MD_MSG_NOTIFY` `0xFAF5000F` | logs `Get notify case: %d` (reserved field) | `0x24e6` |
| `CCCI_MD_MSG_CFG_UPDATE` `0xFAF50011` | logs `CFG UPDATE: 0x%x` and calls `ccci_setting_update()` (`FUN_00006568`) | `0x2538` |

Everything else goes to the state machine,
`switch (g_md_status)` at `FUN_00001028+0x55a` (`tbh` at `0x25a0`), with
`g_md_status` in `-1..6` and a separate handler per message per state.

`g_md_status` values and their published strings: `FUN_000055f8` adds 2 to the
value, rejects anything above 8 and dispatches through the Thumb byte table at
`0x561a` (bytes `05 09 0d 11 15 19 1d 21 25`, i.e. handler addresses
`0x5624,0x562c,0x5634,0x563c,0x5644,0x564c,0x5654,0x565c,0x5664`; everything
else is `undefined`, `0xcaf2`). `"reset"` is the shared string at `0xc9a5`, the
rest are the block at `0xcaab..0xcaf2`. For `g_md_index == 2` the same routine
also publishes the value as `net.cdma.mdmstat` (`0x56e0..0x5700`, string
`0xcb22`).

| value | string | when |
|---|---|---|
| -2 | `init` | argument parsing done |
| -1 | `init_done` | config, crypto and nvram waits done |
| 0 | `ready` | after `CCCI_MD_MSG_BOOT_READY` |
| 1 | `bootup` | after `CCCI_MD_MSG_BOOT_UP` |
| 2 | `reset` | modem reset in progress |
| 3 | `wait to reset` | waiting for the upper layers before a reset |
| 4 | `wait to stop` | waiting for the upper layers before a stop |
| 5 | `stop` | modem stopped |
| 6 | `flightmode` | flight mode |
| other | `undefined` | - |

Boot-stage reachability: the daemon reacts to `CCCI_MD_MSG_BOOT_UP` and
`CCCI_MD_MSG_BOOT_READY` only; the kernel's `MD_BOOT_STAGE_0/1` values
(`ccci_core.h:47`) are what `CCCI_IOC_GET_MD_INFO` reports back, and the daemon
uses that (`0x1c4e`) to decide whether to reset or to stop at boot.

### 2.3 Per-state message handlers (decoded and compared)

The dispatcher is a state machine on `g_md_status` (0 ready, 1 bootup, 2
reset, 3 wait-to-reset, 4 wait-to-stop, 5 stop, 6 flightmode). The matrix below
is **verified-dyn** by the differential scenarios 08 and 15..19: each row is
what the stock blob does and the replacement now does the same. Three messages
are handled before the state switch in every state: `SEND_BATTERY_INFO`
(ioctl `0x4315`), `NOTIFY` (log only) and `CFG_UPDATE` (log + `setting_update`,
which reads `GET_CFG_SETTING` and rewrites `/data/ccci_cfg/settings`).

| state | message | stock reaction (contract events) |
|---|---|---|
| any | `BOOT_UP` | records the boot time silently; only in `init_done` (-1) or `reset` (2) also publishes `status=bootup` and calls `CCCI_IOC_SEND_RUN_TIME_DATA` (`0x4307`, second try after 1 s if it fails) |
| any | `BOOT_READY` | publishes `mtk.md<N>.starttime` in every state; only in `bootup` also publishes `status=ready`, optionally `ril.mux.report.case=2` (see below), then starts the upper layers |
| 0 ready | `EXCEPTION` | sets the persistent EE flag and calls the EE routine of §4.1 (signal to rild only when `persist.ril.ee.delay > 0` and `ril.pid.N` exists); no status property |
| 1 bootup, 2 reset, -1 init_done | `EXCEPTION` | starts `emdlogger1` (2 s wait budget), marks it early-started; no signal, no status |
| 3 wait-reset, 4 wait-stop, 5 stop, 6 flight | `EXCEPTION` | ignored |
| 0 ready | `RESET` | status `wait to reset`; if not META boot: `mediatek.debug.md.reset.wait`, `CCCI_IOC_DO_STOP_MD` (`0x430c`), stops four services (`ril-daemon-mtk`, `ccci_fsd`, `gsm0710muxd`, 6x50 ms `debug.md.reset` poll, `emdlogger1`), wake unlock |
| 1 bootup | `RESET` | status `wait to reset`; `DO_STOP_MD`; stops `ccci_fsd` (+ `emdlogger1` if early-started), wake unlock |
| 2 reset | `RESET` | ignored |
| 5 stop | `RESET` | same start-modem sequence as `START_MD_REQUEST` |
| 0 ready | `STOP_MD_REQUEST` | status `wait to stop`; stops four services (with the `debug.md.reset` wait), wake unlock |
| 1 bootup, 2 reset, -1 init_done | `STOP_MD_REQUEST` | status `wait to stop`; stops three services (`ril-daemon-mtk`, `ccci_fsd`, `gsm0710muxd`; plus `emdlogger1` + debug wait if early-started), wake unlock |
| 3 wait-reset | `STOP_MD_REQUEST` | status `stop` |
| 3 wait-reset | `READY_TO_RESET` | status `reset`, `CCCI_IOC_GET_MD_TYPE` (`0x8004431f`), property `ril.active.md=<type>`, `ctl.start=ccci_fsd` (2 s), mdlog boot-data ioctl `0x4040432f`, then `CCCI_IOC_DO_START_MD` (`0x430d`) forever every 1 s until success |
| 4 wait-stop | `READY_TO_RESET` | status `stop`, no ioctl |
| 5 stop | `START_MD_REQUEST` | status `reset`, `ctl.start=ccci_fsd`, 1 s pause, mdlog boot data, `DO_START_MD` retry |
| 6 flight | `ENTER_FLIGHT_MODE` | not handled (already there) |
| all states | `LEAVE_FLIGHT_MODE` | only in flightmode: status `wait to reset`, poll `ril.getccci.response` five times 100 ms apart, stop four services, wake unlock |
| 0 ready | `ENTER_FLIGHT_MODE` | status `flightmode`, stop `ccci_fsd`, wake unlock |
| 0 ready, 1 bootup | `BOOT_TIMEOUT` | bootup only: status `wait to reset` + stop three services (the kernel currently comments out the sender, `port_kernel.c:3307`) |
| 2 reset, -1 init_done | `RESET_RETRY` | status `wait to reset` + stop three services (three + logger if early-started) |
| other state/message pairs | | ignored (logged `Ignore msg:%08x ...`) |

Flags that survive between messages:

* `g_ee_reported` is set by `EXCEPTION` in ready and cleared by the next full
  `BOOT_READY` (from bootup), which writes `ril.mux.report.case=2` once before
  starting the layers. A normal cold boot has the flag clear and writes no
  `ril.mux.report.case`.
* `g_mdlogger_started` is set when an early `EXCEPTION` starts `emdlogger1`;
  the following `BOOT_READY` then skips the emdlogger start, and stopping
  `emdlogger1` clears the flag.

### Modem logging gate (open extension, not stock behavior)

The stock blob starts `emdlogger1` unconditionally at every modem-ready boot
and on every early exception.  The replacement gates every `emdlogger1`
start and stop on the property `persist.mtkoss.mdlog`
(`CCCI_PROP_MDLOG_ENABLE`, `platform/mt6735-k3.18/ccci_framework.h`), read
once at start-up: only the value `1` enables modem logging; unset or any
other value means off, which is the default.  With the gate off:

* `start_up_layers` (BOOT_READY) skips the `ctl.start=emdlogger1`;
* an early `EXCEPTION` skips its `ctl.start=emdlogger1` and does not set
  `g_mdlogger_started` (so the stop paths that key on the flag never stop a
  service that was never started);
* the unconditional `ctl.stop=emdlogger1` in the four-service stop path is
  skipped too, which also removes its 2 s wait — with logging off there is
  no log flush the modem reset would wait for.

Nothing else in the exception or reset handling depends on `emdlogger1`: the
ready-state `EXCEPTION` branch (EE flag + rild notification) never touches
it, and no ioctl takes its state as an argument.  With the gate on
(`persist.mtkoss.mdlog=1`) the replacement is byte-identical to the stock
blob in every differential case of `tests/ccci_mdinit/run.sh`; with the gate
off, cases 21-24 of that script pin the absence of any `emdlogger1` ctl
traffic while the rest of each flow is unchanged.


---

## 3. The boot handshake

1. `write("/sys/kernel/ccci/boot", "0")` - this is what powers MD1 on.
   Kernel side: `ccci_util_lib_sys.c:109 boot_status_store()` takes `buf[0]-'0'`
   as the md id and calls `boot_md_store()` (`ccci_core.c:52`), which starts the
   modem only when `md->md_state == GATED`. `init.modem.rc:21` chowns that file
   to `radio`.
2. `ioctl(CCCI_IOC_GET_MD_INFO)` returns `md->md_state` (`port_char.c:602`,
   `_IOR('C',8)`), and the daemon logs `current state:%d` and either waits
   (`MD_STATE_BOOTING`), resets, or stops.
3. When MD1 boots it sends `CCCI_MD_MSG_BOOT_UP`; the kernel also injects it
   from `port_kernel.c:500`. The daemon then publishes
   `mtk.md<md+1>.status = "bootup"`, and answers with
   `ioctl(CCCI_IOC_SEND_RUN_TIME_DATA)` (`0x4307`, `port_char.c:593`), retrying
   every second on failure (`Set runtime data fail, try again after 1s`,
   `0x2f16`).
4. `CCCI_MD_MSG_BOOT_READY` (`port_kernel.c:506`) makes it publish
   `mtk.md<md+1>.starttime` first, then `mtk.md<md+1>.status = "ready"`; if an
   `EXCEPTION` was seen in the ready state it also writes
   `ril.mux.report.case=2` (`0x2688`/`0x285e`) once, then starts the upper
   layers (`start all ccci up layer services`, `start_service()` at
   `FUN_000072a4` writing `ctl.start` and polling `init.svc.<name>` for
   `running`). On a normal cold boot there is no `ril.mux.report.case` write.

Because the daemon is `oneshot` and `mtk.md1.status=ready` is what starts
`gsm0710muxd`, the single most important observable of this blob is that one
property write.

---

## 4. Restart / exception path

### 4.1 The MD EE notification routine (FUN_000078b0)

This is the whole of what the daemon does for `CCCI_MD_MSG_EXCEPTION`; it is a
straight-line routine, fully decoded:

1. `0x78b4` sets a global flag to 1, `0x78bc` calls `FUN_0000502c` (log/state
   helper, not decoded further).
2. `0x78c0..0x78f0`: **only when `g_md_index == 2`** it publishes
   `net.cdma.mdmstat = "exception"` (log `set md3 status:%s=exception `,
   `0xd475`, value string `0xd493`). For md 0 and md 1 no property is written
   here - in particular `mtk.md<md+1>.status` is **not** set to `exception`.
3. `0x78f6..0x790c`: `property_get("persist.ril.ee.delay", buf, "none")`
   (`0xd49d`); if the value is `"none"` it logs `Do not notify rild about MD EE`
   (`0xd4d0`) and returns.
4. `0x7926`: `seconds = atoi(buf)`, log `Wait rild %ds to aware MD EE`
   (`0xd4b2`); `0x799e`: if `seconds == 0` it returns without touching rild.
   The sleep is *after* the ioctl (`0x7a98 sleep(seconds)`).
5. `0x79a4..0x79c2`: `snprintf(key, 0x20, "ril.pid.%d", g_md_index + 1)`
   (`0xd4f0`) then `property_get(key, value, NULL)`; a missing key logs
   `get rild_pid property failed. rild_pid_key=%s` (`0xd526`) and returns, as
   does a non-positive pid (`0x7a0e`).
6. `0x7a14..0x7a2a`: `arg = (SIGUSR2 << 16) | (pid & 0xffff)` (the constant is
   built as `orr r0, r1, #0xc0000`, i.e. `SIGUSR2 == 12`), then
   `ioctl(monitor_fd, CCCI_IOC_SEND_SIGNAL_TO_USER, &arg)` - request
   `0x4004432b` (`mt_ccci_common.h:372`). The kernel raises the signal
   (`port_char.c:846..860`); the daemon never calls `kill()` and does not import
   it.

Consequence for this device: with `persist.ril.ee.delay` unset (the default) an
MD exception is only logged, and rild is never signalled. `tests/ccci_mdinit`
cases 06 and 07 pin both branches.

### 4.2 Reset and recovery: what actually happens

The ready-state handler for `CCCI_MD_MSG_RESET` (`0x2a72`) publishes
`mtk.md<N>.status="wait to reset"`, logs `reset modem at boot ready state`,
calls `DO_STOP_MD`, stops the four services with the
`debug.md.reset` wait and releases the `ccci_fsd` wake lock. It does **not**
call `CCCI_IOC_MD_RESET` (`0x4300`): the kernel has already reset the modem
when it sends `RESET` (`port_char.c:572` after `MD_RESET`, `modem_cldma.c:1794`
on WDT, `ccci_core.c:539`, `port_kernel.c:565`). The same handler in the bootup
state (`0x3568` area) stops `ccci_fsd` and the early-started mdlogger instead.

A kernel `READY_TO_RESET` (`0xFAF50006`) is sent by `dev_char_close_check()`
when the last critical user closes and the modem is gated (`port_char.c:125`)
or by the WDT/reset paths. In the wait-to-reset state `FUN_00009868` publishes
`status="reset"`, calls `CCCI_IOC_GET_MD_TYPE` (`0x8004431f`, kernel
`port_char.c:736`) and writes `ril.active.md` with the returned type, starts
`ccci_fsd`, sends the mdlog boot data (`0x4040432f`) and calls
`CCCI_IOC_DO_START_MD` (`0x430d`, retrying every 1 s on failure). In the
wait-to-stop state it publishes `status="stop"` with no ioctl.

The reported stock-daemon crash on `RESET` was a defect of the test shim: it
dereferenced the third ioctl argument of output-less requests (`DO_STOP_MD`,
`MD_RESET`), which the kernel never reads and the daemon passes as NULL.
The reset path is differential (scenarios 10, 15, 17, 18, 19) and the
replacement follows the sequence above.

### 4.3 Other transitions

* A stop is `CCCI_IOC_DO_STOP_MD` (`0x430c`), a start `CCCI_IOC_DO_START_MD`
  (`0x430d`); power on/off are `0x4310`/`0x4311` (`0x9ba8`, `0x1bf8`).
* Before resetting or stopping it waits for the upper layers: it sets
  `mtk.md<md+1>.status` to `wait to reset` / `wait to stop` and polls
  `init.svc.gsm0710muxd`, `init.svc.ril-daemon-mtk` for `stopped`
  (`stop all up layer service`, `FUN_00006110`, `0x6110`).
* The md boot-stage history is kept in `mtk.md<md+1>.starttime`
  (`FUN_000095b0`, fully decoded): `CCCI_MD_MSG_BOOT_UP` stores `time(NULL)`
  (`0x95d4`), `CCCI_MD_MSG_BOOT_READY` writes
  `snprintf(buf, 0x5c, "%lds %s", now - bootup_time, ctime(&now))` (`0x9600`,
  format `0xde44`) under the key from `0xde87`, and if that string came out
  longer than 0x5b bytes it logs `time failure: %ld` (`0xde4c`) instead. A
  second helper warns `time between HS1 and HS2 over 30s: %ld` (`0xde5f`,
  `0xde5f` compared against 0x1e at `0x9666`).

Delays that are part of the contract: 100 ms property polling
(`FUN_000040ec`), 10 ms device-open retry (600 attempts),
1 s ioctl retry, 1 s runtime-data retry.

---

## 5. Property contract

Written by ccci_mdinit:

| property | value | who reads it |
|---|---|---|
| `mtk.md<md+1>.status` | `init` -> `init_done` -> `bootup` -> `ready`; then `reset`, `wait to reset`, `wait to stop`, `stop`, `flightmode`; `undefined` for any other value | `init.ct07.rc:90` (`=ready` -> start `gsm0710muxd`); MTK's own `mdlogger`, `muxreport` read it as a hint |
| `ril.mux.report.case` | `2` | written once at the first full `BOOT_READY` after an `EXCEPTION` in the ready state (`0x2688`/`0x285e`, `e52c`); not written on a normal boot. `gsm0710muxd`/libril read it |
| `ril.getccci.response` | read/polled only in the flight-mode leave path (5 x 100 ms); the blob writes no value in the tested paths - what writes it on a phone is **unknown** | muxreport/rild |
| `ril.active.md` | `<md type>` returned by `CCCI_IOC_GET_MD_TYPE` during the wait-to-reset `READY_TO_RESET` recovery (`0xdf72`) | rild/mdlogger |
| `mtk.md<md+1>.starttime` | `snprintf(buf, 0x5c, "%lds %s", now - bootup_time, ctime(&now))`, written on every `CCCI_MD_MSG_BOOT_READY` in any state (the bootup time is refreshed by every `BOOT_UP`, even in states that ignore the message), e.g. `"0s Sun Sep 13 12:26:40 2020\n"`; `ctime()`'s trailing newline is part of the value | none in this device tree (MTK's `mdlogger` prints it) |
| `net.cdma.mdmstat` | written for md 2 only, same value as `mtk.md3.status` in `FUN_000055f8` (`0x56e0..0x5700`, `0xcb22`), and forced to `exception` by the MD EE routine (`0x78e2`) | C2K rild |

Read by ccci_mdinit:

| property | meaning |
|---|---|
| `service.nvram_init` | `Ready` / `Pre_Ready`: the nvram daemon finished restoring; the modem is not booted before it is `Ready` |
| `ro.crypto.state` | `unencrypted` / `encrypted`; when encrypted it waits for `vold.decrypt=trigger_restart_framework` first |
| `vold.decrypt` | `trigger_restart_framework`, `trigger_restart_min_framework` |
| `persist.ril.ee.delay` | default `none`. `none` or `0` means an MD EE is not reported to rild at all; a positive value is the number of seconds slept *after* the signal ioctl |
| `ril.pid.<md_index+1>` | rild pid for `CCCI_IOC_SEND_SIGNAL_TO_USER`, low 16 bits (`0x79b0`); missing means no signal |
| `ril.active.md` | which md rild bound to (`0xdf72`) |
| `init.svc.<service>` | current service state, polled to `running`/`stopped` |
| `mediatek.debug.md.reset.wait` | extra wait before resetting the md (`0xc8f3`) |
| `debug.md.reset` | `MDlogger not set %s` (`0xce75`) |

Order of the property writes on a healthy boot (`tests/ccci_mdinit` case 08):

`init` -> `init_done` -> `bootup` -> `mtk.md<N>.starttime` -> `ready` ->
`ctl.start=emdlogger1` -> `ctl.start=gsm0710muxd`.

The normal healthy boot does **not** write `ril.mux.report.case`: the flag is
set only by `EXCEPTION` in the ready state and consumed by the next full
`BOOT_READY` (scenario 15 writes it; 08 does not). The `starttime` write comes
*before* the `ready` write in every case, and `ctime()`'s trailing newline is
part of the value. `debug.md.reset` is polled 6 x 50 ms (default `"0"`) before
stopping `emdlogger1` in the four-service stop path.

---

## 6. Error paths

| condition | behaviour | evidence |
|---|---|---|
| `/sys/kernel/ccci/version` missing | the port version is taken as 1; the legacy `/dev/eemcs_*` names are used | `FUN_000040d0` returns 1 when `open` fails |
| `/sys/kernel/ccci/kcfg_setting` missing | both kcfg queries return non-zero, the features default to 0 | `FUN_00001028+0xda..+0x15c` |
| `/dev/ccci_monitor` missing (and `/dev/ccci2_monitor` for md 1, `/dev/ccci3_monitor` for md 2) | 600 retries over ~6 s, then `open %s fail: %d`, `perror`, exit **255**; no ioctl is attempted | **verified-dyn** for md 0 and md 1: exit status 255, `run32 -strace` shows no `ioctl` on that path |
| `/sys/kernel/ccci/boot` missing | logs `fail to open %s: %d`, calls `perror`, carries on to the monitor loop | `0x1a4e`, `0xe337` |
| `service.nvram_init` never `Ready` | after `waitmsec/100` polls logs `Get nvram restore ready fail! Warning for nvram!` and calls `aee_system_exception(g_tag, "external.ccci_mdinit", 1, "Nvram restore is not completed and blocked md to boot!")`; implemented and compared in scenario 04 | `FUN_000046a8`, `0x48c8` |
| `/data/ccci_cfg/md_new_ver.1` missing | permission check not ready: the daemon polls `Waiting permission check ready!` - not reached when the file exists | `0xde23`, `FUN_0000a...,` static |
| NVRAM API fails | logs and continues with md type 0 | `FUN_0000443c` |

---

## 7. What is deliberately not reproduced or remains partial

* **devinfo / sec_drv (`libmtk_drvb.so`)**. After `CCCI_IOC_SET_MD_IMG_EXIST`
  the stock blob calls `sec_drv_base_check` (`0xa3b6`, imported from
  `libmtk_drvb.so`); the library opens
  `/sys/bus/platform/drivers/dev_info/dev_info`, which the 3.18 kernel
  registers in `drivers/misc/mediatek/devinfo/devinfosys.c:29-56`
  (`devinfo_show` returns a `u32` count followed by the entries). The blob's
  DRVB checker requires a 48-entry record with entry 20 one of `0x0321`,
  `0x0335`, `0x0337` (spec §2 step 12). The replacement is not a signed MTK
  binary and does not validate anything, so it skips the checker; the harness
  supplies a 48-entry record with entry 20 = `0x0321` (`devinfo 321`) so both
  daemons otherwise run the same world. The real phone's devinfo contents are
  unknown (and not used by the replacement).
* **SBP code propagation** (`CIP_MD_SBP`, `GET/SET_MD_SBP_CFG`). The daemon
  looks up LID 25 (`NVM_GetLIDByName`) and logs
  `Store sbp file start...` / errors, but the interpretation of the 24-byte
  record and the `SET_MD_SBP_CFG` push are not decoded. The kernel already
  supplies `CONFIG_MTK_MD_SBP_CUSTOM_VALUE` (`port_char.c:840-874`), so the
  modem gets the project's signing parameter without the daemon mirroring it.
  The stock blob's `GET_MD_SBP_CFG` (`0x40044329`, issued before the SIM
  set-up — see `stock-blobs.dmesg.txt:15.072`) is not reproduced either: on
  this kernel the request only returns `md->sbp_code_default`, which is `0`
  because the option is unset, and the `SET` it feeds runs only for a value
  `> 0` (`0x8a8c-0x8ac0`). The boot record the modem reads is byte-identical
  either way (`modem_cldma.c:3148-3155`). The blob's own predicate for the
  call (`0x8862`) is not decoded, and no test scenario reaches it, so adding
  it would be a guess that also breaks the differential comparison. See
  `NOTES-mdboot.md` §5.
* **`aee_system_exception`**: the one call in the nvram timeout path is now
  implemented and compared (scenario 04). Other mrdump paths in the blob were
  not exercised.
* **NVRAM never ready, two generations.** After that call the Android 6 daemon
  (CT07) goes on and boots the modem; the Android 7 one (M5c files) calls
  `exit(15)` (`0x4942`-`0x494a` in that binary) and init starts it again. The
  replacement does what the Android 6 one does. Scenario 04 accepts the exit
  only when the journals are identical up to and including the call.
* **Modem image types.** The daemon probes `modem_<n>_<type>_n.img` for the
  types of the kernel's own table (`CCCI_FW_IMAGE_TYPE_TABLE`). On 4.9 the table
  has 21 types and the M5c stock daemon, written for 3.18, knows the first
  seven; the replacement probes them all. The comparison leaves out only failed
  probes of names that are not in the stock binary, and prints how many.
* **`release_wake_lock("ccci_fsd")`**: now called in the stop paths as in the
  blob (`0x6414`, `0x7d52`); the test world's `libhardware_legacy` backend
  does not make the sysfs write observable in the journal, so this is matched
  by code inspection, not by a recorded difference.
* **The time-sync thread is implemented; its value bytes are masked.** The
  stock blob calls `gettimeofday` with the two arguments swapped
  (`0x9f9c`: `r0=0, r1=&tv`; `0xa066` the same), so the value it sends on
  `CCCI_IPC_UPDATE_TIME` and writes to `/data/ccci_cfg/timezone` is an
  uninitialised stack word, not a time. The replacement calls
  `gettimeofday(&tv, NULL)` correctly and sends the real AP time. The request
  sequence (open `/dev/ccci_ipc_5`, `UPDATE_TIMEZONE` 0x5006,
  `WAIT_TIME_UPDATE` 0x5005, `UPDATE_TIME` 0x5004 through the double-buffered
  shim) is compared in scenario 13; the time argument and the timezone file
  bytes are masked because the stock value is not reproducible. The protocol
  request shape comes from `port_ipc.c:164-181`; the exact value on the
  phone's stock blob is therefore **open/unknown** (and garbage by the
  disassembly, not a designed value).
* **The initial `CCCI_IPC_UPDATE_TIMEZONE` argument is `0` when no value is
  stored.** The kernel keeps that argument as `current_time_zone`
  (`port_ipc.c:180-182`) and copies it into the boot-time record the modem
  reads as its time zone (`modem_cldma.c:3178`, printed as `Feature6`). The
  blob's "no stored value" path (`0x9f94-0x9fa2`) sends the stack word its
  swapped `gettimeofday` never wrote; the replacement sends `0`, which is what
  the phone's stock run sent (`stock-blobs.dmesg.txt`: `keep 0x0`) and the
  only value that is not a wrong time zone. Scenario 20 pins it
  (`kern ipc timezone tz=0`); the differential comparison masks the value
  because the blob's is an uninitialised stack word. See
  `NOTES-mdboot.md` §3.
* **The mdlog boot data** (`0x4040432f`, `_IOW('C',47,64)`) is sent as the
  stock blob sends it (first word 2 when `/data/mdlog/mdlog<N>_config` is
  absent, then zeros) and the kernel answers `-ENOTTY` because it has no such
  request (`port_char.c:913-915` default). The blob discards that answer
  (`FUN_00009820` returns 0 at `0x9854` without looking at it) and so does the
  replacement: no error is logged. The mdlog config file write itself is not
  reproduced.
* **The 2000 ms `check_to_restart_md` timer** armed in the ready/bootup
  exception handlers (`FUN_0000733c(...,0x7d0)`, 0x2a64/0x2a6e) is not
  reproduced as a timer; what happens when it fires after 2 s is not decoded.
  The immediate messages and recovery path are compared (15/17/19).
* **`CCCI_MD_MSG_NOTIFY`, `POWER_ON/OFF_REQUEST`, `STORE_NVRAM_MD_TYPE`**:
  no caller in the shipped blobs was found (the kernel's NOTIFY send is
  commented out, `port_kernel.c:3235`); they are ignored/logged as the blob
  does on the tested paths.


---

## 8. Unknown, and what would settle it

1. **The `img_exist` array** is fixed: `CCCI_IOC_SET_MD_IMG_EXIST`
   receives a zero-filled `MAX_IMG_NUM` (13) array of **loader numbers**, not
   a bitmap: `5` for `modem_1_lwg_n.img`, `6` for `modem_1_ltg_n.img`, and
   the loader number (`1`..`7`) for any of the other image types present (0
   for absent entries). The harness compares the 13-word array bytes
   (scenario 02).
2. **`ril.getccci.response`** is only polled in the flight-leave path; no
   tested handler writes it. What writes it on a phone (rild or another
   process) is unsettled.
3. **`check_to_restart_md` 2 s timer** (`FUN_0000733c`, 0x2a64, 0x2a6e): the
   immediate handlers are compared, but the expiry after 2 s is not decoded;
   on this test world the scenarios end before any real timer fires. Settled
   by decoding the timer callback or watching it on hardware.
4. **`CCCI_MD_MSG_RESET` crash** was a shim defect:
   the shim dereferenced the NULL third argument of output-less ioctls
   (`MEM`, `DO_STOP_MD`); the daemon never crashed. Reset and recovery are now
   differential (10, 15, 17, 18, 19).
5. **The time-sync value bytes** (`0x5004`/`0x5006` argument and
   `/data/ccci_cfg/timezone` write) are not compared because the stock blob's
   `gettimeofday` call is reversed (`0x9f9c`, `0xa066`). The request sequence
   is compared (scenario 13), and scenario 20 pins the one value that matters
   to the modem — the initial time zone must be `0` when nothing is stored.
   Settled by decoding whether the blob intended
   `gettimeofday(&tv, NULL)` (the replacement does that) or by observing the
   real value on hardware.
6. **The DRVB devinfo contents** and the SBP record decoding remain unknown
   (§7); neither affects the replacement's boot path on this kernel.
7. **`release_wake_lock`** cannot be observed by the preload-journal in this
   world; the call is matched in the source.


---

## 9. How this was verified, and how to re-run it

Everything below is `qemu-arm` (`run32`) against the phone's
userspace with faked device nodes, sysfs files and properties. Nothing was run
on hardware.

* Implementation: `src/ccci_mdinit/ccci_mdinit.c` (plain C99, built with
  `armcc`).
* Harness: `tests/ccci_mdinit/shim.c` (an `LD_PRELOAD` library that fakes
  `/dev/ccci*`, `/sys/kernel/ccci/*`, the firmware paths, `open/read/write/
  ioctl/access/stat`, the property calls and the clock, and journals every
  event), `tests/ccci_mdinit/scenarios/*.scn` (the scripted world and the
  monitor packets), `tests/ccci_mdinit/compare.py` (projects two journals onto
  the daemon's contract and diffs them), and `tests/ccci_mdinit/run.sh`
  (the entry point).
* Command: `tests/ccci_mdinit/run.sh` (writes its log to the chosen output
  directory).
* Cases: 01 cold boot, 02 with `modem_1_lwg_n.img` present, 03 no monitor
  device, 04 nvram never ready (aee call compared), 08 the full dispatcher,
  10 reset in ready, 11 exception then reset, 12 sim record stored, 13
  timezone/time-sync sequence, 14 NVRAM md type, 15 full exception/reset
  recovery, 16 flight enter/leave, 17 early exception/bootup reset/reset
  retry/recovery, 18 stop/start in every answering state, 19 early init/reset
  retry - all differential against the stock blob. 09 read failure is
  explicitly non-differential (the stock blob never stops retrying). The
  legacy 05/06/07 replacement-only scenarios remain labelled as such.



# Part V: gsm0710muxd



# gsm0710muxd — specification derived from `/system/bin/gsm0710muxd`

Blob: `/system/bin/gsm0710muxd`, 79932 bytes, stripped ARM32 (Thumb-2), Android 6.0,
linked against bionic. All addresses below are file/virtual addresses inside that ELF
(`0x130c` = `main`, which is also what `.ARM.exidx` says). "line N" is the source line
number the blob itself logs through `__android_log_buf_print`: the string format is
`[gsm0710muxd] %d:%s(): ...` and the `%d` is `__LINE__`, so a log line pins the code
path exactly. Observations marked **observed** come from running the blob under
`run32` (qemu-arm against the phone tree) with a pty as the modem
channel and an `LD_PRELOAD` shim; see `tests/gsm0710muxd/`.

Nothing here was verified on a phone. Everything is either read out of the binary or
observed under qemu.

---

## 1. What the program is for

`gsm0710muxd` is the user-space half of the GSM 07.10 (27.010) mux. It owns the modem
channel `/dev/ttyC0` (a CCCI port char device on this platform), switches the modem into
mux mode with an AT handshake, then multiplexes one serial link into up to 12 logical
channels. Each logical channel is exported to the closed-source MTK `rild` as a pty whose
slave node is reachable under `/dev/radio/`.

`init.modem.rc:30` starts it as

```
service gsm0710muxd /system/bin/gsm0710muxd -s /dev/ttyC0 -f 512 -n 8 -m basic
    user root
    group radio cache inet misc
    oneshot
```

and only starts `rild` when `init.svc.gsm0710muxd=running` (`init.ct07.rc:94`).

---

## 2. Command line

`getopt(argc, argv, "dov:s:t:p:f:n:h?m:b:P:")` — the option string is at `.rodata:0xf348`,
verified byte for byte. The dispatcher is `FUN_0000130c+0x152` .. `+0x280`
(`0x145e`..`0x15ec`).

| option | effect | evidence |
|---|---|---|
| `-d` | toggles the "daemon" flag; the flag **starts at 1**, so `-d` clears it. The value is only printed (`[yes]`/`[no]`), `main` contains no `fork`/`setsid` and imports neither | `0x154e`: `clz r1,r2; lsr r3,r1,5` then store; `.data:0x12028` = 0 |
| `-v <0..7>` | log level, stored to `.data:0x12004` (default 6). Values > 7 fall into the "usage + exit" case | `0x14dc`, `0x14e6` (`cmp #7; bls`) |
| `-s <name>` | **parsed by getopt, argument consumed, value thrown away** | `0x14a8`: `cmp r0,#0x73; beq 0x145e` (back to the top of the loop, nothing stored) |
| `-t <sec>` | integer, stored to `.data:0x12014` (default 0) | `0x1560`, `0x1566` |
| `-P <pin>` | integer, stored to `.data:0x12000` (default -1) | `0x156c` |
| `-p <n>` | integer, stored to `.data:0x1201c` (default 0) | `0x14b8`..`0x14ca` |
| `-b <baud>` | searched in the 9-entry table at `.rodata:0xbab8` = {0, 9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600}; the **index** is stored to `.data:0x12034` (default 5 → 115200). Not used for anything else | `0x148e`..`0x15e6`, table dumped |
| `-m basic\|advanced` | `basic` → 0, `advanced` → 1 in `.data:0x12020` (which starts at **1**, so `advanced` is the built-in default). Anything else → 0 | `0x1592`..`0x15cc` |
| `-f <n>` | integer, stored to `.data:0x12010` (default **1509**). Used for `AT+CMUX=0,0,5,<n>` and the usage text only — *not* for the per-frame payload limit | `0x157c` |
| `-n <n>` | **the argument is ignored and 12 is stored**, `.data:0x12030` (default 2) | `0x158a`: `movs r0,#0xc; str.w r0,[r8]` |
| `-o` | takes **no argument** (a missing `break` after it would read `optarg` of the next option), toggles the flag, opens `/tmp/gsm0710muxd.log` with `fopen(...,"w+")`, stores the FILE\* and prints `gsm0710muxd log is output to /tmp/gsm0710muxd.log` on **stderr**. The FILE\* is never used for logging: 0 bytes after a full run (the log macro always goes to `__android_log_buf_print`), and the replacement does the same | `0x14ec`..`0x1548`, file size checked with `tests/gsm0710muxd` |
| `-h`, `-?`, unknown | print usage to stdout, `exit(0)` | `0x15ec` → `print_usage` (`FUN_00002210`) then `exit(0)` |

Consequences that matter for a replacement:

* `-n 8` really creates **12** channels (constant 12, not the argument).
* `-s` is dead: the device that is opened is decided by section 3 only.
* The usage text and the defaults it prints are observable output; they are:

```
	Usage: %s [options]
Options:
	-d: Fork, get a daemon [yes]
	-v: Set verbose logging level. 0 (Silent) - 7 (Debug) [6]
	-s <serial port name>: Serial port device to connect to [/dev/ttyC0]
	-t <timeout>: reset modem after this number of seconds of silence [0]
	-P <pin-code>: PIN code to unlock SIM [-1]
	-p <number>: use ping and reset modem after this number of unanswered pings [0]
	-b <baudrate>: mode baudrate [115200]
	-m <modem>: Mode (basic, advanced) [advanced]
	-f <framsize>: Frame size [1509]
	-n <number of ports>: Number of virtual ports to create, must be in range 1-31 [2]
	-o <output log to file>: Output log to /tmp/gsm0710muxd.log [no]
	-h: Show this help message and show current settings.
```

(`-b` prints the baud *value*: index 5 → 115200; `-d` prints `yes` for non-zero.)

---

## 3. Which device is opened, and why `-s` does not matter

`main` sets the device name from `ccci_get_node_name()` (`FUN_0000274c`), never from
`optarg`:

```
0x13d2  bl isDualTalkSupport          ; only selects the log line, both branches call
0x13d8  bl FUN_0000274c               ; ccci_get_node_name()
0x13e6  snprintf(buf32, 0x20, "%s", name)
0x1434  *g_serial_devicename = buf32  ; .bss, referenced through GOT[0x11e78]
```

`ccci_get_node_name()` (`0x274c`..`0x27be`):

```
open("/sys/kernel/ccci/version", O_RDONLY)
  fails  -> return 1
read(fd, buf, 2); if (n <= 0) return 0; else return buf[0] - '0'
switch (digit) via tbb at 0x278a:
  1 -> table[0], 2 -> table[1], 3 -> table[2], 5 -> table[2], 4 -> NULL, other -> NULL
then: if (strcmp(name, "/dev/null") == 0) return NULL
```

The table is `.data:0x1203c`, stride 0x20, `char[32]`:
`0x1203c "/dev/ttyC0"`, `0x1205c "/dev/ttyC0"`, `0x1207c "/dev/ttyC0"`,
`0x1209c "/dev/ccci2_tty0"`, `0x120bc "/dev/null"`. Entries 3 and 4 are addressed by the
jump table only through the shared code path, so **`/dev/ccci2_tty0` is never selected by
this build**; the only names it can produce are `/dev/ttyC0` or NULL.

Kernel side: `/sys/kernel/ccci/version` is `ccci_util_lib_sys.c:151` (`ccci_version_show`),
`kobject_init_and_add(..., kernel_kobj, "ccci")` at `ccci_util_lib_sys.c:618`, value
`"%d\n"` of `ccci_port_ver`, which is initialised to 3 (`ccci_util_lib_sys.c:150`). So on
this device the first byte is `'3'` → **`/dev/ttyC0`** — which is what the rc line passes
to `-s` anyway. `update_ccci_port_ver()` has no caller in this tree, so 3 it is.

**Why the blob under `run32` opened `/dev/ttyC0` even with `-s /dev/pts/N`, and then
exited 0:** `-s` is discarded (above); the name comes from the version file, which does
not exist in the emulated tree (`ENOENT` → return 1 → `/dev/ttyC0`); `open()` of
`/dev/ttyC0` then fails; `watchdog()` logs `Could not open serial device and start muxer`
(line 3322) and `main` runs its shutdown path and **returns 0**. Observed:

```
openat(AT_FDCWD,"/sys/kernel/ccci/version",...) = -1 errno=2
openat(AT_FDCWD,"/dev/ttyC0",O_RDWR|O_NOCTTY|O_NONBLOCK) = -1 errno=2
LOG ... 2992:open_serial_device(): system-error: 'No such file or directory' (code: 2)
LOG ... 3322:watchdog(): Could not open serial device and start muxer
LOG ... 2702:shutdown_devices(): GSM0710_MAX_CHANNELS=32,serial.fd=-1
LOG ... 3968:main(): .../gsm0710muxd finished
exit 0
```

The harness therefore interposes the version file with `LD_PRELOAD`, and points both
binaries at the test pty by mapping `/dev/ttyC0` as well.

---

## 4. Serial device setup

`open_serial_device()` = `0x401c`..`0x440c`. Order of operations:

1. 32 iterations (`0x4066`..`0x40c4`, `cmp r6,#0x20`): for every channel
   `logical_channel_close()`, then re-initialise it from the channel table
   (`.data.rel.ro.local:0x11c48`, 13 entries of 12 bytes `{int dlci; int frame_size;
   const char *dev;}`), `devicename = "/dev/ptmx"` (`NULL` for channel 0).
2. `if (strcmp(serial->devicename, "/dev/socket/qemud") == 0)` → `socket_local_client
   ("qemud", 1, SOCK_STREAM)` (`0x40d0`..`0x40e8`). Unreachable in this build, because
   the name can only be `/dev/ttyC0` (section 3). Dead code, kept for completeness.
3. else `serial->fd = open(name, O_RDWR|O_NOCTTY|O_NONBLOCK)` (`0x41f2`, flags `0x902`).
4. On failure: `system-error: '%s' (code: %d)` and return -1.
5. `fcntl(fd, F_GETFL)` then `fcntl(fd, F_SETFL, flags & ~O_NONBLOCK)` (`0x4310`..`0x4364`)
   — the modem fd is left **blocking**.
6. `time(&serial->last_activity)` (`0x43d4`, `.bss` offset 0x18/0x1c), `serial->state = 1`,
   log `Configured serial device` / `Switched Mux state to 1`.

**No termios call happens on the modem fd.** The blob imports `tcgetattr`/`tcsetattr`/
`tcflush` but uses them only on the pty master (section 6). The baud rate is therefore
never applied; `-b` only changes the usage text. On a CCCI tty that is harmless.

`/dev/radio` permissions are not touched by this program; `init.mt6735.rc:122` does
`mkdir /dev/radio 0770 radio radio`.

---

## 5. Handshake before mux mode

`start_muxer()` = `0x4510`..`0x4a4c`, driven from `watchdog()` (`0x61f0`) once the serial
fd exists. Sequence, all **observed** byte for byte (modem = pty master):

| step | blob → modem | waits for |
|---|---|---|
| 1 | — | `+EIND: 128` (`poll_modem_ready`, `0x3c90`): `select()` on the serial fd with a 10 s `timeval`, loops forever; log `gsm0710muxd: wait for modem boot up`, then `serial device buff: %s` + `Received +EIND: 128` |
| 2 | `AT\r` | `OK` (`chat`, `0x326c`) |
| 3 | `ATZ\r` | `OK` |
| 4 | `ATE0\r` | `OK` |
| 5 | `AT+CMUX=0,0,5,<f>\r` (`-f` value, 512 from the rc) | `OK` **or** `+CMUX: READY` |

Details read out of the code and confirmed by the trace:

* Each `chat()` step writes the command plus a single `\r` and then `select()`s with the
  same 10 s timeout; the reply is matched by `strstr` on the accumulated buffer
  (`Received OK` line 1960).
* `AT+CMUX=` is sent by `chatCmux()` (`0x372c`): `snprintf("AT+CMUX=%d,%d,%d,%d",
  0, 0, 5, frame_size)` then `write()` of `len+1` with a `\r` (18 bytes for `-f 512`,
  observed as two writes: `AT+CMUX=0,0,5,512` and `\r`).
* `+CMUX: READY` → log `Received CMUX: READY, it is new modem, start to init control
  channel` and continue immediately. Plain `OK` → log `Received OK, it is old modem, so
  sleep(1)` and `sleep(1)` first. The old-modem path is what the test rig exercises.
* A `PIN` (`-P`) is sent with `AT+CPIN=%04d` if it is >= 0 (`0xcd47`); `-P` defaults to
  -1, and the rc does not pass it.
* If the modem never answers `AT`, the blob logs `Modem does not respond to AT commands,
  trying close mux mode` and goes to the closing state.
* On complete failure `start_muxer` returns non-zero and `watchdog` logs `Could not open
  serial device and start muxer` (line 3322).

Mux-mode then starts: `watchdog` logs `Init control channel` (line 3378) and sends
`SABM` on DLC 0 through `write_frame()`.

---

## 6. 27.010 framing as actually implemented

This is **not** textbook 27.010 in three ways, all of them verified byte for byte:

### 6.1 Frame layout

```
F9 | address | control | length (1 or 2 octets) | [information] | FCS | F9
```

* `F9` is the only flag; there is no byte stuffing of `0x7e`/`0x7d` in `basic` mode
  (the payload is written verbatim, observed with data containing `0x7e`-free but
  arbitrary bytes; the escape table computed at `FUN_00002040` is used only by the
  `advanced` buffers).
* The **length octet is always present**, also for SABM/UA/DM/DISC (27.010 says it is
  absent for control frames with no information). One octet when `len <= 0x7f`, encoded
  `(len << 1) | 1` (EA=1); two octets when `len > 0x7f`, `(len << 1) & 0xfe` then
  `len >> 7` (`write_frame`, `0x298c`..`0x29b0`).
* The **FCS covers the header only** (`address`, `control`, `length`), never the
  information field, and it is transmitted **after** the information:
  `write_frame` computes it over `sb-1` bytes starting at the address octet
  (`0x29b2`: `FUN_00002814(&addr, sb-1)`), stores it in the two-byte suffix
  `{fcs, F9}` and writes prefix, information, suffix as three separate `write()`s
  (logs `Write prefix len=..`, `Write data len=..`, `Write postfix len=..`).
  The FCS is CRC-8, `x^8+x^2+x+1`, table driven, `INIT_FCS=0xff`, result `0xff - crc`.
  The table is at `.rodata:0xbb30` and is identical to `gsm_fcs8[]` in
  `drivers/tty/n_gsm.c:339` (`n_gsm.c:374`: `INIT_FCS 0xFF`).
  Computed check: address `0x03`, control `0x3f`, length `0x01` → `0x1c`, which is
  exactly the DLC-0 SABM the blob sends (`f9 03 3f 01 1c f9`).
* `address = 0x03 | (dlci << 2)`; the blob always sets EA and leaves C/R = 0
  (`0x2918`..`0x2928`: `addr = base | (channel << 2)`).
* Control octets the blob uses:
  * `0x3f` SABM with P=1 (opening a DLC),
  * `0x43` DISC with P=1 (`Send DISC cmd for the Logical channel %d`),
  * `0x73` UA with F=1 (answer to SABM/DISC),
  * `0xef` UIH without P (information frames, the normal data path),
  * `0xff` UIH with P (control-channel commands and their answers).
* A zero-length SABM is therefore the 6 bytes `f9 <addr> 3f 01 <fcs> f9`, and the DLC-0
  SABM the blob sends first is the constant at `.rodata:0xb918`
  (`f9 03 00 00 00 ff f9`, used as a template whose address/control/length/FCS are
  patched).

### 6.2 Control-channel (DLC 0) commands

Control commands travel as **UIH frames on DLC 0 whose information field starts with the
command octet** (the `n_gsm` convention, not the 27.010 "command in the control field"
convention). `handle_command()` starts at `0x8206` inside `extract_frames`;
dispatch at `0x824c`..`0x827a` on `data[0] & ~0x02`:

| `data[0] & ~2` | meaning | behaviour |
|---|---|---|
| `0xe1` | MSC (modem status) | `0x82bc`: skip the EA-extended address at `data[1]`, then `dlci = data[2] >> 2`, `status = data[3]`; needs >= 4 information octets, otherwise `Modem status command, but no info. i: %d, len: %d, data-len: %d` and the frame is ignored |
| `0xc1` | CLD (mux termination) | `0x827c`: `The mobile station requested mux-mode termination`, mux state := 6, the serial read thread stops (`Don't know how to handle reading in state 6`) |
| `0x21`, `0x41`, `0x81` | PSC / FCON / 0x81 | **no flow-control action, but answered**: `0x8250`, `0x825e`, `0x826a` all branch to the echo epilogue at `0x9010`, which clears bit 1 of the command octet (`bic r3, ip, #2`) and writes the information field back on DLC 0 with control `0xef`. A modem that sends FCON after `AT+CMUX` waits for that answer |
| `0x11` | TEST | answered with `[0x11, (len<<1)|1, body...]` (`0x84c0`) |
| anything else | | `Unknown command (%d) from the control channel` (line 2244) |

Every command frame with bit 1 of `data[0]` set (i.e. C/R = request) is answered with a
UIH frame on DLC 0 whose information is the request information with `data[0] &= ~2`
(**observed**: request `e3 07 07 02` → answer `e1 07 07 02`; request `c3 07` → `c1 07`;
request `13 07` → `11 03 13`). MSC answers use control `0xFF`, CLD/TEST answers `0xEF`.
A request whose `data[0]` has bit 1 clear is a response: `The mobile station receives
acknowledgment of MSC msg` (line 2226) / `Command Acknowledged by the mobile station`.

MSC status handling (`0x831e`..`0x844c`), status octet bit 1 = `FC`:

* `FC = 1` → `No frames allowed, channel id=%d,tx_fc_off=%d` (line 2184),
  `_fc_chokePty(): Chock Pty of Channel:%d` (line 170): the channel's pty is no longer
  read, so nothing more is sent for it.
* `FC = 0` → `Frames allowed, ...` (line 2199), `_fc_releasePty(): Release Pty of
  Channel:%d` (line 178), then `Tell blocked thread: Recv FC On!`.

**Observed** end to end: with FC=1 the pty write stays in the pty (no frame is sent);
after FC=0 the same data is read and sent. The blob does **not** implement FCON/FCOFF as
separate commands, only the per-DLC MSC bit.

The blob **does** originate MSC frames of its own, in the other direction: when a pty has
no room for a received frame it tells the modem to stop sending on that DLC, and it says
so again when the pty has drained. Checked against the blob (a pty whose reader does not
read, one fixed 512-byte frame repeated, both directions parsed):

| when | frame the blob writes on DLC 0 | measurement |
|---|---|---|
| the pty refuses the write (`EAGAIN`), i.e. the data goes to `retry_write_pty_thread` | `f9 03 ef 04 e3 05 <0x03\|(dlci<<2)> 8f <fcs> f9` | DLC 2 → `e3050b8f`, DLC 4 → `e305138f`, DLC 5 → `e305178f`, DLC 26 → `e3056b8f` |
| the pty has drained and the cached frame has been written | same with status `8d` (`0x8f & ~0x02`) | DLC 4 → `e305138d`, seen once the application starts reading |

The first octet of the information field is the constant `0x05` (the control-channel
address with the C/R bit), the second is the address of the choked DLC, the third is the
V.24 status whose bit 1 is the same FC bit the modem uses (`0x8d` = "frames allowed",
`0x8f` = "no frames"). The blob drops frames that arrive while a channel is choked - its
exit log counts them (`Frames received/dropped: %d/%d`) - so the MSC is what keeps the
loss bounded: the modem is asked to stop, and the frames already in flight may be lost.
The replacement does not drop: it holds the frame in the re-assembly buffer and stops
reading the modem, and sends the same two MSC frames.

### 6.3 Per-frame payload limit

`write_frame` caps the information field at `channel->frame_size`
(`0x2972`: `r4 = min(channel->[0x18], len)`), which is initialised from the channel table
field (`0x200` = **512**) — *not* from `-f`. **Observed**: a 600-byte write to a pty with
`-f 512` becomes frames of 512 + 88; with `-f 64` and with `-f 1024` a 700-byte write
becomes 512 + 188 in both cases. `-f` only appears in `AT+CMUX=0,0,5,<f>`.

---

## 7. Channel map and the ptys

Channel table `.data.rel.ro.local:0x11c48`, 13 entries of `{int dlci; int frame_size;
const char *devicename;}`. `setup_pty_interface()` (`0x5c7c`) walks it in table order and
creates one pty per entry with a non-NULL name:

| # | DLC | pty (symlink) | second muxer | role |
|---|---|---|---|---|
| 0 | 0 | — | — | control channel, no pty |
| 1 | 1 | `/dev/radio/pttycmd4` | `/dev/radio/ptty2cmd4` (DLC 6) | rild command channel |
| 2 | 2 | `/dev/radio/pttynoti` | `/dev/radio/ptty2noti` (DLC 7) | rild unsolicited notifications |
| 3 | 3 | `/dev/radio/pttycmd1` | `/dev/radio/ptty2cmd1` (DLC 8) | rild command channel |
| 4 | 4 | `/dev/radio/pttycmd2` | `/dev/radio/ptty2cmd2` (DLC 9) | rild command channel |
| 5 | 5 | `/dev/radio/pttycmd3` | `/dev/radio/ptty2cmd3` (DLC 10) | rild command channel |
| 6 | 26 | `/dev/radio/atci1` | `/dev/radio/atci2` (DLC 27) | MTK ATCI ("AT command interface") channel |

The table order is the creation order, which is why `pttycmd4` gets DLC 1 and `atci1`
DLC 26. The second block (DLC 6..10, 27) is the "MD2 / dual talk" set; `isDualTalkSupport`
(`0x95f0`) reads `ril.telephony.mode` (default "0"); if it is non-zero the answer is
`value > 4`, otherwise the `ro.mtk_dt_support` integer is used. It is only consulted for
logging in `main` in this build — the 12 channels are created regardless (**observed**:
`isDualTalkSupport:0` and all 12 ptys created).

Per channel, `setup_pty_interface` (**observed** via the shim trace):

```
fd = open("/dev/ptmx", O_RDWR|O_NOCTTY)                 flags 0x802
pts = ptsname(fd)                                       /dev/pts/N
channel->ptsname = strdup(pts)
tcgetattr(fd, &tio); memset(&tio, 0, sizeof tio);
tio.c_iflag = IGNBRK;                                   [sp+0x18] = 4
tio.c_cflag = 0x18b4;      /* CS8|CREAD|CLOCAL|B460800 */
tio.c_cc[VMIN] = 1;
tcsetattr(fd, TCSANOW, &tio)
tcflush(fd, TCIFLUSH)
if (strcmp(devicename, "/dev/ptmx") == 0) {             0x5dfc..0x5e5a
    grantpt(fd);        /* 0x5e0e; without it the slave open() fails EIO */
    unlockpt(fd);       /* 0x5e54 */
}
chown(pts, 1001, 1001)                                  radio:radio
unlink("/dev/radio/<name>")
chmod(pts, 0660)
symlink(pts, "/dev/radio/<name>")
log: symlink done,fd %d: %s->%s                        line 997
log: New channel properties: number: %d fd: %d device: %s   line 1020
```

Note the termios structure is zeroed first, so the pty master ends up with
`iflag=IGNBRK, oflag=0, lflag=0, cflag=CS8|CREAD|CLOCAL|B460800, VMIN=1, VTIME=0`.
The pty slave is never opened by the blob; `rild` opens it through the symlink, which is
why the pty stays "unconnected" until something reads/writes the slave. `grantpt` and
`unlockpt` are mandatory here: a slave whose master was never unlocked cannot be opened
(`open()` returns `EIO`), which is easy to mistake for "the daemon did not create a
working pty".

The channels are created in table order (1, 2, 3, 4, 5, 26, 6, 7, 8, 9, 10, 27) but torn
down in DLCI order (1..10, 26, 27) at shutdown — **observed** in the shim trace: setup does
`unlink/chown/chmod/symlink` per table entry, shutdown unlinks pttycmd4 first and atci1
before atci2.

Ownership: `chown(..., 1001, 1001)` is hard coded (`radio` = AID_RADIO 1001), `chmod 0660`.

---

## 8. Threads, state machine, properties

Threads created by `create_thread()` (`FUN_00005ac4`, log `Could not create thread`):
one `poll_thread` (`0x9258`) that selects over the serial fd and every open pty master,
one `thread_serial_device_read` (`0x4f74`) that reads the modem, one
`assemble_frame_thread` (`0x90ec`) that turns the re-assembly buffer into frames, one
`pseudo_device_read` per pty channel and one `retry_write_pty_thread` per channel that hit
`EAGAIN` on the pty. The replacement uses a single `select()` loop instead; the externally
visible behaviour is the same.

Read path: `poll_thread` → `select()` → `thread_serial_device_read`
(`Signal thread serial device read(): case1/case2`, lines 2406/2569) → `extract_frames`
(`0x6f54`, which contains `gsm0710_base_buffer_get_frame` (`Get a complete frame. ch:%d,
ctrl:%d, len:%d`, line 1643) and `gsm0710_advanced_buffer_get_frame`) → per-channel
`write(channel->fd, data, len)` with log `Writing %d byte frame received on channel %d to
%s` (line 2383). A frame the pty does not take (`EAGAIN`) is cached and handed to that
channel's `retry_write_pty_thread`, which logs `%d bytes can't be written to channel %d`,
and the blob tells the modem to stop on that DLC (section 6.2); frames that arrive while
the channel is choked are **dropped**, and `main` counts them (`Frames received/dropped:
%d/%d`, line 3897). Tested with one channel whose reader never reads: the blob took
about 18944 bytes into that pty plus one frame in the retry thread, sent the choke MSC,
and counted 252 dropped frames for 313 received.

The replacement keeps the same frame pump rule without a thread: a frame the pty cannot
take stays in the re-assembly buffer, no further frame is taken off the modem until that
channel drains (`pty_backpressure`), and it sends the same MSC pair. It therefore loses
nothing, where the blob loses whatever was in flight - the depth of the backlog is the
only difference, and the test reports it without comparing it.

Write path: `poll_thread` notices data on a pty master, `pseudo_device_read` (`0x540c`)
reads it and calls `write_frame` for each chunk.

Mux state machine (`MUX_STATE`), values seen in logs:

* state 1 = serial open, handshaking (`Switched Mux state to 1`);
* state after `chatCmux` success = mux running;
* state 6 = CLOSING, entered on CLD or on the ping/timeout paths
  (`Switched Mux state from CLOSING to %d`, line 3306), then the read thread stops and
  `poll_thread_serial(): Device polling thread terminated` follows;
* `PEER_CLOSING` is the state used when the *modem* closed the mux
  (`Switched Mux state from PEER_CLOSING to %d`, line 3310).

Watchdog (`0x61f0`, `Watchdog started` line 3327): the loop that (a) opens the serial
device and runs `start_muxer`, (b) iterates the channel table logging
`Allocating logical channel %d/%d` (line 3385) and calling `setup_pty_interface` +
`logical_channel_establish` (SABM), (c) after the last channel waits on a condition for
`Finish MUX Channel Setup Procedure` and then logs `Main Thread is notified Channel Setup
Procedure Complete` (line 3399), (d) switches rild over:

```
property_set("ctl.stop",  "ril-daemon")      ; log ril-daemon stopped!      line 3414
property_set("ctl.start", "ril-daemon-mtk")  ; log ril-daemon-mtk started!  line 3416
                                              ; log muxd switch to user radio line 3420
```

(That pair is why `init.ct07.rc` starts `ril-daemon-mtk` from the property trigger; the
blob additionally tries to stop the AOSP `ril-daemon`, which does not exist on this
device, and `init` ignores the request.)

Properties read:

| property | where | use |
|---|---|---|
| `ril.mux.debuglog.enable` | `main` `0x1378` | `'1'` → log level 7 (`Enable full log`) |
| `ril.telephony.mode` | `isDualTalkSupport` `0x95c2` | dual-talk decision |
| `ro.mtk_dt_support` | `isDualTalkSupport` `0x9618` | fallback if `ril.telephony.mode` is 0 |

Properties written:

| property | value | where |
|---|---|---|
| `ril.mux.ee.md1` | `0` | `main` `0x13ce`, i.e. **before** the dual-talk check and the node-name lookup (observed order: debuglog get, `ril.mux.ee.md1=0`, `ril.telephony.mode`, `ro.mtk_dt_support`, version file) |
| `ril.mux.ee.md1` | `1` | `write_frame` error path `0x2caa` when a modem write fails with `ETXTBSY`/`ENODEV` (this is the "restart the modem" hint) |
| `ctl.stop` | `ril-daemon` | watchdog `0x3414` |
| `ctl.start` | `ril-daemon-mtk` | watchdog `0x3416` |
| `ril.mux.report.case` | see below | `signal_treatment` `0x4b20` |
| `ril.muxreport` | see below | `signal_treatment` |

Signals installed in `main` (`0x1600`..`0x1642`): `SIGHUP, SIGPIPE, SIGKILL, SIGINT,
SIGUSR1, SIGUSR2, SIGTERM, SIGALRM` → `signal_treatment()` (`0x4b20`), which handles
`SIGTERM` (cancels `alarm()`, reports `Recv SIGTERM:Cancel alarm and report flag`,
sets `ril.mux.report.case`/`ril.muxreport`), `SIGUSR2` (`stop_muxd`), `SIGALRM` (the
watchdog timer, `force_assert_flag`) and `SIGKILL` (log only — `signal(SIGKILL, ...)`
fails with `EINVAL`, which the trace confirms). `umask(0)` is called before the loop.

Watchdog timers: `-t <sec>` (default 0 → off) resets the modem after that many seconds
of silence (`timeout, switch to CLOSING state`); `-p <n>` (default 0 → off) sends `PING`
(`#\rPING\r\n` is the constant at `.data:0x12008`) and after `n` unanswered pings does
`no ping reply for %d times, switch to CLOSING state`. Neither is used by the rc line.

---

## 9. Error and edge behaviour (observed unless marked)

| event | behaviour |
|---|---|
| modem silent at startup | waits for `+EIND: 128` in 10 s `select()` slices, forever (`gsm0710muxd: wait for modem boot up`) |
| `/dev/ttyC0` open fails | `system-error: 'No such file or directory' (code: 2)`, `Could not open serial device and start muxer`, `shutdown_devices`, process exits **0** |
| frame with bad FCS | `Dropping frame: FCS doesn't match` / `Dropping frame: Corrupt! End flag not present and FCS mismatch.` then `update_buffer_dropping_frame`; the buffer is advanced past the dropped frame and parsing continues |
| length field larger than the maximum | `Dropping frame: Chnl_Num=%d,Corrupt! Length field indicated=%d. Max=%d allowed` |
| `OT`/`VT` frames | `Discard VT frame` |
| modem sends SABM on an already open DLC | channel gets UA again (`Received SABM even though channel %d was already closed` for the closed case) |
| modem sends DISC | `Logical channel %d closed` (line 2626), UA answered, `logical_channel_close()`: `close(channel->fd)`, `free()`, `unlink(link)`; then the per-channel reader sees the closed fd, logs `Appl. dropped connection ... Set to be reopened`, `setup_pty_interface()` runs again and the pty is re-created (`Restarted thread listening on %s`, line 3444). The teardown races with the reader thread, so the exact number of `unlink`/`symlink` calls in that window is not deterministic |
| modem sends UA for DISC | `UA to acknowledgde DISC on channel %d received`, `Channel Closed:ignore this UA frame for channel=%d` |
| modem sends DM | `DM received, so the channel %d was already closed` |
| control channel could not be opened | `Couldn't open control channel.->Terminating` |
| write to the modem returns `EAGAIN`/short | `Couldn't write the whole prefix/data/postfix to the serial port for the virtual port %d. Wrote only %d bytes`; the remainder is **not** retried, the frame is lost |
| write to the modem returns `ETXTBSY`/`ENODEV` | `write to MD get ETXTBSY/ENODEV (%d), drop data (%d)` and `property_set("ril.mux.ee.md1","1")` (asks init to restart the modem) |
| write to a pty returns `EAGAIN` | data is cached and `retry_write_pty_thread` is started for that channel (`Could not create thread retry pty write thread for channel=%d`) |
| pty read returns `EIO` (all slave fds closed) | `Appl. dropped connection, device %s shutting down. Set to be reopened`, the channel pty is torn down and re-created (`setup_pty_interface` runs again, logged at line 1020) — no DISC is sent to the modem |
| `+EIND: 128` arrives late | matched by `strstr` on whatever is buffered |
| `advanced` mode (`-m advanced`) | switches `write_frame` to the `0x2d14` path and `extract_frames` to `gsm0710_advanced_buffer_get_frame`: two-octet length, per-frame `FCS` over header+data verified, `0x7e`/`0x7d` byte stuffing (`FUN_00002040` builds the escape table). **Not implemented in the replacement and not tested**; the rc line uses `basic`. Details beyond the above were not reverse engineered. |

---

## 10. What the replacement implements

`src/gsm0710muxd/` re-implements, in plain C99:

* the command line of section 2 including the quirks (`-n` → 12, `-s` accepted and
  ignored, `-d` inverted default, usage text and defaults identical, `exit(0)` on bad
  options), the log level, `-o`, and the signal set;
* `ccci_get_node_name()` from `/sys/kernel/ccci/version` (section 3) and the
  `ril.mux.ee.md1` write;
* the serial open/`fcntl` sequence of section 4 (no termios on the modem fd);
* the handshake of section 5, byte for byte, including the 10 s slices, the
  old-modem `sleep(1)` and `AT+CMUX=0,0,5,<f>`;
* `basic`-mode framing of section 6.1/6.2/6.3: F9 delimiters, mandatory length octet,
  header-only FCS, control octets, DLC-0 commands, MSC flow control, the 512-byte
  per-frame cap, and the `write_frame` three-write pattern;
* the channel table and pty creation of section 7 (same names, same order, same
  `chown 1001:1001`/`chmod 0660`/`unlink`/`symlink`, same termios on the master);
* one `select()` loop replacing the blob's threads, with the same externally visible
  behaviour (pty read, modem read, retry-on-`EAGAIN` buffering, pty reopen on `EIO`);
* the `ctl.stop ril-daemon` / `ctl.start ril-daemon-mtk` switch after the setup completes.

Deviations from the blob that are deliberate and visible in the code:

* the pty master is opened with `O_NONBLOCK` and short writes are cached in a per-channel
  buffer that is flushed when the fd becomes writable. The blob leaves the master blocking
  and falls back to a retry thread; a single-threaded loop cannot block on an fd that rild
  stopped reading;
* one `select()` loop instead of five kinds of threads, so the interleaving of a modem
  frame and a pty frame can differ where the blob's threads race (the DISC teardown is the
  only place the differential test shows this).

Deliberately not implemented: `advanced` mode (see section 9), the watchdog/ping timers
(`-t`, `-p`), the SIGALRM force-assert reporting, the MD2/dual-talk *second* mux instance
(the 12-channel table is created regardless, as the blob does), and the dead
`/dev/socket/qemud` path. The argument values are still parsed and the usage text still
prints them, so the command line stays compatible.



# Part VI: ccci_fsd



# ccci_fsd — modem file-system proxy on the CT07

Closed blob: `bin/ccci_fsd`, 96984 bytes, stripped, 32-bit **ARM** (not Thumb),
Android 6.0 build (`ccci_fsd(0)`..`ccci_fsd(5)` are its log tags). Started by
init as `/system/bin/ccci_fsd 0`
(`rootdir/init.modem.rc:50`), user `radio`, group
`radio system`.

Addresses are file virtual addresses in the blob (its PT_LOAD starts at 0x0).
Evidence tags: **[D]** disassembly, **[T]** differential test in
`tests/ccci_fsd/`, **[K]** kernel source, **[G]** guess.

## 1. Interface

* `argv[1]` is the modem index as in the rc line: `0` for MD1. Verified
  consequences [T]: `md 0 -> /data/nvram/md`, `md 1 -> /data/nvram/md2`,
  `md 2 -> /data/nvram/md3` (strings at 0x13ac8/0x13b14/0x13b60), with the same
  suffix on `/protect_f/` and `/protect_s/`. `argc != 2` logs
  `[Warning]Parameter number not correct,use old version!` [D 0x11c0].
* Exit status: 255 after `Invalid md sys id(%d)!` [D 0x13c50]; otherwise it runs
  forever, re-opening the device after a one-second sleep when the link drops.
* Logging: `__android_log_print` with tags `ccci_fsd(0)`..`ccci_fsd(5)`; on a
  machine with no logd the text is invisible unless `__android_log_print` is
  interposed, which is how the messages quoted here were read [T].

## 2. Two transports, chosen by `/sys/kernel/ccci/version`

`FUN_00005d48` opens `/sys/kernel/ccci/version`, reads two bytes and returns
`buf[0] - '0'`; if the open fails it returns **1** [D 0x5d60-0x5d90]. `main`
then:

* version <= 2 → the **dual_ccci** path at 0x1c28: `ioctl(fd, 0x4b01)` and the
  slot arithmetic around a base it filled with `mmap()` of `/dev/ccci_fs`
  (0x1a9c, length `0x14014` = 81940, `MAP_SHARED`, result stored at
  `[global+0xe20]` with **no error check**).
* version 3, 4 or 5 → the **ECCCI** path at 0x12ac: `malloc(0x14154)` for five
  16384-byte slots plus headers, `read(fd, buf, 3476)` per frame (0x15cc) and
  `write()` per reply.

The two interfaces are `drivers/misc/mediatek/dual_ccci/ccci_fs_main.c`
(`ccci_fs.h`: `CCCI_FS_IOCTL_GET_INDEX _IO('K',1)` = 0x4b01,
`CCCI_FS_IOCTL_SEND _IOR('K',2)` = 0x80044b02,
`CCCI_FS_SMEM_SIZE (4+16384)*5 = 81940`) and
`drivers/misc/mediatek/eccci/port_char.c` (`char_dev_fops`: read/write/ioctl,
**no `mmap`**, no `'K'` request) [K].

**What this phone has.** The kernel's `ccci_util` registers the common
`/sys/kernel/ccci` group (`ccci_util_lib_sys.c:618`, `ccci_default_attrs`
:560-568) including `version`, whose show function returns `"%d\n"` of
`ccci_port_ver = 3` (`ccci_util_lib_sys.c:150-161`). The blob therefore takes the
ECCCI path (version 3) on the phone. The `v1` case in `tests/ccci_fsd/run.py`
removes the node as a counterfactual: then the blob takes the version-1 path,
`mmap()` of the non-mappable char device returns an error pointer that is never
checked, and it dies with SIGSEGV after answering 0 of 64 requests. `dual_ccci`
is not built for mt6735 (its Makefile descends into a non-existent
`dual_ccci/$(CONFIG_MTK_PLATFORM)/`, while `eccci/mt6735/` exists) [K].

**Consequence for us:** the replacement implements the ECCCI transport only;
the differential test supplies `version = "3\n"` so that the blob speaks the
same transport as the phone.

## 3. Boot gates, in the order the blob does them

1. Read `/sys/kernel/ccci/version` (see §2) [D]/[T].
2. `mkdir` `/data/nvram`, `/data/nvram/md_cmn` and the partition root; the
   strings and the `STAT`/`MKDIR` calls are visible in the fixture journal [T].
3. **Open `/dev/ccci_fs`** with `O_RDWR`, retrying 600 times with a 10 ms sleep
   [D 0x1260-0x1294]; the kernel logs `port ccci_fs open with flag 20002 by
   ccci_fsd` (`port_char.c:86`), and on the phone that happens 2 s before
   `ccci_mdinit` opens its monitor port (`stock-blobs.dmesg.txt` 12.793 vs
   14.880) [K].
4. Poll `mtk.mdN.status` every 100 ms while it has no value or still reads
   `init` [D 0x1360-0x1388, `strcmp` with the string at 0x13cb0 = `"init"`].
   This is the gate the daemon opens on, so it has to be the port that is open
   first: the status only reaches `ready` after the modem's boot handshake, and
   that handshake needs this daemon to serve file requests. Waiting for
   `ready` before opening the port deadlocks the modem — that is what the open
   stack did (`NOTES-mdboot.md` §2) [K `port_kernel.c:483-505`].
5. Open `/dev/otp`; when it opens, one ioctl `0x40046b01` with a buffer holding
   `"ccci"` follows [D 0x139c, 0x13e0]. Nothing in this daemon may write fuses.
6. Install signal handlers for SIGHUP/PIPE/INT/USR1/USR2/TERM/ALRM; the
   SIGKILL attempt at 0x1430 fails and logs `can't catch SIGKILL` [D]/[T].
7. Main loop [D 0x1508..0x15d0]: before each frame it reads `mtk.mdN.status`;
   `"bootup"` (0x13d70, `strncmp` 6) only sets a flag, `"ready"` (0x13d78,
   `strncmp` 5 at 0x1cf0) clears three state words, and the frame is read
   (`read(fd, buf, 0xd94)` at 0x15cc) and answered either way. The status is
   therefore *not* what decides whether a frame is served.
8. Per request: `acquire_wake_lock(1, "ccci_fsd")`, answer, release [D]/[T].

## 4. The protocol

`PROTOCOL.md` in `src/ccci_fsd/` has the frame layout, the segment encoding, the
reply-header rules, the return codes and the operation table, all verified
against this blob. The strings that name the operations are in `.rodata`
(0x127bc `Open:`, 0x12820 `GetFreeHandle:`, 0x14184
`Main: [error]Unknow File Op ID (%d)`, and one per operation) [D].

Two operations reach outside the file tree:

* the OTP operations (0x101d..0x1020) write eFuses through `/dev/otp` **— our
  replacement never opens that device and answers the codes the blob produces
  when it cannot open it either** [T];
* `Restore` (0x1021) calls `NVM_RestoreFromBinRegion_OneFile` from
  `libnvram.so`; our replacement refuses it with the same code the blob returns
  in this environment [T].

### 4.1 The open mode word: three bits, decoded and verified

The mode word is translated by the blob's ARM open handler (`0x9d20..0x9d48`)
and is **not** one bit wide; the create/truncate bits are [D] + [T]:

```
mode 0                 -> O_RDWR
bit 0x10000            -> O_RDWR | O_CREAT
bit 0x20000            -> O_RDWR | O_CREAT | O_TRUNC  (overrides 0x10000)
bit 0x10000000         -> add O_NONBLOCK
other bits / any other non-zero mode -> O_RDONLY (plus O_NONBLOCK if that bit)
```

The third argument to `open()` is always `0660` (`0x1b0`), and the blob never
adds `O_CLOEXEC`. `tests/ccci_fsd/run.py` now runs the full matrix
`0..9, 16, 32, 0x10000, 0x10001, 0x20000, 0x20001, 0x30000, 0x10000000,
0x10010000, 0x20010000` against existing 16-byte files and missing names for
both daemons, compares every reply and the tree byte for byte, and separately
checks that the modes without a create bit leave files intact. The replacement
implements the same translation (`src/ccci_fsd/ccci_fsd.c`, `op_open`), and
maps open errors with the stock errno table (`0x142a0`): `ENOENT` -> -9,
`EACCES` -> -16, `EMFILE` -> -5, every other errno -> -18.

This matters on the phone: a modem open with bit `0x20000` would truncate
`NVD_DATA`/`NVD_IMEI`, and the blob does that by design. Matching the blob is
the contract.

### 4.2 Item access (0x1022): the modem's NVRAM item read

This is the operation that stopped the open stack on the phone: the daemon
answered `-2`, the modem got no item data, and it asserted in its own
`ccci_fs.c:1180` about 90 s later (`NOTES-mdboot.md` §8). 905 of the 1066
requests a whole boot makes are this operation, so it is the most used one.

The request is the DOS path plus a **40-byte descriptor**; the reply is four
segments. Both are [D] from `0x312c..0x32dc` (the handler and its reply
builder, reached from the jump table entry 33 at `0x1d44+33*4`) and [T] from the
phone's two traces, where every reply of this operation is byte identical
between the two runs except for the file contents.

```
descriptor (+0 bytes from the segment start)
  +0   u32  operation flags: 1 open, 2 size, 4 seek, 8 read, 16 close
  +4   u32  modem-side value (0x700/0x100 seen), unused by the daemon
  +8   u32  unused
  +12  u32  unused
  +16  u32  a modem memory pointer, unused
  +20  u32  byte offset for the seek
  +24  u32  unused
  +28  u32  unused (1 seen)
  +32  u32  byte count for the read
  +36  u32  a modem memory pointer, unused

reply segments
  0    8 bytes: { u32 flags, u32 0 } on success, { u32 0, u32 code } on failure
  1    u32 file size, 0 when the flags do not ask for it
  2    u32 bytes read, 0 when the flags do not ask for it
  3    that many bytes of the file
```

* The modem sends `0x1f` (open, size, seek, read, close) for a read and `0x13`
  (open, size, close) to learn a size; the blob names the steps in its log
  strings `cmpt_Read, miss read flag` (`0x13ffc`) and `cmpt_Read, miss close
  flag` (`0x13fe0`), which is where the bit meanings come from.
* Every request opens the file `O_RDONLY`, `fstat()`s it, `lseek()`s to the
  offset, reads, and closes it again (the `fsd-stock` trace shows exactly that
  per request), so there is no handle and the offset is absolute.
* Failure codes, measured against the blob in `tests/ccci_fsd` case `items`:
  missing file `-9`, a path that is a directory `-18`, a descriptor without the
  close bit `-18`, a drive letter that is not Z/X/Y/W/V `-19`. A read at or past
  the end answers the size with 0 bytes, and a length longer than the rest of
  the file answers what is there.
* The blob caps the read at its 16432-byte message buffer; our daemon caps it at
  the largest segment that fits a 3472-byte frame (`FS_ITEM_MAX_DATA`). No
  request on this phone asks for more than 3072 bytes, and the largest item the
  modem reads (4088 bytes) comes in two requests.

Everything above is compared, byte for byte, against the stock daemon by case
`items` and case `items-cip` in `tests/ccci_fsd/run.py`, on file sizes taken
from the phone trace and synthetic contents.

### 4.3 The DSP image name comes from the kernel, not from the modem

A `W:` path does not name a file. The stock daemon asks the kernel for the modem
image postfix (`CCCI_IOC_GET_EXT_MD_POST_FIX`, `0x80044322`) and opens
`<W: root>/dsp_<postfix>.bin` instead of the name in the request: the phone's
trace shows the request `W:\dsp_5_wl_n.bin` answered by an open of
`/system/etc/firmware/dsp_1_lwg_n.bin` right after that ioctl, and the kernel
builds the postfix string as `"<md id + 1>_<type>_n"`
(`ccci_util_lib_load_img.c:936`). If the file is not there the blob tries the
same name under `/custom/etc/firmware` (`DSP image %s not exist, try CIP path
%s`, rodata `0x12ef0`; string `0x12f1c`).

Only the two operations that open a file do this: `attributes` and `find` use
the plain translation (measured: `attributes W:\` stats `/system/etc/firmware`,
`attributes W:\dsp_5_wl_n.bin` stats `/system/etc/firmware/dsp_5_wl_n.bin` and
answers `-9`). Our daemon implements the same rule in `fs_open_translate()` and
gives the modem's own name back when the kernel reports no postfix, instead of
formatting leftover stack bytes into a path the way the blob does.

## 5. Files

Modem paths are DOS style and are **UTF-16LE** strings in the frame [T]. Drive
letters map to partitions with no fallback: `Z:` → `/data/nvram/md`, `X:` →
`/protect_f/md`, `Y:` → `/protect_s/md`, `W:` → `/system/etc/firmware` (the DSP
image, §4.3) and `V:` → `/data/nvram/md_cmn` [T]. Everything before the drive letter
is a path inside that partition; `..` answers -16 and an unknown drive -19 [T].

Both separators (`\` and `/`) and a repeated separator are passed through as
they come. The modem asks for `X:\\ST33A004` and `Y:\\ST33B004` (two backslashes
after the drive, phone trace) and the vendor daemon opens
`/protect_f/md//ST33A004`, which the kernel resolves like the single-separator
name; it is a file access, not an error [T].

Files the modem asks for at boot (from `PROTOCOL.md` §6 and the `Z:\NVRAM\*`
strings in the modem image): `NVD_DATA`, `CALIBRAT`, `NVD_IMEI`, `NVD_CORE`,
`IMPORTNT`, `SWCHANGE`, `SWCHANGE.TXT`.

## 6. Threads

None. The daemon is single-threaded [D]: no `pthread_create` in its import
table, and the fixture journal shows every read/write on one descriptor.

## 7. What is unknown, and what would settle it

* **The two 8-byte time blocks in the 52-byte find record.** They change when the
  file's timestamp changes but the encoding is not DOS, FAT or a plain
  `time_t`; the harness masks them (`PROTOCOL.md` §5). Settled by dumping the
  structure from a debuggable guest, or by writing files with known timestamps
  on the phone and reading the replies.
* **The 84-byte disk-info layout** — only its size and its `statfs()` origin are
  known. Same as above.
* **The OTP replies when `/dev/otp` really opens**: everything we know about
  those four operations comes from a machine without that node. Our daemon never
  opens it, on purpose.
* **The `W:` drive name on a kernel without a postfix.** The stock daemon asks
  the kernel for the modem image postfix and opens `dsp_<postfix>.bin`; when
  the kernel answers nothing it formats leftover stack bytes into the name, so
  what it opens there is not reproducible. Our daemon then serves the path the
  modem sent (§4.3).
* **The `fs_ops` word** that the dual_ccci transport puts in front of each
  buffer: the daemon writes `0xffff` into its low half in that path (verified
  with a dual-CCCI fixture). It does not exist in
  the ECCCI transport, which is the one this phone uses.



# CCCI file system proxy protocol

This is the wire format the MD1 modem uses to ask the application processor for
files. It was recovered from the vendor driver
(`drivers/misc/mediatek/eccci/port_char.c`, `ccci_bm.h`, `port_cfg.c`), from the
*dual* CCCI file-system driver (`drivers/misc/mediatek/dual_ccci/ccci_fs_main.c`,
`include/ccci_fs.h`) and from the closed daemon `/system/bin/ccci_fsd`
(`md_fsd Ver:v2.02`) by disassembly, and every rule marked *verified* below was
confirmed by running that daemon and this one on the same request frames
(`tests/ccci_fsd/`, whose log is committed).

Everything below is the payload of the CCCI logical channel pair `CCCI_FS_RX`
(14) / `CCCI_FS_TX` (15), carried on CLDMA queue 1.

## 0. Two transports, one payload

The vendor daemon speaks whichever of two kernel interfaces
`/sys/kernel/ccci/version` selects (`FUN_00005d48` reads the node and returns 1
when it is absent):

| version | interface | daemon behaviour |
|---|---|---|
| 1, 2 | **dual_ccci** `ccci_fs`: `mmap()` 81940 bytes of `/dev/ccci_fs` (5 buffers of `{ u32 fs_ops; u8 buf[16384]; }`), `ioctl(0x4b01)` returns the index of a pending request, `ioctl(0x80044b02)` sends `{ length, index }` | request payload sits at `buffer[index] + 4`, replies are written there and announced with SEND |
| 3, 4, 5 | **ECCCI** `port_char.c`: one frame per `read()`/`write()` on `/dev/ccci_fs`, no `mmap`, no `'K'` ioctl | normal read/write |

This kernel has the `ccci_util` sysfs group (`ccci_util_lib_sys.c:618`) and
`version` returns `"3\n"` (`:150-161`), which selects the ECCCI transport. The
`v1` case in `tests/ccci_fsd/run.py` removes the node as a counterfactual to
show the blob's fallback: `mmap()` of the non-mappable char device returns an
unchecked error pointer and the blob dies before answering a request. Our daemon implements the
ECCCI transport only, because that is the one this kernel has.

The payload is the same in both: in the dual variant the 16 bytes described in
§1 are part of the buffer content, and the driver synthesises the
`struct ccci_header` fields from the message it sends.

## 1. Frame layout

Each `read()` from `/dev/ccci_fs` returns one *frame*:

```
struct fs_frame {
    __le32 hdr0;      /* +0    echo of the request header, bit 31 = "more" */
    __le32 length;    /* +4    total frame length in bytes, 20 + body      */
    __le32 hdr8;      /* +8    request header word, echoed + 1 in a reply  */
    __le32 index;     /* +12   buffer slot 0..4, echoed                    */
    __le32 op;        /* +16   operation code, 0x1001..0x1022              */
    __le32 count;     /* +20   number of segments that follow              */
    /* +24: count segments, each { __le32 len; u8 data[len] padded to 4 }   */
};
```

A frame is at most **3492 bytes**: `CCCI_MTU` 3472 bytes of payload after the
16-byte header and the four-byte op word (`port_char.c:413-420`,
`ccci_bm.h:9-15`). The modem's longest frame in the phone trace is 3476 bytes,
i.e. 3456 bytes of payload. A message whose body is longer is split over
several frames: every frame but the last has bit 31 of `hdr0` set, and **every
frame repeats the 16-byte header and the op word**, so the count word and the
segments of frame *n* start at offset 20 of that frame. `hdr8` is *not* the
same in all frames: the modem increments it per frame (phone trace: the
16256-byte write of `CALIBRAT/EL08_000` arrives as five frames with `hdr8`
`0x02c4000e`, `0x02c5000e`, `0x02c6000e`, `0x02c7000e`, `0x02c8000e`), and the
reply echoes the **last** frame's word plus one. The largest body the vendor
daemon accepts is 16432 bytes.

The reply repeats the request's four header words with three rules:

* `hdr0` is echoed with bit 31 cleared;
* `length` is recomputed;
* **`hdr8` is echoed plus one** (a request with `hdr8` 0 answers 1, 2 answers
  3, both verified);
* `index` is echoed unchanged;
* **the op word is the request op OR `0xffff0000`** (0x1016 answers
  `0xffff1016`).

Verified for a five-frame message: request `hdr8` `0x02c8000e` answers
`0x02c8000f`, and the 16256 bytes the vendor daemon wrote to the file are the
payloads of the five frames one after another (test case `write`).

Segment padding is *not* part of a segment: the vendor daemon leaves whatever
was in its buffer there, so a comparison must ignore those bytes.

## 2. Segments

All arguments and results travel as segments: a little-endian `__le32` length
followed by that many bytes, padded to four. Integer arguments are a segment of
length 4 holding the value — a bare word is *not* accepted (feeding one to the
vendor daemon makes it read the length field as the value).

**Path strings are UTF-16LE**, terminated with a two-byte NUL whose length is
included in the segment length. Verified: an ASCII path makes the vendor daemon
answer `-ENODEV` and log every second byte of the name. Nothing above U+00FF is
accepted by our daemon, which refuses such a name instead of truncating it to
its low byte the way the vendor daemon does.

The **first segment of a reply is always a `__le32` result**, and the codes are
the vendor daemon's own, not `-errno`. Verified by feeding both daemons failing
requests:

| code | when |
|---|---|
| `0` | success |
| `-2` | operation not implemented (`0x1018`, move with flag 0, unknown op, get drive) |
| `-4` | get-cluster-size: answered for every path, existing or not |
| `-6` | find-next explained in §2 |
| `-9` | path or file does not exist |
| `-10` | handle not open, or not a file handle where a file is needed |
| `-12` | OTP operation with no `/dev/otp` |
| `-16` | path contains `..` |
| `-18` | operation refused: create/remove a directory that exists/ is not empty, write on a read-only handle |
| `-19` | drive letter not `Z:`, `X:` or `Y:` |
| `-1` | OTP 0x101d, and the "written" field of a failed write |

Handles are **1-based and reused**: the first open answers 1, the next 2, and
closing 1 frees the number for the next open.

The operations whose answers carry data put the code first and the data after
it:

| op | reply segments |
|---|---|
| 0x1001 open | `code` = handle |
| 0x1002 seek | new offset |
| 0x1003 read | `code`, bytes read, the data |
| 0x1004 write | `code`, bytes written (`-1` on failure) |
| 0x1005 close | `code` |
| 0x1009 get file size | `code`, size |
| 0x100a get folder size | bytes used below the directory |
| 0x100c move | `code`; only flag 1 moves, everything else is `-2` |
| 0x100d count | `0` for every directory checked, including a populated one |
| 0x100e get disk info | `code`, 84 bytes (layout unknown, §5) |
| 0x1010 get attributes | `0x10` for a directory, `0` for a file, `-9` if missing |
| 0x1011 open-out | `code` = handle, 8 zero bytes |
| 0x1012 find first | `1`, 52-byte record, empty segment |
| 0x1013 find next | `0` with a record, `-6` when the directory ends |
| 0x1014 find close | `code` |
| 0x1015, 0x1019, 0x101c | `0` |
| 0x1016 | `1` |
| 0x1022 item access | `{ flags, 0 }` (or `{ 0, code }` on failure), file size, bytes read, the data (§4.2) |
| 0x1017 | no segments at all |
| 0x101b get cluster size | `-4`, see above |

## 3. Path translation and where the files come from

The modem addresses files with DOS style paths. Observations from the modem
image (`strings fw/modem_1_lwg_n.img`):

```
Z:\NVRAM\NVD_DATA
Z:\NVRAM\NVD_CORE
Z:\NVRAM\NVD_IMEI
Z:\NVRAM\CALIBRAT
Z:\NVRAM\IMPORTNT
Z:\NVRAM\SWCHANGE
Z:\NVRAM\SWCHANGE.TXT
Z:\%s%02X%02X%02X%02X.log        (modem log file names)
W:\dsp_5_wl_n.bin                (DSP image on other chips)
```

The daemon maps drive letters to partitions (verified in `tests/ccci_fsd`):

```
Z:\NVRAM\NVD_DATA   ->  /data/nvram/md/NVRAM/NVD_DATA     (writable)
X:\NVRAM\NVD_IMEI   ->  /protect_f/md/NVRAM/NVD_IMEI       (factory copy)
Y:\...              ->  /protect_s/md/...                  (second copy)
W:\dsp_5_wl_n.bin   ->  /system/etc/firmware/dsp_<postfix>.bin  (DSP image, §4.2)
V:\...              ->  /data/nvram/md_cmn/...             (common tree)
```

The five letters and their order come from the stock daemon's lookup at
`0x7934` (`cmp #0x5a, #0x58, #0x59, #0x57, #0x56`, jumping to the table entries
0..4 of `.data:0x18280`) and from its per-MD tables (`.data:0x18280` for MD1,
`:0x18320` for MD2, `:0x183c0` for MD3; entry 3 is `/system/etc/firmware` and
entry 4 `/data/nvram/md_cmn` in every one). Only the three roots ending in
`/md` take the MD suffix (`2`, `3`); the other two are the same for every MD.

* the drive letter is upper case and must be one of those five: `z:` and `C:`
  both answer `-19`;
* backslashes become slashes and the name is used **as sent** — there is no
  case folding (a name that only exists in lower case is not found);
* there is **no fallback** from one partition to another: `Z:\x` is answered
  from `/data/nvram/md/x` or not at all;
* a path with `..` answers `-16`, the vendor daemon's
  `Error, can't use relative path for security`;
* the daemon creates `/data/nvram`, `/data/nvram/md_cmn` and its own partition
  root at start-up (`mkdir 0770`) and nothing else.

On top of the vendor behaviour our daemon refuses any **symbolic link** below
the partition root (`-18`), because the vendor daemon follows them: a link
planted in nvdata makes it serve any file on the phone. Case `safety` in the
harness measures both.

### Copying the NVRAM off the phone

The modem data lives in three partitions on the CT07 (MT6737T, the same layout
as other MT6735 family devices):

| partition | Android mount | content |
|---|---|---|
| `nvdata` | `/data/nvram` | writable MD NVRAM, `md/NVRAM/*` |
| `protect_f` | `/protect_f` | read-only factory copy, `md/NVRAM/*` |
| `protect_s` | `/protect_s` | second factory copy on some units |

`/data/nvram/md/NVRAM` holds the `NVD_DATA`, `NVD_CORE`, `NVD_IMEI`,
`CALIBRAT`, `IMPORTNT` and `SWCHANGE*` files the modem asks for, and
`/data/nvram/md_cmn` the common (IMEI/model) part. Note that `NVD_DATA` alone
is typically 1-4 MB and contains the RF calibration of this individual phone;
`CALIBRAT` and `NVD_IMEI` are what makes it register and identify itself, so
copy them before flashing anything.

From a running Android with `adb root`:

```
adb root
adb pull /data/nvram/md      nvram-writable
adb pull /protect_f/md       nvram-factory
```

From TWRP (no Android running, works on a locked-but-unlocked device too):

```
adb shell dd if=/dev/block/by-name/nvdata   of=/tmp/nvdata.img
adb shell dd if=/dev/block/by-name/protect_f of=/tmp/protect_f.img
adb pull /tmp/nvdata.img . && adb pull /tmp/protect_f.img .
mkdir -p nvram-writable nvram-factory
sudo mount -o loop,ro nvdata.img   nvram-writable
sudo mount -o loop,ro protect_f.img nvram-factory
```

Then, on the device that runs mainline:

```
mkdir -p /var/lib/nvram /var/lib/nvram-ro
cp -a nvram-writable/md/.  /var/lib/nvram/
cp -a nvram-factory/md/.   /var/lib/nvram-ro/
chmod -R u+w /var/lib/nvram
```

`nvram-writable/md/.` is the thing that becomes drive `Z:`, i.e. after the copy
`/var/lib/nvram/NVRAM/NVD_DATA` must exist. Copying the directory
*contents* (`/.`) rather than the directory itself matters.

Because the modem writes into `NVD_DATA` on every registration, keep a pristine
copy: when a mainline experiment corrupts the NVRAM, restore it from
`/var/lib/nvram-ro` (or from a tarball) instead of from the phone.

## 4. Open modes — three bits, decoded and verified

The mode word is translated by the blob's ARM open handler (`0x9d20..0x9d48`):

```
mode 0             -> open(path, O_RDWR)
bit 0x10000        -> O_RDWR | O_CREAT
bit 0x20000        -> O_RDWR | O_CREAT | O_TRUNC (overrides 0x10000)
bit 0x10000000     -> add O_NONBLOCK
other non-zero     -> O_RDONLY (plus O_NONBLOCK if that bit)
```

The create mode argument is `0660` (`0x1b0`); `O_CLOEXEC` is not added. The
tests cover the full matrix `0..9, 16, 32, 0x10000..0x30000, 0x10000000,
0x10010000, 0x20010000` on existing and missing names against the stock
daemon, compare replies and the final tree byte for byte, and check the modes
without a create bit leave a 16-byte file intact. Error mapping uses the
blob's errno table: `ENOENT -> -9`, `EACCES -> -16`, `EMFILE -> -5`, every
other errno `-> -18`.

## 5. Blobs whose layout is only partly known

Two replies carry binary blobs. Their sizes are exact, their field layout is
not, and the differential harness compares everything except the bytes named
here (`declared_mask()` in `run.py`):

* **find record, 52 bytes** (ops 0x1012/0x1013): offsets 0..11 zero, two
  identical 8-byte blocks at 12 and 20 that change when the file's timestamp
  changes, the file's size at 28, the rest zero. A directory is never listed:
  the blob answers only the regular files of the searched directory, which is
  measured by the `session` case (its NVRAM tree holds two subdirectories). The encoding of the two time
  blocks is *not* decoded: our daemon writes a DOS date/time there and the
  harness masks bytes 12..27. When a directory is exhausted the vendor daemon
  answers `-6` and repeats whatever was in its buffer, so that record is masked
  as well.
* **disk info, 84 bytes** (op 0x100e): the vendor daemon builds it from
  `statfs()`; its field order is unknown, so the harness compares only the
  length and the return code, and our daemon fills the fields it needs.
* **OTP length query** (0x101f) answers a 4-byte word from uninitialised
  memory; masked.

What would settle them: a phone, or a qemu-system build with a gdbstub, to dump
the structures the vendor daemon builds.

## 6. What the modem asks for at boot

Unchanged from the previous revision (it comes from the modem image strings,
not from a daemon run): `Z:\NVRAM\NVD_DATA`, `CALIBRAT`, `NVD_IMEI`,
`NVD_CORE`, `IMPORTNT`, `SWCHANGE`, `SWCHANGE.TXT`.

## 7. Error handling worth knowing

* The modem retries an operation when the reply is missing, so a daemon that
  dies mid-request leaves it waiting.
* `-ENODEV` from `/dev/ccci_fs` means the link is not up yet (the modem is
  gated, booting or being reset). Both daemons retry instead of exiting.
* The daemon takes a wake lock (`"ccci_fsd"`) around every request.

## 8. Testing without a phone

`tests/ccci_fsd/run.py` runs the vendor daemon and ours on the same request
frames in the same fake world; `tests/HARNESS.md` explains the fixture and
test output is the committed result.

