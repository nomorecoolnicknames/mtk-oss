# Why the modem asserts with the open stack

Status note first, because it bounds everything below: **there is no phone here.**
Everything in this file is either a line from the two runs' logs (`stock-blobs.*`,
`oss.*`), an instruction in a stock blob, or a line in the phone's kernel source.
Nothing was observed on hardware. Where an answer is not in any of those three it
says *unknown* and what would settle it.

Short version:

* The AP never serves `/dev/ccci_fs` with the open stack: `ccci_fsd` blocks before
  its `open()` waiting for `mtk.md1.status=ready`, and `ready` is only published
  *after* the modem's boot handshake. The handshake needs the file service. The
  daemon deadlocks itself, and the modem, which asks for files while it boots,
  asserts ~67 s later.
* The AP also hands the modem the boot time as its **time zone**
  (`Feature6[2] = 0x6b254bd5` in the open run, `0` in the stock run). That is a
  second, independent deviation in bytes the modem reads at boot.

The `ioctl 0x4040432f failed, errno=25` line that is easiest to notice is
**not** the fault; section 4 shows the stock blob issues the same request, gets
the same `-ENOTTY`, and discards the result.

---

## 1. The two runs, side by side

Both logs are from the same phone and the same kernel. `[md1]`-tagged dmesg
lines, in order, with repeats collapsed. Only the differences are shown.

```
stock-blobs.dmesg.txt                              oss.dmesg.txt
  12.793  port ccci_fs open with flag 20002          (no such line at all)
          by ccci_fsd
  14.880  port ccci_monitor open ... ccci_mdinit    14.923  same
  15.072  CCCI_IOC_GET_MD_SBP_CFG: get config           (missing)
          sbp code:0!
  15.084  CCCI_IOC_SIM_SWITCH_TYPE sim type(0x0)     14.945  same
  15.084  CCCI_IOC_UPDATE_SIM_SLOT_CFG s0:0 s1:1     14.945  same
  15.084  port ccci_ipc_5 open ... ccci_mdinit       14.945  same
  15.084  CCCI_IPC_UPDATE_TIMEZONE keep 0x0           14.945  keep 0x6b254bd5   <-- (A)
  15.099  ccci core boot md1, md_state=1             14.945  same
  15.812  cldma_start from boot_md_store             15.629  same
  15.879  control message 0x0,0x5555FFFF             15.694  same
  15.879  get old handshake message                  15.694  same
  15.880  Feature6 0x6b25242a 0x0 0x0 0x0            15.702  Feature6 0x6b254bd6 0x0 0x6b254bd5 0x0  <-- (A)
  16.048  ch=15 qno=1 free slot 0, CLDMA_AP_L2TIMR0   (nothing: no FS traffic)  <-- (B)
          =0xff00ff02   (~20 lines, ch 15 = CCCI_FS_TX)
  16.365  control message 0x0,0x0                    (never)
  16.365  pmicwrap_md_adc_sta2 / md_initflow ...      (never)
  16.365  Update time(R)/(A)/Update success           (never)
  16.402  MD state 2, 3                               MD state stays 2
  19.000  port ttyC0 open ... gsm0710muxd             (never: muxd is never started)
  82.5    -                                           MD exception HIF 0..5, cldma_stop
 123.6    -                                           exception type(5):ASSERT
                                                      filename = cldmacore_ccci.c
                                                      line = 443
```

Two differences matter: **(A)** the value the AP puts in the modem's boot-time
record, **(B)** whether the file service answers at all. `Feature2` (a random
seed, `modem_cldma.c:3172`) also differs, which is expected and harmless.

After the assert the open run resets and re-boots the modem (123.6 s) and the log
cut ends there; it never starts `gsm0710muxd` or `rild`, which is what
`init.ct07.rc:90` gates on `mtk.md1.status=ready`.

## 2. Root cause: `ccci_fsd` never opens the port

### 2.1 What the stock blob does

`bin/ccci_fsd` is ARM state (not Thumb), file addresses:

| # | what | evidence |
|---|------|----------|
| 1 | `open("/dev/ccci_fs", O_RDWR)`, 600 tries, 10 ms apart | [D] loop at `0x1270..0x1294`; string built on the stack at `0x121c` from the 13-byte table at `0x120c`; `usleep(10000)` = `movw r0,#0x2710` at `0x1278` |
| 2 | `snprintf(prop, 32, "mtk.md%d.status", md+1)` | [D] `0x1334` (literal `0x2064` -> `0x12964` = "%d.status" tail), `0x134c` `snprintf` |
| 3 | `while (property_get(prop,val,"") <= 0 \|\| !strcmp(val,"init")) usleep(100000);` | [D] `0x1360..0x1388`: `blx property_get@plt` (`0x1064`), `ble` back to the sleep, `strcmp(val, sl)` with `sl = 0x134c + *(0x2064-adjacent literal) = 0x13cb0` = `"init"` (strings `0x13cb0`), `beq` back to the sleep; `usleep(100000)` = `movw r0,#0x86a0; movt r0,#1` at `0x1354` |
| 4 | then `open("/dev/otp")` and one ioctl on it; `0x40046b01` with a buffer holding `"ccci"` | [D] `0x139c`, `0x13e0` |
| 5 | main loop: read `mtk.md%d.status` before each frame, `strncmp(val,"bootup",6)` only sets a flag, `strncmp(val,"ready",5)` clears three words; the frame is then read and answered either way | [D] `0x1508..0x155c` (string `0x13d70` = `"bootup"`), `0x1cf0..0x1d24` (`0x13d78` = `"ready"`), read at `0x15cc` (`read(fd, buf, 0xd94)`), then back to `0x1508` |

