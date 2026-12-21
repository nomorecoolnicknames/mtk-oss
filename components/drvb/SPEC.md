# SPDX-License-Identifier: Apache-2.0
# SPEC.md: libmtk_drvb.so — MediaTek "DRVB" driver-binding check library

Evidence convention: `0xXXXX` is a virtual address in the stock blob
(`system/lib/libmtk_drvb.so`, MT6735 Android 6 build, Thumb; symbol values
have bit 0 set, real address = value & ~1). `kernel:path:line` is the
running kernel source. "dynamic" means observed by running the stock blob
under `run32` with the interposing shim (`tests/drvb_shim.c`); "spy" means
observed in a real framework process via `tests/drvb_spy.c`. Guesses are
marked **[guess]**.

## 1. What it is and who needs it

`libmtk_drvb.so` is a small obfuscated challenge/response library.  The
stock framework links it statically into `ccci_mdinit` and friends; the
library itself is loaded by 28 files in the stock system tree through
`DT_NEEDED` (scan: `readelf -d` over `lib/`, `bin/`, `xbin/`, `etc/`):

```
bin/ccci_mdinit            bin/mobile_log_d
lib/libMtkOmxAdpcmDec.so   lib/libMtkOmxAdpcmEnc.so   lib/libMtkOmxAlacDec.so
lib/libMtkOmxFlacDec.so    lib/libMtkOmxGsmDec.so      lib/libMtkOmxMp3Dec.so
lib/libMtkOmxVorbisEnc.so  lib/liba3m.so               lib/libamr_wrap.so
lib/libaudiodcrflt.so      lib/libawb_wrap.so          lib/libbessound_hd_mtk.so
lib/libbessurround_mtk.so  lib/libblisrc.so            lib/libblisrc32.so
lib/libcamalgo.so          lib/libcvsd_mtk.so          lib/libdngop.so
lib/libmsbc_mtk.so         lib/libmtklimiter.so        lib/libmtkshifter.so
lib/libmtksqlite3_android.so                        lib/libtimestretch.so
lib/libtouchfilter.so      lib/libvcodec_utility.so    lib/libvcodecdrv.so
```

All 28 are listed in the Android 11 device tree's
`proprietary-files.txt`, so all 28 ship on Android 11 as built today.
`components/mmclean`'s OMX gate (`MTKOSS_MMCLEAN_DROP_OMX=1`) drops the
seven `libMtkOmx*.so`; **21 users still ship after that drop** (20 when
the open `ccci_mdinit` of `components/ccci` replaces the stock one, which
no longer references this library).  The verdict is therefore *open
replacement with the same exports*, not deletion.

Only two exports are actually imported by name anywhere:
`sec_drv_base_check` and `sec_drv_info_update` (both by the statically
linked framework code inside `ccci_mdinit`; spy capture).  The remaining
exports exist so that linking and `dlsym` keep resolving.

## 2. Exported interface

42 dynamic symbols (verified `readelf --dyn-syms` stock vs open: identical
set).  Function addresses are the stock .text addresses.

| Export | Addr | Decoded behaviour (section) |
|---|---|---|
| `sec_drv_base_check` | 0x1610 | §4 — the main entry |
| `sec_drv_info_update` | 0x1694 | §5 |
| `mtk_drvb_prepare` | 0x14dc | §4.1 |
| `mtk_drvb_respond_prepare` | 0x14f8 | §4.3 |
| `mtk_drvb_respond` | 0x1540 | §4.4 |
| `mtk_drvb_basechk` | 0x157c | §6.1 |
| `get_dev_info_data` | 0x1714 | §6 |
| `get_hw_code` | 0x176c | §6.2 |
| `check_platform` | 0x1cd4 | §6.3 |
| `platform_init` | 0x11e0 | §7.1 |
| `platform_extchk` | 0x1314 | §7.2 |
| `platform_advchk` | 0x1100 | §7.3 |
| `platform_ddrchk` | 0x11dc | return-0 stub (§7.4) |
| `drvb_ext_input` | 0x11dc | return-0 stub (alias) |
| `drvb_mf1` | 0x11dc | return-0 stub (alias) |
| `camera_disp_chk` | 0x148c | alias of `drvb_mf1` via PLT (§7.4) |
| `tablet_sw_chk` | 0x1438 | §7.5 |
| `disp_only_chk` | 0x1338 | §7.6 |
| `sample_sp` | 0x1490 | WARN log, return 0 (§7.7) |
| `sample_tb` | 0x14b4 | WARN log, return 0 (§7.7) |
| `dump_babyp` | 0x14d8 | no-op (`bx lr`) |
| `hash_starts` | 0x1b54 | SHA-1 init (§8) |
| `hash_update` | 0x1b88 | SHA-1 update (§8) |
| `hash_finish` | 0x1bf8 | SHA-1 final (§8) |
| `sha1` | 0x1c84 | one-shot SHA-1 (§8) |
| `get_ul` | 0x1794 | big-endian u32 load (§9) |
| `set_ul` | 0x17ac | big-endian u32 store, returns v (§9) |
| `cal_S` | 0x17be | rotate left (§9) |
| `cal_A2` | 0x17c6 | rotate right 2 (§9) |
| `cal_P` | 0x17cc | **not fully decoded** (§9) |