So the port is opened **first** and the status gate is *"wait until the monitor
daemon has moved the status off `init`"* — not *"wait for `ready`"*. `ready` is
published by `ccci_mdinit` only after the modem's boot handshake (§3).
`init.ct07.rc`/SPEC §7 give the published order
`init -> init_done -> bootup -> starttime -> ready`.

### 2.2 What the open daemon does

`src/ccci_fsd/ccci_fsd.c`, before this change:

```c
wait_md_ready();            /* for (;;) until mtk.mdN.status == "ready"     */
for (i = 0; i < 600; i++) { fd = open(conf_dev, O_RDWR); ... }
```

`wait_md_ready()` (line 279) compares against `CCCI_FSD_STATUS_READY`, which is
`"ready"` (`platform/mt6735-k3.18/ccci_framework.h:93`), and it runs **before**
the open. The daemon therefore waits for a state that can only be reached after
the thing it is supposed to serve has happened. The kernel log proves it waited:
`port ccci_fs open` never appears in `oss.dmesg.txt`, while the stock run logs it
2 s before its `ccci_mdinit` even opens the monitor port.

The wrong order and the wrong predicate came from this repository's own SPEC,
Part VI §3 gates 4 and 5 ("poll `mtk.mdN.status` until it reads `ready`
(`strncmp(...,5)` at `0x1cf0`)", then "open `/dev/ccci_fs`"). `0x1cf0` is in the
main loop and compares `"ready"` with length 5 to clear state; it is not a boot
gate. Part VI §3 is corrected in this branch.

### 2.3 Why that stops the modem

* The kernel's FS port is `ccci_fs`, `CCCI_FS_TX/CCCI_FS_RX` = 15/14
  (`port_cfg.c:22`, `mt_ccci_common.h:501-502`) and only a user-space opener can
  answer it (`port_char.c:76-90`: one owner, `-EBUSY` for a second open).
* The modem sends its first boot message from shared memory at 15.879
  (`control message 0x0,0x5555FFFF` = `MD_INIT_START_BOOT`, `MD_INIT_CHK_ID`;
  `port_kernel.c:483-500` moves `boot_stage` 0 -> 1 and queues
  `CCCI_MD_MSG_BOOT_UP`). The second message, `MD_NORMAL_BOOT` (also `0x0`,
  `port_kernel.c:501`), moves 1 -> 2 and is what makes the modem `READY`.
* In the stock run the file exchange sits exactly between those two messages
  (16.048 s .. 16.28 s, then `MD_NORMAL_BOOT` at 16.365 s). With the open stack
  there is no exchange and no second message: the modem is stuck in the phase
  where it reads its files, and 67 s later its own CCCI core asserts
  (`exception type(5):ASSERT`, `filename = cldmacore_ccci.c`, `line = 443`,
  `para0..2 = 0`, `oss.dmesg.txt:874-879`).

*What the MD was waiting for inside `cldmacore_ccci.c:443` is unknown* — that
file is modem firmware, not in the tree. The evidence that it is the FS service
is the correlation above plus the fact that the AP-side stack is otherwise
event-identical (`§1`, and the runtime record the AP sends is byte-identical
apart from the two documented fields). Settling it would need the MD's
`cldmacore_ccci.c` around line 443, or a phone run with only the `ccci_fsd`
change applied.

## 3. Second deviation: the modem is told the epoch is its time zone

`ccci_mdinit`'s time server opens `/dev/ccci_ipc_5` and sends the initial time
zone before the modem is started (`src/ccci_mdinit/ccci_mdinit.c`,
`time_srv_init`). The kernel keeps the argument verbatim:

```c
case CCCI_IPC_UPDATE_TIMEZONE:                      /* port_ipc.c:180 */
        CCCI_INF_MSG(..., "CCCI_IPC_UPDATE_TIMEZONE keep 0x%x\n", arg);
        current_time_zone = (int)arg;               /* port_ipc.c:182 */
```

and puts it into the boot-time record the modem reads:

```c
runtime->feature_6_val[2] = current_time_zone;      /* modem_cldma.c:3178 */
```

The replacement passed `tv.tv_sec` there when `/data/ccci_cfg/timezone` did not
exist yet (`load_timezone()` fails on a phone that has not booted before), i.e.
1.79e9 as a "minutes west of UTC": `Feature6 0x6b254bd6 0x0 0x6b254bd5 0x0` in
`oss.dmesg.txt:96`, against `0x6b25242a 0x0 0x0 0x0` in
`stock-blobs.dmesg.txt:106`.

What the stock blob does in that branch is not a value at all:

```
0x9f94  cmp  r0,#0            ; load_timezone(&tz) < 0 ?
0x9f98  movs r0,#0
0x9f9a  add  r1,sp,#8
0x9f9c  blx  gettimeofday@plt ; gettimeofday(NULL, &tz2)  <- arguments swapped
0x9fa0  ldr  r0,[sp,#8]
0x9fa2  str  r0,[sp,#4]       ; tz = the stack word gettimeofday never wrote
0x9fac  movw r1,#0x5006
0x9fb0  blx  ioctl@plt
```

bionic ignores the second argument, so the blob sends whatever was on its stack;
on the phone that was `0` (`keep 0x0`). This is the same swapped-argument defect
SPEC Part IV already records for `CCCI_IPC_UPDATE_TIME`. The replacement cannot
and should not copy an uninitialised stack word, so it sends `0` — "no stored
time zone" — which is both what the phone's stock run sent and the only value
that is not a lie. This is a documented deliberate difference, not a silent one.

Whether the modem's assert has anything to do with this field is **unknown**;
it is a deviation in bytes it reads, and it is fixed because it is wrong, not
because it was shown to be the trigger.

## 4. Ruled out: `ioctl 0x4040432f failed, errno=25`

`0x4040432f` is `_IOW('C',47,unsigned char[64])`. This kernel has no request 47
on that port: `dev_char_ioctl`'s switch (`port_char.c:508-916`) ends in
`default: ret = -ENOTTY` (`port_char.c:913-915`), and `mt_ccci_common.h:328-377`
defines 0..43 and 45 but not 47.

The stock daemon issues the very same request: literal `0x4040432f` at file
offset `0x985c`, loaded by `ldr r1,[pc,#0x10]` at **`0x984a`**, inside the small
function at **`0x9820`**:

```
0x9820  memset(sp, 0, 0x40)          ; 64 zero bytes
0x9832  r0 = f(a0); str r0,[sp]      ; first word = the mdlog boot mode (2)
0x984a  r1 = 0x4040432f
0x984e  r2 = sp
0x9850  blx ioctl@plt                ; return value discarded
0x9854  movs r0,#0                   ; always returns 0
```

called from `0x9d18`, immediately before `CCCI_IOC_DO_START_MD` (`movw
r1,#0x430d` at `0x9d1e`) — the same place the replacement sends it. So the
kernel answers `-ENOTTY` for the stock blob too; the only difference was that
the replacement logged the failure (`ioctl ... failed, errno=25`) and the stock
throws the result away. The replacement now discards it the same way. The
64-byte argument matches as well: the stock's first word is `2`, ours is
`MDLOG_BOOT_DATA = 2` followed by zeros.

## 5. Ruled out: the missing `CCCI_IOC_GET_MD_SBP_CFG`

The stock run's first boot ioctl is `CCCI_IOC_GET_MD_SBP_CFG` (`0x40044329`,
literal at offset `0x8b60`, used by `ldr r1,[pc,#0x27c]` at `0x88e0` in the
function that starts at `0x87a4`); the replacement never sends it. On *this*
kernel that cannot change anything:

```c
case CCCI_IOC_GET_MD_SBP_CFG:                       /* port_char.c:840 */
        if (!md->sbp_code_default) {
                sbp_custom_value = CONFIG_MTK_MD_SBP_CUSTOM_VALUE;  /* or "" */
                kstrtouint(sbp_custom_value, 0, &md->sbp_code_default);
        }
        ret = put_user(md->sbp_code_default, arg);
```

* `CONFIG_MTK_MD_SBP_CUSTOM_VALUE` is not set for this kernel, so the source is
  `""`, `kstrtouint("")` fails with `-EINVAL`, `sbp_code_default` stays `0` and
  the ioctl returns `0` with `0` in the caller's word — exactly what the stock
  run logged (`get config sbp code:0!`).
* The only writer of `md->sbp_code` is `CCCI_IOC_SET_MD_SBP_CFG`
  (`port_char.c:875-882`). The stock blob has that request too
  (`0x40044328` at offset `0x8b64`, used at `0x8ac0`) but only issues it when the
  value it just read is `> 0` (`0x8a8c..0x8a90`: `ldr r0,[sp,#8]; cmp r0,#0;
  ble 0x8ac0`), and it is `0` here. No `SET` in the stock run's dmesg either.
* With `sbp_code == 0` and `md->config.load_type == 0`, `MISC_MD_SBP_SETTING` is
  left unset in the boot record (`modem_cldma.c:3148-3155`), so
  `SupportMask 0xaa24` and `Feature4 0x0 0x0 0x0 0x0` come out identical in both
  runs (`stock-blobs.dmesg.txt:93,98`, `oss.dmesg.txt:89,94`).

Adding the call would therefore add a `GET` the emulated stock blob does not
issue either (no scenario in `tests/ccci_mdinit` reaches it — its call is behind
a branch on `FUN_00005b14` at `0x8862` that the fixture does not enter), so the
replacement would diverge from the blob in the differential test while changing
nothing on the phone. It is left out deliberately and recorded here and in
SPEC Part IV. What would settle the stock's condition: the branch predicate at
`0x8862` decoded (it turns on the return value of `FUN_00005b14`, which logs a
`get md%d type in nvram(%d)`-shaped message).

## 6. What this branch changes

* `src/ccci_fsd/ccci_fsd.c`: open `/dev/ccci_fs` before any status wait, 600 x
  10 ms as the blob does; wait until `mtk.mdN.status` is set and is not `init`
  (the old `wait_md_ready()`, which waited for `ready` before the open, is
  gone); clear the handle table when the status reads `ready` before serving a
  frame, which is what the blob's `0x1cf0` block does.
* `src/ccci_mdinit/ccci_mdinit.c`: the initial `CCCI_IPC_UPDATE_TIMEZONE` sends
  the stored value or `0`, never the epoch; the mdlog boot-data request keeps
  the stock blob's argument and discards its answer without logging an error.
* `SPEC.md` Part VI §3 (boot gates) corrected to the blob's order; Part IV §2
  time-server and §4 deliberate-difference list updated.
* Tests: `tests/ccci_mdinit` answers `CCCI_IOC_GET_MD_SBP_CFG` like the kernel
  does, journals every request it rejects, and pins the fresh-boot time zone at
  `0`; `tests/ccci_fsd` gained a start-up-order case that fails with the old
  daemon (§7).

## 7. Verification, and what is still only read

Run (needs the phone's kernel source for the emulated-kernel checks):

```
source tools/emu/env.sh          # MTKOSS_TREE, MTKOSS_SYSROOT, MTKOSS_PLATFORM
export MTKOSS_KERNEL_SRC=/path/to/kernel-a64
components/ccci/tests/run.sh /tmp/out-ccci
```

* `tests/ccci_fsd` case `start-order` runs the stock daemon and the replacement
  with the status file at `init`, requires each to have opened `/dev/ccci_fs`
  before the status is allowed to advance (journal line
  `DEVPATH /dev/ccci_fs`), then flips it to `bootup` and requires one identical
  reply. The old daemon fails this case: it never opens the port.
* `tests/ccci_mdinit` case `20-fresh-boot` requires the replacement's first
  `CCCI_IPC_UPDATE_TIMEZONE` to carry `tz=0`; the old daemon sent the virtual
  clock (it failed this case).
* Still only read, never compared against hardware: that the modem then boots.
  `cldmacore_ccci.c:443` is firmware; the causal chain in §2.3 is a correlation
  of log lines plus kernel code, not an observation.

## 8. Round 2: the modem got the port, then asserted in its file system

The mdinit/fsd changes above went to the phone (mtk-oss main `27864b2`).
`/dev/ccci_fs` is now opened early and the time zone is 0, but the modem still
asserted, now in its file-system module: `exception type(5):ASSERT filename =
ccci_fs.c line = 1180`, about 90 s after boot.  Then the same image was booted
with only `ccci_fsd` swapped back to the stock binary — open `ccci_mdinit`,
`gsm0710muxd` and `ril` unchanged — and the modem came up
(`mtk.md1.status=ready`, the baseband version was read).  So the remaining fault
is in what the open daemon answers, not in when it starts.

Both runs were traced from process start (`strace -f -tt -x -s 70000`,
`read`/`write`/`ioctl`/`openat`/`lseek`/...).  What follows is derived from those
two traces, from the stock binary and from the kernel source; the traces
themselves stay out of the repository (they carry NVRAM contents), and no trace
byte is quoted here — frames are described by opcode, length and fields.

### 8.1 The first reply where the two daemons differ

The stock run answers **1066** request/reply pairs before the log ends; the open
run answers **12** and then the modem stops asking.

```
op        stock run   open run
0x1022        905          1     item access (see below)
0x1004         52          0     write
0x1001         31          1     open
0x1005         31          1     close
0x1009         29          0     get file size
0x1010          8          8     get attributes
0x1002          7          0     seek
0x1003          1          0     read
0x100e          1          1     get disk info
0x101c          1          0     op 0x101c
```

The first eleven pairs are identical in both runs, byte for byte: one disk info,
eight attribute queries, one open and one close of `Z:\NVRAM`.  Pair **12** is
the divergence, and it is the last thing the modem ever asked the open daemon:

```
request  op 0x1022, count 2
         segment 0: 54 bytes, "Z:\NVRAM\NVD_CORE\MT00A000" in UTF-16LE
         segment 1: 40 bytes: flags 0x1f, offset 0, length 0x24

stock reply  4 segments: {0x1f,0} | 108 | 36 | 36 bytes of the file
open reply   1 segment : -2   ("not implemented", the dispatcher default)
```

The stock daemon serves it by opening the file: the trace shows
`openat("/data/nvram/md/NVRAM/NVD_CORE/MT00A000", O_RDONLY)`, `fstat64` ->
`st_size=108`, `lseek`, `read(..., 36) = 36`, `close` for that request.  Our
daemon answered `-2` because op 0x1022 was not in its dispatcher, so the modem
never got the three 36-byte chunks of its own core item, kept asking nothing,
and asserted in its file system.

905 of the modem's 1066 requests are this operation, so it is not an edge case:
it is how this modem reads every NVRAM item at boot.

Why the earlier round did not catch it: with the old `ccci_fsd` the port was
never opened, so the modem's first 0x1022 never reached a daemon at all
(§2).  With the port open the request arrives, and an unimplemented opcode is
the next wall.

### 8.2 What op 0x1022 is, from the stock binary

Disassembling `bin/ccci_fsd` (ARM state, file addresses) gives the handler and
its request/reply shape:

| evidence | what it says |
|---|---|
| `0x1d28..0x1d40`: `sub lr, r3, #0x1000; sub sl, lr, #1; cmp sl, #33; addls pc, pc, sl, lsl #2` | the operation switch: op - 0x1001, 0..33, a jump table at `0x1d44` |
| entry 33 of that table -> `0x312c` | op 0x1022 has its own handler |
| `0x312c..0x317c`: two 16-byte copies and an 8-byte copy from segment 1 | the descriptor is 40 bytes and is read whole |
| `0x3188` `bl 0x5840` | path decode (the same helper the other ops use) |
| `0x31c4` `bl 0x9b38`, `0x3230` `cmp r4, #0; blt 0x55d0` | one helper does the file work and returns bytes read or a negative code |
| `0x55d0..0x5614` on the negative return: `str r4, [r8,#-560]` | the failure code goes into the reply |
| `0x3290..0x32dc`: four segments, `8` bytes, `4`, `4`, `[r8,#-532]` bytes | the reply is `{8-byte head}, size, count, data` |
| rodata `0x13fe0` `cmpt_Read, miss close flag`, `0x13ffc` `cmpt_Read, miss read flag`, `0x13f64` `cmpt_Read, open fail` | the handler is `cmpt_Read` and the descriptor's first word is a flag word with a "read" and a "close" bit |

The flag word is the bit per step of the sequence the blob logs, and the phone's
replies confirm it: `0x1f` = open|size|seek|read|close for a read (the trace
shows open, fstat, lseek, read, close for those), `0x13` = open|size|close for a
size (open, fstat, close, and a reply with 0 bytes of data).  The descriptor's
words at +20 (offset) and +32 (length) are what the lseek and the read use; the
other six words hold modem-side values that the daemon never reads (they change
between two requests for the same file with no effect on the reply).

Two more things fall out of the same trace and the reply tables:

* the reply's 8-byte head is `{ flags, 0 }` on success and `{ 0, code }` on
  failure — the failure codes measured against the blob are `-9` (no such
  file), `-18` (the path is a directory, or the descriptor has no close bit) and
  `-19` (drive letter not Z/X/Y/W/V);
* the size field is only filled when the descriptor asks for it: a descriptor of
  `0x11` (open|close) answers 0 for size and 0 for bytes read.

`SPEC.md` §4.2 has the layout; `tests/ccci_fsd` case `items` compares every one
of these shapes against the stock daemon.

### 8.3 The two drives the open daemon did not have

The stock daemon's drive table (`.data:0x18280` for MD1, `:0x18320` for MD2,
`:0x183c0` for MD3) has **five** entries, and its lookup at `0x7934` maps
`Z`,`X`,`Y`,`W`,`V` onto them:

```
Z:  /data/nvram/md{suffix}     X:  /protect_f/md{suffix}
Y:  /protect_s/md{suffix}      W:  /system/etc/firmware
V:  /data/nvram/md_cmn
```

Our daemon had the first three.  `V:` is the common NVRAM tree; the modem does
use it, so a request there answered `-19` before this change.

`W:` is not a directory of files with the modem's names: for the operations
that *open* a file the stock daemon asks the kernel for the modem image postfix
(`ioctl(0x80044322)`, `CCCI_IOC_GET_EXT_MD_POST_FIX`) and opens
`<W: root>/dsp_<postfix>.bin`, ignoring the name in the request.  The phone's
trace shows the request `W:\dsp_5_wl_n.bin` answered by an open of
`/system/etc/firmware/dsp_1_lwg_n.bin` immediately after that ioctl.  The kernel
builds the string in `ccci_util_lib_load_img.c:936`
(`"%d_%s_n", md_id + 1, type_str[i]`) and returns it with
`port_char.c:771-777` (`copy_to_user(arg, md->post_fix, IMG_POSTFIX_LEN)`,
`IMG_POSTFIX_LEN` 16 at `mt_ccci_common.h:780`) although the request is declared
`_IOR('C', 34, unsigned int)` (`:363`).  If the file is missing the blob tries
the same name under `/custom/etc/firmware` (`DSP image %s not exist, try CIP
path %s`, rodata `0x12ef0` and `0x12f1c`).