Exported objects (.bss, sizes from `readelf -s`):

| Object | Addr | Size | Role |
|---|---|---|---|
| `external_hw_code` | 0x6004 | 4 | expected hw code, written by `sec_drv_info_update(a0==0)` |
| `ext_hw_code_mut` | 0x6008 | 4 | stock uses this word as its mutex |
| `advchk_array` | 0x6014 | 128 | 16 × `{u32 mask; fn ptr}` callback table |
| `sha1sum` | 0x6094 | 20 | scratch digest buffer |
| `drvb_ok` | 0x60a8 | 8 | init marker, holds ASCII `"DRVB_OK\0"` |
| `advchk_mask` | 0x60b0 | 4 | registered callback mask bits |
| `ddr_type` | 0x60b4 | 4 | written by nothing decoded; always 0 |
| `num_advchk_callback` | 0x60b8 | 4 | callback count |
| `platform_type` | 0x60bc | 4 | 1 or 2 after `platform_init`, 0 before |

The stock blob also keeps two *local* (not exported) .bss words at 0x600c
(the `get_hw_code` cache) and 0x6010; the open replacement keeps equivalent
statics.

No sockets, no threads of its own, no ioctls.  Files and properties: §6, §7.

## 3. The frame and the caller's verification (spy + dynamic)

`sec_drv_base_check(a0, frame, a2, a3)` takes a pointer to a caller-built
frame.  `a2` and `a3` are unused (verified dynamically by varying them).
A real frame captured from a stock framework process (spy) is 260 bytes:

```
+0   20 bytes  header A0        f2d90b3c d0fc9934 91ef026e 0a903615 c0111745
+20  u32le     cmd              0x0094192c
+24  20 bytes  transform(A0)    60e9194f ... (see §4.3)
+44  u32le     cmd              0x0094192c
+48  20 bytes  SHA1(transform(A0))  9a1e6a3d ...
+68  u32le     cmd              0x0094192c
+72  ...       caller fields (0802ffff 98354100 1f000000 ... 02000000)
```

The real call is `sec_drv_base_check(0x3ffffffc, frame, <varies>, frame-60)`.
After the call the caller memcmps `frame[0..19]` against `frame[48..67]`
and additionally requires `(out_word & 0x00346755) == 0` on the status
word.  That comparison is the whole enforcement: the library must turn
the header into exactly `transform(header)`'s digest for the check to
pass.  **[guess]** what the caller does with a failed comparison beyond
refusing to proceed — the framework code is statically linked and was not
reversed.

## 4. `sec_drv_base_check` — the verified model

```
cmd = u32le(frame+20)
if (cmd & 0x54230043) != 0:                     "plain" path
    frame[0..19] = SHA1(frame[0..19]); return 0
    (frame+20 untouched; no file, property or log activity)
else:                                           "special" path
    switch (a0 & 3):
      case 0: status = mtk_drvb_basechk()       (§6.1, reads devinfo)
      case 1: spin forever                      (stock 0x1638 self-branch)
      case 2/3: status = 0                      (check skipped)
    if status == 0 and (a0>>2) != 0:
        status = platform_init()                (§7.1, reads devinfo 3, 47)
        if status == 0: status = platform_advchk(a0>>2)   (§7.3, property)
    if status != 0:
        log WARN "[DRVB]" "sec_drv_base_check: DRVB PROCESS STATUS = 0x%x"
        if (a0>>2) != 0 and status == 0x1010: status = 0   (after the log)
    mtk_drvb_respond_prepare(status, frame)     (§4.3)
    return mtk_drvb_respond(frame)               (§4.4, returns 0)
```