`attributes` and `find` do **not** do this: the stock run of `attributes W:\`
stats `/system/etc/firmware` and answers 16 (a directory), and
`attributes W:\dsp_5_wl_n.bin` stats that literal name and answers `-9`.  So the
substitution belongs to open and item access only, which is where our daemon now
does it (`fs_open_translate()`).

### 8.4 A difference the new fixture found: directories in `find`

Putting the item files in a subdirectory made the existing `session` case fail:
for a `Z:\NVRAM\*` search the stock daemon lists only the regular files, while
our `find first`/`find next` also handed out the subdirectory (52-byte record
with `st_size` 4096).  Two probes with one and two subdirectories in the tree
show it: the stock answers four records for four files and then `-6`, ours
answered five and six.  The modem never calls 0x1012/0x1013 on this phone (the
stock trace has none), so this was not part of the boot failure, but it is a
plain difference and it is now fixed: our daemon skips directories there too.

### 8.5 What changed in this branch

* `src/ccci_fsd/ccci_fsd.c`: op 0x1022 implemented as `op_item()`
  (`cmpt_Read`); the drive table gained `W:` and `V:`; the MD suffix is now
  appended only to roots that name a modem tree (a root ending in `/md`), which
  reproduces the stock per-MD tables; `fs_open_translate()` implements the DSP
  postfix rule; `find first`/`find next` skip directories.
* `platform/mt6735-k3.18/ccci_defaults.h`, `ccci_abi.h`: the five default
  partitions, `fsd_dsp_fallback`, `CCCI_IOC_GET_EXT_MD_POST_FIX` and
  `CCCI_IMG_POSTFIX_LEN`.
* `tests/ccci_fsd`: cases `items` and `items-cip` replay the modem's requests —
  the boot sequence's shapes plus probes for every place the phone's trace did
  not go (missing file, offset at and past the end, length longer than the file,
  zero length, a directory, flags without read, flags without close, an unknown
  drive, the two drives) — against the stock daemon, on file sizes taken from
  the trace and contents generated by the harness.  `fsddev.c` answers the
  postfix ioctl the way `port_char.c:771-777` does (`AUDIT-mdboot.md` §2).
* `SPEC.md` §4.2/§4.3 and §3, `CONFIG.md`, `AUDIT-mdboot.md`.

How to run it (same environment as before, `docs/TESTING.md`):

```
source tools/emu/env.sh
export MTKOSS_KERNEL_SRC=/path/to/kernel-a64
components/ccci/tests/run.sh /tmp/out-ccci
```

State of the last run here: `CCCI RESULT PASS`, with `tests/ccci_fsd` comparing
222 request/reply pairs against the stock daemon and reporting 0 failures (the
394 "volatile bytes masked" are the two undecoded timestamp blocks of the find
records and the disk-info payload, as before).  Before the fix the same run
failed on every one of the item cases, starting with `item read MT00A000 +0`:
the stock answered four segments, our daemon one segment holding `-2`.

Case `items` is the regression test for this round: with the dispatch entry for
0x1022 replaced by the old "not implemented" answer the run fails on the phone's
first divergent request (`item read MT00A000 +0` and every item case after it),
and with the handler in place it passes.  That check was run here; nothing else
in the suite changes either way.

### 8.6 Still unknown, and what would settle it

* **Whether a `-2` for 0x1022 is what made the modem assert at
  `ccci_fs.c:1180`.**  The evidence is that it is the modem's last unanswered
  need, that the item it asked for is its own core record, and that swapping
  only `ccci_fsd` back to the stock binary makes the modem boot.  `ccci_fs.c` is
  firmware; there is no phone here.  Settled by the next phone run with this
  daemon: the modem either reaches `mtk.md1.status=ready` or the trace shows a
  later divergence.
* **Descriptor flags 1 and 4 on their own** (open without close, seek without
  read): never sent by this modem and not probed, because the blob's answer
  would come from uninitialised state.  Settled by a probe against the stock
  daemon on a phone or in the emulation with a fuller descriptor matrix.
* **A descriptor shorter than 40 bytes**: the blob reads 40 bytes regardless; we
  answer `-18`.  Never sent by this modem.
* **The read cap.**  The blob reads into its 16432-byte message buffer; our cap
  is the largest segment that fits a 3472-byte frame.  This modem asks for at
  most 3072 bytes, so the difference is not reachable from it.
* **Whether the CIP fallback matters on the CT07.**  The phone's trace shows the
  primary path being opened; whether `/custom/etc/firmware` even exists there is
  not in the trace.

## 9. Round 3: the modem asserted in its own NVRAM I/O

Phone result for round 2: the modem reaches MD state 3 at 16 s, `gsm0710muxd` and
`rild` start, and then the modem asserts every ~17 s in `nvram_io.c:1861`
(modem-side NVRAM I/O) and is reset.  Swapping only `ccci_fsd` back to the stock
binary makes the modem work, so the remaining fault was in this daemon's
answers.

### 9.1 The two traces, and where the open one stops

| | `logs/fsd-open2/fsd.trace` | `logs/fsd-stock/fsd.trace` |
|---|---|---|
| process | our daemon, pid 2277, from start | stock `ccci_fsd`, pid 355, from start |
| messages on `/dev/ccci_fs` | **98** (98 frames), 97 answered | **1066** (1070 frames), all answered |
| ops | 87 item, 8 attributes, 1 disk-info, 1 open, 1 close | 905 item, 56 write, 31 open, 31 close, 29 size, 8 attributes, 7 seek, 1 read, 1 nop-1c, 1 disk-info |
| window | the first 0.4 s of the daemon's life (uptime 36.6 s to 37.0 s, `dmesg.txt:432` is its `port ccci_fs open`) | the whole boot, until the modem is on the network |

Two things about the open trace, both from `dmesg.txt`: the file ends inside the
reply to its 98th message (item read `Z:\NVRAM\NVD_DATA\MT6H_003`, the one
request it did not answer), and the daemon itself was alive until init killed it
at **57.666 s** (`dmesg.txt:2867`, right after mdinit asked for `ctl.stop`
because the modem had asserted at **57.539 s**, `dmesg.txt:2095-2096`).  So the trace was cut, not the
daemon: the conversation continued past the end of the file.

Up to that point the two conversations are **byte for byte identical**: the 98
messages of the open run equal the first 98 of the stock run, in order, in every
header word, opcode, segment length and payload byte, with one exception that
differs between any two runs of the same binary — the numbers in the 84-byte
get-disk-info payload (free blocks of the partition).

The divergence therefore lies in the part of the boot the open trace does not
cover, and it was found by taking the stock trace's own request sequence — all
1070 frames, reassembled into 1066 messages — and replaying it in the emulator
against both binaries on one synthetic tree (`tests/ccci_fsd/run.py` machinery,
the same world builder the tests use, file sizes from the trace).  Five replies
differ, at two places.

### 9.2 First difference: the 16256-byte write, in five frames

Message 709 of the stock boot (`fsd-stock` trace, 20:17:17.94), the modem
writing the calibration item back:

```
REQ  write  handle 1, 16256 bytes, "write 16256"
     5 frames: 3476 3476 3476 3476 2476 bytes
     hdr0 = 0x80000000 on the first four (more), 0 on the last
     hdr8 = 0x02c4000e 0x02c5000e 0x02c6000e 0x02c7000e 0x02c8000e
     body 16280 bytes, parsed with the offset-20 rule:  count 3
       seg0 = 4 bytes   handle 1
       seg1 = 16256     the item
       seg2 = 4 bytes   16256, the length to write
REPL stock: {0, 16256}            and the file is rewritten
REPL ours (before this branch): {-10, -1}   "handle not open"
```

The daemon's answer `-10` is a parse failure, not a bad handle: with the
four extra bytes the third segment's length word falls four bytes past the end
of the body, reads as 0, and `req_u32()` fails the whole request.

**Cause.**  A message is split over frames by the modem, and **every frame
repeats the 16-byte header and the op word**: bytes 16..20 of each of the five
frames is `04 10 00 00`, the op `0x1004`.  Our reassembly copied from offset 16
of every frame, so it carried four bytes too many per continuation frame
(16 bytes over five frames), and the body was 16300 instead of 16280.

* Evidence in the trace: the five frames' bytes 16..20, quoted above, and their
  `hdr8`, which the modem increments **per frame** (`SPEC.md` §1 used to say
  that all frames of a message carry the same word; the trace says otherwise,
  and the reply echoes the *last* frame's word plus one: `0x02c8000f`).
* Evidence in the stock binary: the read loop calls `read(fd, buf, 3476)`
  (`0x15c8`, `movw r2,#3476`), then per-slot state at `0x1610`
  (`ldrb r7,[sl,#0xe24]`); state 0 copies the whole frame into the slot buffer
  (`0x1adc`: `memcpy(slot, buf, hdr1)`), state 1 copies a continuation starting
  at `0x1af4` with `sub r2, r3, #20` — `h1 - 20` bytes — from `r8 + 16`, which
  is `frame[20 .. h1)`.  The segment table is then built over the buffer with
  the count at `buf+20` and the first segment at `buf+24` (`0x1658`, `0x1670`).
* Evidence in the kernel: `ccci_bm.h:9-15` describes exactly this — "ccci_fsd
  use CCCI_MTU as its payload size, but it treat both ccci_header and op_id as
  header, so the total packet size will be CCCI_MTU+sizeof(ccci_header)+sizeof(
  unsigned int)" — and `port_char.c:415` adds those four bytes on the FS port
  (`header_len = sizeof(struct ccci_header) + (rx_port == CCCI_FS_RX ? 4 : 0)`).
* Measured: the 16256 bytes the **stock daemon wrote to the file in the
  emulated run** are, byte for byte, `frame[20:]` of the five frames
  concatenated.  The other candidate (drop the last four bytes of each frame
  instead of the op word) produces a different 16256 bytes and does not match.
  That check is the one that decides the rule; the disassembly agrees with it.

After the fix our daemon writes the same 16256 bytes, answers `{0, 16256}`, and
the two trees are identical.

### 9.3 Second difference: the two factory copies, with a doubled separator

Four further replies differ, messages 917, 918, 929 and 930 of the stock boot:
the item operation on `X:\\ST33A004` and `Y:\\ST33B004` (two backslashes after
the drive letter) at offsets 0 and 206.

```
REQ  item  "X:\\ST33A004"  flags 0x1f offset 0   length 206
REPL stock: {0x1f, 2060, 206, 206 bytes}
REPL ours (before): {-16}                     "invalid path"
```

The stock daemon does not normalise the name; it opens the double slash
literally and the kernel resolves it:

```
fsd-stock trace: openat(AT_FDCWD, "/protect_f/md//ST33A004", O_RDONLY|O_LARGEFILE) = 8
fsd-stock trace: openat(AT_FDCWD, "/protect_s/md//ST33B004", O_RDONLY|O_LARGEFILE) = 8
```

Our `fs_translate()` refused a repeated separator with `-16`.  It now passes it
through like the stock daemon; the `..` check and the symlink refusal (the one
deliberate difference) are unchanged.  The test probes the same names through
`attributes` and `open` too, and the stock daemon serves those as well
(`0`, and handle 1).

### 9.4 What did **not** differ, and what the stock daemon does not do

The round-3 brief expected differences in the write, create, rename and commit
paths, in backup copies and in the answers after a write.  Measured over the
whole stock trace (4.7 MB, 1066 messages, the modem ending up on the network):

* **No `rename`, no `unlink`, no `mkdir`, no `ftruncate`** in the entire trace —
  zero calls of each.  The only files written are NVRAM items below
  `/data/nvram/md`, opened with `O_RDWR|O_CREAT` and written in place; there is
  no temporary file and **no atomic-replace sequence to reproduce**.
* **No backup copy and no write to `/protect_f` or `/protect_s`.**  Those two
  partitions are read only (`X:`/`Y:` above); the daemon *stats* them at
  start-up (`/protect_f/md`, `/protect_s/md`) and never writes.