Every branch above was confirmed dynamically against the stock blob (arg0
matrix: 0, 2, 3, 4, 6, 0x3ffffffc × cmd ∈ {0, 1, 2, 0x12345678, 0x0094192c}
× devinfo/property scenarios) and against the disassembly.  `cmd & mask`
values: 0 and 0x0094192c are special; 1, 2, 0x12345678 are plain.

### 4.1 `mtk_drvb_prepare(frame)` (0x14dc)

Returns 0 when `(u32le(frame+20) & 0x54230043) == 0`, else ~0.  The literal
mask is at 0x1538's pool.

### 4.2 Status codes

| Code | Meaning | Source |
|---|---|---|
| 0x1000 | hw code rejected / stored-code mismatch | `check_platform`, `mtk_drvb_basechk` |
| 0x1004 | devinfo node open failed | `get_dev_info_data` |
| 0x1005 | devinfo `read()` returned < 0 | `get_dev_info_data` |
| 0x1008 | `platform_init` mask remainder | `platform_init` |
| 0x100f | platform_init/tablet entry read failed | `platform_init`, `tablet_sw_chk` |
| 0x1010 | converted to 0 when `a0>>2 != 0` (after the WARN log); producer not identified **[unknown]** | `sec_drv_base_check` |
| 0x1011 | devinfo index >= record count | `get_dev_info_data` |
| 0x2000 | `disp_only_chk` value check failed | `disp_only_chk` |
| 0x2002 | `disp_only_chk` node open/read failed | `disp_only_chk` |
| 0x2006 | more than 15 advchk callbacks | `platform_init` |
| 0x2007 | `platform_extchk` type mismatch | `platform_extchk` |
| 0x200b | `tablet_sw_chk` rejected | `tablet_sw_chk` |

### 4.3 `mtk_drvb_respond_prepare(status, frame)` (0x14f8)

* `status == 0`: each of the five u32le words `w` of `frame[0..19]` becomes
  `w = 0x14864106 + w * 0x31d5 (mod 2^32)` **in place**, and
  `u32le(frame+20) = 0xffcb98aa & ~cmd`.  (Literals at 0x1538/0x153c.)
* `status != 0`: `u32le(frame+16) += 1` — the fail marker that makes the
  caller's digest comparison reject the frame.

### 4.4 `mtk_drvb_respond(frame)` (0x1540)

Snapshots `frame[0..23]` to stack, computes `SHA1(snapshot[0..19])` into
`stack+24`, appends the live `frame[20..23]` word at `stack+44`, copies
`stack[24..47]` back over `frame[0..23]`.  Net effect:
`frame[0..19] = SHA1(frame[0..19])`, `frame[20..23]` unchanged.  Returns 0.

### 4.5 Worked example (all values dynamic)

Header `A0 = f2d90b3c...c0111745`, cmd `0x0094192c`, benign world:

* `transform(A0) = 60e9194f166a0952ab55d22c58037e2cc6c51dfb` (matches the
  captured frame's +24 field byte for byte),
* status word `0xffcb98aa & ~0x0094192c = 0xff6b8e86`,
* final `frame[0..19] = SHA1(transform(A0)) = 9a1e6a3d262e9447393b42a63a0dbbc9c7570f31`
  — exactly the captured frame's +48 field, i.e. the caller's memcmp passes.

Fail path (no devinfo node): `frame[16..19] += 1`, then
`frame[0..19] = SHA1(header with word4+1)`, cmd word untouched; the caller's
memcmp then fails.

## 5. `sec_drv_info_update(a0, a1, a2, frame)` (0x1694)

Runs the same respond chain on its **fourth** argument.  When `a0 == 0` it
first stores `*(u32*)a1` into the exported `external_hw_code` (under the
mutex); `a0 != 0` calls `drvb_ext_input()` (a return-0 stub).  Then
`respond_prepare(0, frame)` + `respond(frame)`; return 0.  No file,
property or log activity of its own (dynamic).  A zero frame therefore
comes back as `SHA1(transform(zeros20)) || 0xffcb98aa`.

The stored `external_hw_code` is what `mtk_drvb_basechk` compares the
freshly read devinfo hardware code against on later base checks
(§6.1): a mismatch logs `mtk_drvb_basechk: Check code result : [FF]` and
fails with 0x1000 (dynamic, `tests/seq.c` sequence 1).

## 6. devinfo access

### 6.1 `get_dev_info_data(index, out)` (0x1714)

```
fd = open("/sys/bus/platform/drivers/dev_info/dev_info", O_RDONLY)
if fd < 0: return 0x1004
n = read(fd, buf, 260)
close(fd)
if n < 0: return 0x1005
count = u32le(buf)
if index >= count: return 0x1011
*out = u32le(buf + 4 + index*4)
return 0
```

Kernel side, `kernel:drivers/misc/mediatek/devinfo/devinfosys.c:29-38`:
`devinfo_show()` writes `output[0] = devinfo_get_size()` followed by that
many u32 entries and returns `(count+1)*4` bytes; the node is the
`DRIVER_ATTR(dev_info)` of the platform driver named `dev_info`
(`devinfosys.c:18-27,41`), i.e. exactly the path above.  The record count
is bounded by `DEVINFO_MAX_SIZE 50`
(`kernel:drivers/misc/mediatek/devinfo/mt6735/devinfo.h:19`).
`get_devinfo_with_index()` returns 0xFFFFFFFF for an out-of-range index
(`kernel:drivers/misc/mediatek/devinfo/devinfo.c:40-52`), but
`devinfo_show` only iterates `i < count`, so a well-formed record never
contains one.

**Divergence (documented):** the stock blob reads into an *uninitialised*
stack buffer, so a record shorter than the entries being read yields stack
garbage there; the open replacement zero-initialises the buffer (short
reads yield zeros).  The differential test deliberately avoids such
records.

### 6.2 `get_hw_code(out)` (0x176c)

Returns the cached hardware code if the local cache word is non-zero,
else `get_dev_info_data(20, out)` and caches the result.  Repeat calls do
not touch the node (dynamic, `tests/seq.c` sequence 4).

### 6.3 `check_platform(hw)` (0x1cd4) and `mtk_drvb_basechk()` (0x157c)

`check_platform` nibble-reverses the low 16 bits of `hw`:

```
t = ((hw << 12) & 0xffff) | ((hw >> 12) & 0xf)
    | ((hw & 0xf00) >> 4) | ((hw & 0xf0) << 4)
accept iff t == 0x1230 or (t & ~0x2000) == 0x5330
     iff hw & 0xffff in {0x0321, 0x0335, 0x0337}   (bits 16+ ignored)
else return 0x1000
```

`mtk_drvb_basechk`: `r = get_hw_code(&hw)`; on error return `r`.  Under
the mutex: if `external_hw_code != 0 && external_hw_code != hw`, log ERROR
`"[DRVB]"` `"mtk_drvb_basechk: Check code result : [FF]\n"`, return 0x1000.
Then `r = check_platform(hw)`; on error log ERROR `"... : [F]\n"` and
return `r`.  Return 0.

## 7. The platform check chain

### 7.1 `platform_init()` (0x11e0)

One-time init guarded by the marker: if `memcmp(drvb_ok, "DRVB_OK\0", 8) == 0`
return 0 (the marker is the ASCII string at rodata 0x36c6, written back on
success).  Otherwise: reset `num_advchk_callback = 0`, `advchk_mask = 0`,
`platform_type = 1`, zero `advchk_array`; read devinfo entry 3 (fail →
0x100f); `platform_type = (e3 & 0x400000) ? 2 : 1`; read entry 47 (fail →
0x100f); if type 2 and `((e47 >> 28) & 7) == 1` then `advchk_mask |= 4`;
if type 2, register `{mask = 4, fn = disp_only_chk}` in `advchk_array`
(fail 0x2006 if more than 15 registered — the callback pointer reaches the
table through GOT slot 0x5f30 = `disp_only_chk`); remove every registered
mask bit from `advchk_mask`, fail 0x1008 if any remain; write the
`"DRVB_OK\0"` marker; return 0.

### 7.2 `platform_extchk(x)` (0x1314)

`return (platform_type == ((x & 0x20000000) ? 2 : 1)) ? 0 : 0x2007`.
Before any init `platform_type` is 0, so both wants fail (dynamic).

### 7.3 `platform_advchk(sl)` (0x1100)

Always reads the property first:
`property_get("ro.mtk_hardware_enhance_ver", buf, "0")` (rodata 0x36a8,
default 0x36c4).  Then `r = platform_extchk(sl & 0x20000000)` (fail →
return `r`); `platform_ddrchk()` (stub, 0); if `atoi(prop) == 2 &&
platform_type == 2` run `tablet_sw_chk()` (fail → return `r`); finally
`sel = (advchk_mask & ~0xe0000000) & sl` and for each registered entry
with `sel & entry.mask`, call `entry.fn(sl & advchk_mask)` (fail → return
`r`).  Return 0.

### 7.4 Return-0 stubs

`platform_ddrchk`, `drvb_ext_input`, `drvb_mf1` are aliases of one
four-byte stub at 0x11dc (`movs r0,#0; bx lr`).  `camera_disp_chk`
(0x148c) is a single `b.w` to an obfuscated ARM trampoline at 0x3474
(`bx pc` → ARM mode; `ldr ip,[pc]; add pc,ip,pc`) that lands on the PLT
stub at 0xee8, whose GOT slot is 0x5f98 = `drvb_mf1` — an exact alias of
the return-0 stub (PLT decode: stub at A computes its slot as
`*(A + 8 + 0x5000 + N)`; verified against the known `open`/`read`/`close`
stubs).  Dynamically: returns 0, no I/O.

### 7.5 `tablet_sw_chk()` (0x1438)

Reads devinfo entry 47 (fail → 0x100f).  `top = (e47 >> 24) & 0xff`; pass
iff `(top & ~2) == 0x94` or `== 0xa4`.  Otherwise log ERROR
`"[DRVB][EXT][UTIL]"` `"tablet_sw_chk: DRVB CHECK PROCESS DONE ! STATUS (0x200b)\n"`
and return 0x200b.

### 7.6 `disp_only_chk(arg)` (0x1338) — fully decoded

```
buf[4096] = {0}; buf[0] = 0x30;                 (memset + seed, 0x135c/0x1364)
fd = open("/sys/disp/dbg4", O_RDONLY)
if fd < 0: log ERROR EXT "disp_only_chk: DRVB CHECK PROCESS DONE ! STATUS (0x2002)\n"
           return 0x2002
n = read(fd, buf, 4095)
if n < 0:  same log, close, return 0x2002
v0 = u32le(buf[0..3]); v8 = u32le(buf[8..11])
pass iff (v0 <= 600 && v8 <= 1024) || (600 < v0 <= 1024 && v8 <= 600)
fail: log ERROR EXT "disp_only_chk: DRVB CHECK0 PROCESS DONE ! STATUS (0x2000)\n"
      (the "CHECK0" format variant at 0x371c), close, return 0x2000
pass: close, return 0
```

An empty file (read returns 0) passes: the seeded `buf[0] = 0x30` gives
v0 = 48, v8 = 0.  Registered by `platform_init` as the mask-4 callback
when `platform_type == 2`.

### 7.7 `sample_sp` (0x1490) / `sample_tb` (0x14b4)

Log WARN `"[DRVB][EXT][UTIL]"` `"sample_sp: sample_sp TEST...\n"` /
`"sample_tb: sample_tb TEST...\n"` (the format strings at 0x374a/0x3761
end with a newline) and return 0.

## 8. SHA-1 helpers

`hash_starts(ctx)` (0x1b54), `hash_update(ctx, data, len)` (0x1b88),
`hash_finish(ctx, out)` (0x1bf8), `sha1(data, len, out)` (0x1c84).
Context layout (from the disassembly): `{u32 total_lo; u32 total_hi;
u32 h[5]; u8 block[64]}` = 92 bytes.  The digest is standard FIPS 180-1
SHA-1 (verified dynamically against `hashlib` for lengths 0..100,
including the 55/56/64 block boundaries; `tests/seq.c` sequence 5 checks
the chained and one-shot forms agree).

Note: the stock `sha1`'s *return value* is its own stack canary (the
epilogue at 0x1cbe reloads r0 from the canary slot) — nondeterministic
per process.  The open replacement's return value is likewise
meaningless; only the digest output is compared in the tests.

## 9. Small helpers

* `get_ul(buf, off)` (0x1794): big-endian u32 load.
* `set_ul(v, buf, off)` (0x17ac): big-endian u32 store; leaves r0 = v, so
  it returns v.
* `cal_S(v, n)` (0x17be): `ror(v, 32-n)` = rotate left by `n & 31`.
* `cal_A2(v)` (0x17c6): rotate right by 2.
* `cal_P(...)` (0x17cc): **not fully decoded.**  Obfuscated arithmetic on
  up to six arguments with four literal pools (0x1820-0x182c); for
  all-zero arguments the stock blob returns 0x0ae2cc1a (dynamic).  No
  known caller (no import anywhere; reachable only via direct `dlsym`).
  The open replacement stubs it to return 0 — a documented divergence.

## 10. Log strings (exact, from rodata + dynamic)

| prio | tag | message |
|---|---|---|
| ERROR (6) | `[DRVB]` | `mtk_drvb_basechk: Check code result : [FF]\n` |
| ERROR (6) | `[DRVB]` | `mtk_drvb_basechk: Check code result : [F]\n` |
| WARN (5) | `[DRVB]` | `sec_drv_base_check: DRVB PROCESS STATUS = 0x%x` (no `\n`) |
| ERROR (6) | `[DRVB][EXT][UTIL]` | `tablet_sw_chk: DRVB CHECK PROCESS DONE ! STATUS (0x200b)\n` |
| ERROR (6) | `[DRVB][EXT][UTIL]` | `disp_only_chk: DRVB CHECK PROCESS DONE ! STATUS (0x2002)\n` |
| ERROR (6) | `[DRVB][EXT][UTIL]` | `disp_only_chk: DRVB CHECK0 PROCESS DONE ! STATUS (0x2000)\n` |
| WARN (5) | `[DRVB][EXT][UTIL]` | `sample_sp: sample_sp TEST...\n` / `sample_tb: sample_tb TEST...\n` |