* The only directory the daemon creates is `/data/nvram/md_cmn`, at start-up,
  before the modem is up.
* **`fsync`**: 29 of the 31 closes.  The two without are the NVRAM directory
  handle and the read-only DSP image.  Probing the rule in the emulator
  (`ccci_fsd` case `flush`) shows it is the *open mode*, not the write: a handle
  opened with create (`0x10000`) or truncate (`0x20000`) is flushed even when
  nothing was written, and a handle opened read/write with mode `0` is not
  flushed even after a write.  Our daemon flushed every file handle; it now
  flushes only those two modes.

So the "nothing more" half of the brief was already satisfied for renames and
backups, and needed the flush rule tightened.

### 9.5 A fault in the emulated kernel, found on the way

The first replay attempt did not even reach the write: the stock daemon died on
the five-frame message.  `tests/ccci_fsd/fsddev.c` dropped a frame's four-byte
length prefix when it handed the frame over but still counted those bytes as
queued, so the **next** frame — already in the socket buffer — was read four
bytes out of step.  `dev_char_read()` (`port_char.c:159-230`) returns one
request per read and leaves the rest in the list, so the prefix goes with the
payload.  Fixed there, together with the `PARTIAL_READ` tail (`:207-219`, a
reader short of the frame gets the rest without a header next time) and the
frame limit, which is `CCCI_MTU + 20` = 3492 for the FS port (`:415-421`), not
3488.

### 9.6 What changed in this branch

* `src/ccci_fsd/ccci_fsd.c`:
  * reassembly: one message at a time, payload from offset 20 (`FS_PAYLOAD`) of
    every frame, op from offset 16, body = count + segments; the reply echoes
    the last frame's header.  The per-`hdr8` slot array is gone: the daemon
    reads one frame and answers before the next, and the modem's `hdr8` changes
    per frame anyway.
  * `fs_translate()`: a repeated separator is passed through, not refused.
  * handles remember the open mode's create/truncate bits and only those are
    flushed on close.
* `tests/ccci_fsd/fsddev.c`: queue arithmetic, `PARTIAL_READ` tail, frame limit
  3492, `fsync`/`fdatasync` journalled.
* `tests/ccci_fsd/run.py`: `message_frames()` splits a message into the frames
  the kernel would hand over (3456 payload bytes each, so the modem's 16280-byte
  write comes out as the same 3476/3476/3476/3476/2476), `Daemon.message()`
  hands a whole message over and reads one reply, every case now goes through
  them, and three cases are new: `write` (the five-frame write and a two-frame
  4000-byte write, each read back through item access), `drives` (the doubled
  separator, and probes on `attributes`/`open`), `flush` (read-only, read/write,
  directory, create and truncate handles).  The world gained `NVRAM/ITEMS/EL08_000` (16258 bytes),
  `protect_f/md/ST33A004` and `protect_s/md/ST33B004` (2060 each), with
  generated contents and the sizes the trace shows.
* `SPEC.md` §1 (frame layout, per-frame `hdr8`, repeated op word, 3492-byte
  limit) and §5 (doubled separator); `AUDIT-mdboot.md` §1 (three new rows, and
  the one thing about the port that is still unknown).

### 9.7 Verification, and what is still only read

Run here, with `MTKOSS_SYSROOT` pointing at the phone's system tree:

```
source tools/emu/env.sh
export MTKOSS_KERNEL_SRC=/path/to/kernel-a64
components/ccci/tests/run.sh /tmp/out-ccci
```

`CCCI RESULT PASS`; `tests/ccci_fsd` compares 267 cases with 0 failures and 406
volatile bytes masked (the two time blocks of the find record and the disk-info
payload, as before).  The replay of the whole recorded boot (1066 messages,
stock trace) against the stock binary and ours: **0 differing replies**, and the
tree after it identical (431 entries).

Before the fix, the same replay differs in 5 replies (the write and the four
`X:`/`Y:` item reads) and the written file differs; the committed cases fail the
same way: `write 16256` answers `{-10, -1}`, and every `drives` request answers
`-16`.  That was checked here by building `ccci_fsd.c` from the previous commit
and running the suite against it.

Still unknown:

* **Whether the refused write, the refused `X:`/`Y:` reads, or both, are what
  trips `nvram_io.c:1861`.**  The stock boot writes that item 5 s in and reads
  the two factory copies twice; with our daemon both fail, and with `ccci_fsd`
  swapped back to the blob the modem works (round 2, on the phone).  `nvram_io.c`
  is firmware and there is no phone here.  Settled by the next phone run.
* **What the rest of the open boot would have shown.**  The open trace was cut
  after 98 of 1066 messages.  A longer trace from the phone would either confirm
  that the five-frame write and the `X:`/`Y:` reads were the only divergences or
  show more.
* **Message shapes the modem might use elsewhere.**  This boot has exactly one
  message that spans frames and it always has 3456 payload bytes per frame; a
  reply the daemon sends is never split (the kernel refuses a frame above 3492
  and our largest item answer is 3468 bytes, because the modem asks for at most
  3072).
* **Which code turns `PORT_F_USER_HEADER` on for `ccci_fs`** (`AUDIT-mdboot.md`
  §1).  It does not change what the daemon reads and writes, which is what both
  traces record.