The stock code passes these through `"%s: ..."` formats with the function
name as an argument; the rendered bytes are identical to the literals
above.  An unused format `"%s: DRVB CHECK0 PROCESS DONE ! STATUS (0x%x)\n"`
also exists at 0x371c (used by `disp_only_chk`'s value-check failure).

## 11. Start-up order and error paths

No init of its own: all state is zero-initialised .bss; the first
`sec_drv_base_check` with `a0&3 == 0` runs `mtk_drvb_basechk` (one devinfo
open), and with `a0>>2 != 0` additionally `platform_init` (two more
opens) and `platform_advchk` (one property read).  Repeat calls in the
same process reuse the `get_hw_code` cache and the `drvb_ok` marker (no
further devinfo opens) but still re-read the property (dynamic,
`tests/seq.c` sequences 3/4).  Error paths are the status codes of §4.2;
every one of them was produced dynamically at least once except 0x1005
(read error — the shim cannot make `read` fail on an emulated file;
**[guess]** the mapping from the disassembly at 0x174c) and 0x1010
(producer unknown).

## 12. Unknowns

* The real phone's devinfo entries 3, 20 and 47 (the emulated worlds use
  synthetic values; entry 20 = 0x321 is *accepted* by `check_platform`
  but whether the phone's actual code is one of the three accepted values
  is unknown — if it is not, every stock base check fails on the phone
  too, which would suggest the framework ignores the result).
* The producer of status 0x1010 and the caller-side consequences of a
  failed memcmp (statically linked framework code, not reversed).
* `cal_P` (stubbed), `ddr_type` (never written by any decoded code).
* What `disp_only_chk`'s 600/1024 bounds mean (display resolution
  check? **[guess]**).
