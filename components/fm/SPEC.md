# SPEC: the FM stack of the MT6737T keypad phone

Reference device: Ctyon CT07, MT6737T, 512 MB RAM, 240x320 SPI panel,
MT6328 PMIC, MT6625L combo chip (WMT: BT/WiFi/GPS/FM), arm64 MediaTek 3.18
kernel, 32-bit Android userspace, LineageOS 18.1 / Android 11.

This document describes the stock 32-bit ARM FM user-space libraries and the
`/dev/fm` kernel interface, from the evidence available here:

- **[blob addr]** - ELF virtual address in the stock `.so` (the `.text` and
  `.rodata` of `libfmjni.so` are identity mapped from file offset; addresses
  are the Thumb entry values printed by `readelf -sW --dyn-syms`);
- **[kern file:line]** - the phone's 3.18 kernel source in
  `drivers/misc/mediatek/fmradio/...`;
- **[A11 file:line]** - the LineageOS 18.1 tree `$T`;
- **[guess]** - marked guess with what would settle it.

No phone was attached. Nothing here was run on a phone. "Tested" in the
companion `SPEC.md` section 7 means the stock and replacement libraries were run under
`run32` against the same emulated `/dev/fm`.

---

## 1. Inventory: what makes up the FM stack

| file | size | role | evidence |
|---|---|---|---|
| `lib/libfmjni.so` | 41208 | the whole user-space FM stack: JNI entry points for `com.android.fmradio.FmNative`, ioctl marshalling and software seek/scan/RDS policy; opens `/dev/fm` itself | `readelf -sW --dyn-syms`; `/dev/fm` string in `.rodata`; `COM_open_dev` 0x3e45 |
| `lib/libfmcust.so` | 13856 | one function `CUST_get_cfg(struct CUST_cfg_ds*)`: reads one Android property and fills a 44-byte configuration | §3; `CUST_get_cfg` 0x865 |
| `priv-app/FMRadio/FMRadio.apk` | 660114 | MediaTek/AOSP `com.android.fmradio` app (`FmService`, `FmMainActivity`, `FmNative`) | APK classes; A11 source `$T/packages/apps/FMRadio` |
| `priv-app/FMRadio/lib/arm/libfmjni.so` | symlink | `-> /system/lib/libfmjni.so`; one copy of the library | `ls -l`; same file hash |
| `lib/libfmq.so` | 24344 | **not FM radio**: AOSP `system/libfmq` Fast Message Queue (HIDL) | strings `system/libfmq/FmqInternal.cpp` |
| `lib/hw/audio.primary.mt6737t.so` | 1138480 | second `/dev/fm` client: FM audio path, chip volume and I2S; opens `/dev/fm` and `/proc/fm` | `SPEC.md` of the audio component; `strings`; `/dev/fm` user |
| `etc/fmr/mt6627_fm_cust.cfg` | 9 lines | RX RSSI/deselect/soft-mute thresholds, de-emphasis, oscillator; read by the **kernel** | `mt6627_fm_config.c:141-165` |
| `etc/firmware/mt6627/mt6627_fm_v{1..5}_{patch,coeff}.bin` | v1: 1028+1092 B; v2-v5 empty/missing content | DSP patch and coefficient images; read and downloaded by the **kernel** | `mt6627_fm_lib.c:33-42, 467-560`; file sizes |
| `etc/permissions/ct07-fm-radio.xml` | - | maps `ACCESS_FM_RADIO` to gid `media`, because `/dev/fm` is `0660 media:media` | `ueventd.mt6735.rc:40`, `init.mt6735.rc:438-439` |
| `/dev/fm`, `/proc/fm` | char device | FM driver control node and state file | `fm_module.c:1403-1442`; `fm_main.c:1281-1318` |

There is **no FM HAL module** in `lib/hw/` and no FM daemon in `bin/` or
`xbin/`. `com.android.fmradio` loads `libfmjni.so` with `System.loadLibrary`
and calls its 16 native methods; `libfmjni.so` opens `/dev/fm` itself. The
kernel driver is built in (`CONFIG_MTK_FM=y`, `CONFIG_MTK_FM_CHIP="MT6625_FM"`,
`ct07_go_defconfig:253-256`), but its `module_init` is compiled out by
`-D MTK_WCN_REMOVE_KERNEL_MODULE` (`fmradio/Makefile:10`): `/dev/fm` and
`/proc/fm` are created when `wmt_loader` sends `COMBO_IOCTL_DO_MODULE_INIT` on
`/dev/wmtdetect` (`wmt_detect.c:133` -> `fm_drv_init.c:23-28` ->
`mtk_wcn_fm_init()` -> `fm_module.c:1500-1600`).

### 1.1 Android 11 tree and LineageOS MediaTek devices

- `$T/packages/apps/FMRadio` contains the MediaTek/AOSP app **and the same JNI
  sources** (`jni/fmr/fmr_core.cpp`, `common.cpp`, `fmr_err.cpp`,
  `libfm_jni.cpp`, `fmr.h`, `fm.h`; Apache-2.0). Its `jni/fmr/Android.mk`
  builds `libfmjni` as a 32-bit shared library linked against `libcutils`,
  `libdl`, `libmedia`, `liblog`; the app's `Android.mk` embeds it as
  `LOCAL_JNI_SHARED_LIBRARIES := libfmjni`.
- The device tree patches in `device-ct07/patches/lineage-18.1/packages/apps/FMRadio/`
  are app-side; the one that matters to the JNI is 0003: `powerUp` must pass
  `freq * 100` (10 kHz units), because `FMR_pwr_up` checks against
  `libfmcust`'s `low_band=8750`, `high_band=10800`. The **stock blob already
  contains `100.0f`** at 0x34d0 in `powerUp` (0x345c), so the replacement
  matches the blob with `freq * 100`.
- `$T/vendor/mediatek` has no analog-FM implementation; its only FM reference
  is `combo_loader/load_fm.c`, an `insmod mtk_fm_drv.ko` path that is dead on
  this kernel (built-in, no `.ko` in the phone tree).
- Qualcomm's open `vendor/qcom/opensource/libfmjni` + `fm-commonsys` +
  `fmapp2` use V4L2 `/dev/radio0` (`VIDIOC_*`), a completely different kernel
  interface; they are not usable here.
- Thus a MediaTek LineageOS 18.1 phone ships the `packages/apps/FMRadio` app
  and its `libfmjni.so`; the vendor `libfmcust.so` has no AOSP equivalent and
  is still needed (or replaced, §3). The phone's stock prebuilt app is the
  same package `com.android.fmradio`; its `FmNative` class has the same 16
  native methods as the A11 app source.

### 1.2 Who opens `/dev/fm`

| process | how | identity |
|---|---|---|
| `com.android.fmradio` | `libfmjni.so`: `COM_open_dev("/dev/fm",&fd)` -> `open("/dev/fm", O_RDWR)` 0x3e62; `FMR_open_dev` calls `COM_open_dev` at 0x1f39 | package uid; gets gid `media` through `ACCESS_FM_RADIO` |
| `audioserver` | `audio.primary.mt6737t.so` for chip volume/audio info/I2S selection | `media` gid (`audioserver.rc:4-5`) |
| `mnld` | reads `/proc/fm` only (FM/GPS coexistence) | no `/dev/fm` open |

---

## 2. `libfmjni.so` interface and behaviour

### 2.1 ELF and exports

- SONAME `libfmjni.so`; `NEEDED`: `libcutils.so`, `libmedia.so`, `liblog.so`,
  `libc++.so`, `libc.so`, `libm.so`, `libdl.so`. Imports include `dlopen`,
  `dlsym`, `dlerror`, `__open_2`, `close`, `ioctl`, `read`, `usleep`,
  `__android_log_print`, `strerror` and libc/libc++ runtime symbols.
- All non-JNI exports are C++ mangled global functions in the `FMR_*`
  (radio layer), `COM_*` (syscall layer) and `FM_interface_init` names, plus
  two data objects `fmr_data` (872 bytes at 0xa0c8, `.bss`/`.data` group) and
  `pfmr_data` (4 bytes at 0xa430). The 16 JNI functions (mangled C++ as
  `openDev`, `closeDev`, ...) and `JNI_OnLoad` are exported as well; the blob
  also exports `getAFList` even though it is not registered in the JNI table.
- Symbols with addresses used below (`.dynsym`):
  `FMR_init` 0x1e55, `FMR_get_cfgs` 0x1cf9, `FMR_open_dev` 0x1f39,
  `FMR_close_dev` 0x2119, `FMR_pwr_up` 0x2195, `FMR_pwr_down` 0x22ad,
  `FMR_tune` 0x2475, `FMR_seek` 0x2945, `FMR_seek_Channel` 0x25b1,
  `FMR_scan` 0x3025, `FMR_scan_Channels` 0x2c5d,
  `FMR_Soft_Mute_Tune` via `COM_Soft_Mute_Tune` 0x47c5,
  `COM_open_dev` 0x3e45, `COM_pwr_up` 0x3f7d, `COM_pwr_down` 0x4039,
  `COM_tune` 0x4479, `COM_seek` 0x4515, `COM_set_mute` 0x45ad,
  `COM_get_chip_id` 0x49c1, `COM_read_rds_data` 0x4a85,
  `COM_get_ps` 0x40fd, `COM_get_rt` 0x4291, `COM_get_pi` 0x43cd,
  `COM_active_af` 0x4b05, `COM_ana_switch` 0x4d3d,
  `COM_is_dese_chan` 0x4dc5, `COM_desense_check` 0x4e55,
  `COM_pre_search` 0x4765, `COM_restore_search` 0x4795,
  `COM_turn_on_off_rds` 0x48e1, `COM_is_rdsrx_support` 0x46b1,
  `COM_is_fm_pwrup` 0x4651, `COM_get_cqi` 0x4831,
  `FM_interface_init` 0x4edd, `JNI_OnLoad` 0x3ccd.

### 2.2 State and structures

`struct fmr_ds` (instance, 872 bytes; `fmr.h`) holds:

| offset | field | meaning |
|---|---|---|
| 0x00 | `int fd` | `/dev/fm` descriptor |
| 0x04 | `int err` | last error (never written by these functions; exported `FMR_seterr`) |
| 0x08 | `u16 cur_freq` | current frequency in 10 kHz units |
| 0x0a | `u16 backup_freq` | unused here |
| 0x10 | `void *custom_handler` | dlopen handle for `libfmcust.so` (cleared to NULL after load) |
| 0x14 | `struct CUST_cfg_ds cfg_data` (44 bytes) | filled by `CUST_get_cfg`; §3.2 |
| 0x40 | `struct fm_cbk_tbl tbl` (21 function pointers, 0x54 bytes) | filled by `FM_interface_init` |
| 0x94 | `CUST_func_type get_cfg` | cleared after use |
| 0x98 | `void *init_handler` | unused |
| 0x9c | `init_func_type init_func` | `FM_interface_init` |
| 0xa0 | `RDSData_Struct rds` (688 bytes) | latest kernel RDS data |
| 0x350 | `struct fm_hw_info hw_info` (20 bytes) | not filled by these functions |
| 0x364 | `fm_bool scan_stop` | software scan/seek stop flag |

Global `pfmr_data[1]` holds `&fmr_data` after `FMR_init`.

Kernel ABI structures used on the wire (exact layouts from the kernel headers):

- `struct fm_tune_parm` (6 bytes, `fm_main.h:64-70`): `u8 err; u8 band;
  u8 space; u8 hilo; u16 freq` (freq at offset 4, little-endian).
- `struct fm_seek_parm` (8 bytes, `fm_main.h:72-80`): same four bytes,
  `u8 seekdir; u8 seekth; u16 freq` at offset 6.
- `struct fm_softmute_tune_t` (12 bytes, `fm_main.h:299-303`): `s32 rssi`
  at 0, `u16 freq` at 4, `fm_bool valid` (enum = 32-bit int) at 8.
- `struct fm_desense_check_t` (8 bytes): `s32 freq` at 0, `s32 rssi` at 4.
- `struct fm_cqi_req` (12 bytes on 32-bit ARM): `u16 ch_num` at 0, `s32
  buf_size` at 4, `char *cqi_buf` at 8.
- `struct fm_i2s_info` (12 bytes): three s32 `status, mode, rate`.
- `struct fm_audio_info` (20 bytes): `aud_path` s32, `i2s_info` 12 bytes,
  `i2s_pad` s32, plus alignment (check `sizeof` in tests).
- `RDSData_Struct` / kernel `rds_t`: 688 bytes; offsets used by the blob:
  `PI` +0x18, `AF_Data.AF_Num` +0x1c, `PS_Data.PS[3]` +0x110, `RT_Data.
  TextData[3]` +0x1e2, `RT_Data.TextLength` +0x224, `event_status` +0x22a.
  These offsets follow from the kernel header `fm_rds.h:136-153` and the
  sizes of the preceding fields (`CT` 12 bytes, `RDSFlag` 12, PI 2, TP 1,
  PTY 1, two `rds_af_t` 108 each, etc.); the tests check the offset constants
  at compile time.

### 2.3 Start-up and JNI registration

`JNI_OnLoad(JavaVM *vm, void *reserved)` (0x3ccd):

1. `vm->GetEnv(&env, JNI_VERSION_1_4)`; failure returns `-1`.
2. `FindClass("com/android/fmradio/FmNative")` and `RegisterNatives` with
   exactly 16 methods:

   | Java name | signature | C++ symbol / behaviour |
   |---|---|---|
   | `openDev` | `()Z` | opens `/dev/fm`, checks chip id; true on 0 |
   | `closeDev` | `()Z` | `close(fd)`; true on 0 |
   | `powerUp` | `(F)Z` | `FMR_pwr_up((int)(freq*100))` |
   | `powerDown` | `(I)Z` | `FMR_pwr_down(type)` |
   | `tune` | `(F)Z` | `FMR_tune((int)(freq*10))` |
   | `seek` | `(FZ)F` | mute, software seek, return new freq in MHz |
   | `autoScan` | `()[S` | pre-search, software scan, restore, return channel table |
   | `stopScan` | `()Z` | sets `scan_stop=true`, no syscall |
   | `setRds` | `(Z)I` | ioctl RDS_ONOFF; returns 1 on success |
   | `readRds` | `()S` | read 688-byte RDS block; returns event status or 0 |
   | `getPs` | `()[B` | 8-byte programme service name or NULL |
   | `getLrText` | `()[B` | radio text bytes or NULL |
   | `activeAf` | `()S` | AF retune using `FM_IOCTL_GETCURPAMD` |
   | `setMute` | `(Z)I` | ioctl MUTE; returns 1 on success |
   | `isRdsSupport` | `()I` | ioctl RDS_SUPPORT; returns 1/0/-1 |
   | `switchAntenna` | `(I)I` | 0 long / 1 short; returns 0 ok, 1 fail, 2 unsupported |

   `FindClass`/`RegisterNatives` failure returns `-1`.
3. `g_idx = FMR_init()` (`FMR_MAX_IDX=1`). `FMR_init` (0x1e55): finds a free
   slot (if all used returns -1), sets `pfmr_data[idx]=&fmr_data`, zeroes
   `fmr_data`, calls `FMR_get_cfgs(idx)`, `FMR_chk_cfg_data(idx)`, sets
   `init_func=FM_interface_init` and calls it with `&tbl`. On any failure
   clears the slot and returns -1. Successful result is `JNI_VERSION_1_4`.
4. `FMR_get_cfgs` (0x1cf9): `dlopen("libfmcust.so", RTLD_NOW)` (bionic
   `RTLD_NOW=0`), `dlsym("CUST_get_cfg")`, calls it with `&cfg_data`, then
   sets `custom_handler=NULL`, `get_cfg=NULL` and returns 0, else logs and
   returns -1. The loaded handle is not closed.

`FM_interface_init` (0x4edd) fills `tbl` with:
`open_dev=COM_open_dev`, `close_dev=COM_close_dev`, `pwr_up=COM_pwr_up`,
`pwr_down=COM_pwr_down`, `tune=COM_tune`, `set_mute=COM_set_mute`,
`is_rdsrx_support=COM_is_rdsrx_support`, `turn_on_off_rds=
COM_turn_on_off_rds`, `get_chip_id=COM_get_chip_id`, `read_rds_data=
COM_read_rds_data`, `get_ps=COM_get_ps`, `get_rt=COM_get_rt`,
`active_af=COM_active_af`, `ana_switch=COM_ana_switch`, `desense_check=
COM_desense_check`, `soft_mute_tune=COM_Soft_Mute_Tune`, `pre_search=
COM_pre_search`, `restore_search=COM_restore_search`. `seek`, `scan`,
`stop_scan` remain NULL (software paths in `FMR_*` are used instead).

### 2.4 Radio layer (`FMR_*`) behaviour

All functions take `idx` (0); `FMR_ASSERT(x)` checks a pointer/callback and
returns `-ERR_INVALID_BUF` (-1001) if NULL. Error enum (`fmr.h:135-150`):
`ERR_SUCCESS=1000`; native errors are negative: `ERR_INVALID_BUF=-1001`,
`ERR_INVALID_PARA=-1002`, `ERR_STP=-1003`, `ERR_GET_MUTEX=-1004`,
`ERR_FW_NORES=-1005`, `ERR_RDS_CRC=-1006`, `ERR_INVALID_FD=-1007`,
`ERR_UNSUPPORT_CHIP=-1008`, `ERR_LD_LIB=-1009`, `ERR_FIND_CUST_FNUC=-1010`,
`ERR_UNINIT=-1011`, `ERR_NO_MORE_IDX=-1012`, `ERR_RDS_NO_DATA=-1013`,
`ERR_UNSUPT_SHORTANA=-1014`.

- `FMR_open_dev(idx)`: `open_dev("/dev/fm",&fd)`. If ret or fd<0 return ret.
  Then `FMR_get_chip_id(idx,&real_chip)`: `COM_get_chip_id` does `ioctl(
  GETCHIPID,&tmp_u16)`, copies `*chipid=(int)tmp` (even on error), returns
  ioctl ret; `FMR_get_chip_id` sets `*chipid=-1` if ioctl failed. If
  `cfg_data.chip != real_chip`, logs, calls `close_dev(fd)` and returns that
  close result (normally 0; the stock quirk is preserved).
- `FMR_close_dev(idx)`: `COM_close_dev(fd)` -> `close(fd)`, returns close's 0
  or -1.
- `FMR_pwr_up(idx,freq)`: if `freq < cfg.low_band || freq > cfg.high_band`
  returns `-ERR_INVALID_PARA` **without any syscall**. Else calls
  `pwr_up(fd, cfg.band, freq)` (ioctl POWERUP); logs error if ret nonzero; sets
  `cur_freq=freq` unconditionally.
- `FMR_pwr_down(idx,type)`: `pwr_down(fd,type)` (ioctl POWERDOWN with `int`).
- `FMR_tune(idx,freq)`: `tune(fd,freq,cfg.band)` (ioctl TUNE); sets
  `cur_freq=freq` unconditionally.
- `FMR_set_mute(idx,mute)`: logs if outside 0..1 but still calls
  `set_mute(fd,mute)` (ioctl MUTE).
- `FMR_is_rdsrx_support(idx,supt)`: calls `is_rdsrx_support`; on error sets
  `*supt=0`.
- `FMR_turn_on_off_rds(idx,onoff)`: `turn_on_off_rds(fd,onoff)`.
- `FMR_read_rds_data(idx,status)`: calls `read_rds_data(fd,&rds,status)`;
  logs `*status`.
- `FMR_get_ps/get_rt(idx,&p,&len)`: call `com_get_ps/get_rt` with
  `&fmr_data.rds`; return pointer into `fmr_data.rds` and length.
- `FMR_DensenseDetect(idx,ChannelNo,RSSI)`: `desense_check(fd,ChannelNo,
  RSSI) == 1` -> `fm_true`.
- `FMR_SevereDensense(ChannelNo,RSSI)`: `ChannelNo /= 10`; loops over
  `cfg.fake_chan->size`, and if `chan[i].freq == ChannelNo` returns true when
  `RSSI < chan[i].rssi_th`. Note that with the stock `libfmcust` table
  (`chan[i].freq` 9600, 10400, 10750) and a valid 10 kHz frequency (maximum
  10800, so `ChannelNo` after `/10` is at most 1080) the comparison never
  matches; this branch is effectively always false on the stock stack, and
  the replacement keeps it (SPEC.md section 7).
- `FMR_Seek_TuneCheck` (static) and `FMR_Seek_More` (static): software seek
  helper. For each candidate frequency: if `scan_stop` -> tune back to
  `cur_freq` and stop; else `soft_mute_tune`; if valid and not de-sense and
  not severe de-sense -> valid channel. `FMR_Seek_More` probes the next two
  channels of the same step and keeps a higher-RSSI neighbour.
- `FMR_seek(idx,start_freq,dir,&ret_freq)`: validates `7600 <= start_freq <=
  10800` else `-ERR_INVALID_PARA`; picks `seek_space` from cfg (`5` -> 5,
  `2` -> 20, otherwise 10); band bounds: Japan 7600..9600, Japan wide
  7600..10800, else UE 8750..10800; sets `scan_stop=false`; calls
  `FMR_seek_Channel`, which walks all frequencies wrapping around from
  `start_freq`, calling SOFT_MUTE_TUNE/DESENSE_CHECK/IS_DESE_CHAN ioctls; at
  the end if none found sets `*ret_freq=start_freq` and returns 0. (`dir`:
  1 means forward/up, 0 backward/down; `JNI seek` passes `isUp` as 1/0.)
- `FMR_Pre_Search`/`FMR_Restore_Search`: clear `scan_stop`, then
  `ioctl(fd, PRE_SEARCH/RESTORE_SEARCH, 0)` (no pointer argument; the kernel
  ignores the value). Return 0 regardless of ioctl result.
- `FMR_scan(idx,tbl,&max_cnt)`: software scan over the band with 100 kHz
  step (or 50/200 per cfg), Spacing defined as above; calls
  `FMR_scan_Channels` (which loops each frequency, SOFT_MUTE_TUNE, DESENSE,
  severe de-sense, adjacent-channel choice and optional RSSI sort according
  to `cfg.scan_sort`), then divides valid frequencies by 10 and returns them
  as `uint16_t` MHz*10 values in `tbl`; 0 on success or -1 if none/stopped.
- `FMR_stop_scan(idx)`: sets `scan_stop=true`, returns 0; no syscall.
- `FMR_active_af(idx,&ret_freq)`: calls `active_af`; if ret 0 and new freq
  differs, updates `cur_freq`.
- `FMR_ana_switch(idx,antenna)`: only if `cfg.short_ana_sup == true` calls
  `ana_switch(fd,antenna)`; otherwise returns `-ERR_UNSUPT_SHORTANA` and does
  not call the ioctl. With the stock `CUST_get_cfg`, `short_ana_sup = 1`, so
  the ioctl is issued.
- `FMR_strerr()` returns a pointer to a static string of the last `err`
  (`"0"` after startup); `FMR_seterr(int)` stores it.

### 2.5 Callback layer (`COM_*`) ioctl mapping

Every request is `_IOWR(0xf5, nr, <pointer type>)` so the number is
`0xc004f500 + nr`, except `FM_IOCTL_PRE_SEARCH`/`RESTORE_SEARCH` which are
still `_IOWR(..., int32_t)` = `0xc004f52d/2e` and `STOP_SCAN` `_IO` =
`0x0000f509` (not used by this blob). The blob builds the request word at
each call site; the mapping is confirmed against `fm_ioctl.h:8-87` and the
kernel dispatch `fm_module.c:106-1186`.

| function | request (nr) | argument bytes sent | kernel copy back / return |
|---|---|---|---|
| `COM_open_dev` | `open("/dev/fm", O_RDWR)` (`__open_2` in blob) | path, flags=2 | fd, or ret `-ERR_INVALID_FD` and fd=-1 |
| `COM_close_dev` | `close(fd)` | - | close result |
| `COM_pwr_up(fd,band,freq)` | `POWERUP` (0) | 6-byte `fm_tune_parm`: err=0,band,space=1,hilo=0,freq u16 | 6 bytes copied back, err=0 on success; ioctl ret |
| `COM_pwr_down(fd,type)` | `POWERDOWN` (1) | 4-byte int type | ioctl ret |
| `COM_tune(fd,freq,band)` | `TUNE` (2) | 6-byte tune parm (same fill as pwr_up) | 6 bytes copied back; ioctl ret |
| `COM_seek(fd,&freq,band,dir,lev)` | `SEEK` (3) | zeroes only first 6 bytes then fills band, hilo=0, space=1, seekdir (`dir==1`->0/UP, `dir==0`->1/DOWN), seekth=lev, freq u16 | 8 bytes copied back; on ret 0 `*freq=parm.freq` (kernel divides by 10 for non-50k space) |
| `COM_set_mute(fd,mute)` | `MUTE` (6) | 4-byte int mute | ioctl ret |
| `COM_is_fm_pwrup(fd,&pwrup)` | `IS_FM_POWERED_UP` (24) | 4-byte pointer to int | 4 bytes 0/1; ret |
| `COM_is_rdsrx_support(fd,&supt)` | `RDS_SUPPORT` (19) | 4-byte int support initialized -1 | kernel writes 1 (`FM_RDS_ENABLE`), ret 0; fd<0 -> `-ERR_INVALID_FD`, *supt=-1; ioctl error -> *supt=0 |
| `COM_turn_on_off_rds(fd,onoff)` | `RDS_ONOFF` (18) | 2-byte u16 (1 or 0) | ret |
| `COM_get_chip_id(fd,&chipid)` | `GETCHIPID` (10) | 2-byte u16 tmp=0 | kernel writes chip id (0x6627); `*chipid=tmp` even on error |
| `COM_read_rds_data(fd,rds,&status)` | `read(fd, rds, 688)` | - | if exactly 688 bytes: `event_status=rds->event_status`, `*status=event_status`, return 0; else return `-ERR_RDS_NO_DATA` |
| `COM_get_pi(fd,rds,&pi)` | none | - | if `event_status & 0x02`: `*pi=rds->PI` ret 0; else `*pi=(-1)` ret `-ERR_RDS_NO_DATA` |
| `COM_get_ps(fd,rds,&ps,&len)` | none | - | if `event_status & 0x08`: `*ps=&PS_Data.PS[3][0]` offset 0x110, `*len=8`, replace bytes outside 0x20..0x7e with space in place; else NULL/0 and `-ERR_RDS_NO_DATA` |
| `COM_get_rt(fd,rds,&rt,&len)` | none | - | if `event_status & 0x40`: `*rt=&RT_Data.TextData[3][0]` offset 0x1e2, `*len=RT_Data.TextLength` offset 0x224, replace invalid chars with space; else NULL/0 and `-ERR_RDS_NO_DATA` |
| `COM_Soft_Mute_Tune(fd,para)` | `SOFT_MUTE_TUNE` (63) | 12-byte `fm_softmute_tune_t` with only `freq` copied from para; rssi/valid stack garbage | kernel fills rssi/valid; on ioctl ret nonzero return ret; else `para->valid=value.valid`, `para->rssi=value.rssi`, return 0 |
| `COM_is_dese_chan(fd,freq)` | `IS_DESE_CHAN` (42) | 4-byte int freq | kernel overwrites with 0/1; if ret<0 return ret else return that value |
| `COM_desense_check(fd,freq,rssi)` | `DESENSE_CHECK` (64) | 8-byte `fm_desense_check_t` | kernel returns 0/1 as syscall return (not copy-back); if ret<0 return ret else ret |
| `COM_ana_switch(fd,antenna)` | `ANA_SWITCH` (30) | 4-byte int antenna | ret |
| `COM_pre_search(fd)` | `PRE_SEARCH` (45) | arg=0 | ret |
| `COM_restore_search(fd)` | `RESTORE_SEARCH` (46) | arg=0 | ret |
| `COM_get_cqi(fd,num,buf,buf_len)` | `CQI_GET` (39) | 12-byte `fm_cqi_req` (ch_num clamped 0..255, buf_size=ch_num*12, cqi_buf=buf) | returns 0 on ioctl >=0 else -1; invalid buf returns -1 before ioctl |
| `COM_active_af(fd,rds,band,cur,&ret)` | `GETCURPAMD` (14), `TUNE` (2), `RDS_ONOFF` (18) | see below | see below |

`COM_active_af` (0x4b05), when `rds->event_status & RDS_EVENT_AF` (0x80) is
set: reads current PAMD via `ioctl(GETCURPAMD, &u16)`; if PAMD < 8, switches
RDS off (`RDS_ONOFF`=0), clamps `AF_Data.AF_Num` to <=25, loops the
`AF_Data.AF[1][i]` list: for each frequency != current it sends `TUNE`
(fm_tune_parm band=band, hilo=0, space=1), sleeps 250 ms (`usleep`), reads
`GETCURPAMD`, and keeps the best frequency if PAMD > initial; if the best
PAMD > 12 and best freq != 0 tunes there, else re-tunes original; switches
RDS on (`RDS_ONOFF`=1). If PAMD >= 8 it logs and leaves frequency unchanged.
If the AF event bit is clear, sets `*ret_freq=0` and returns
`-ERR_RDS_NO_DATA`. Return `*ret_freq=cur_freq`.

`COM_is_rdsrx_support` / `COM_turn_on_off_rds` etc pass local variables /
stack structs; the tests compare the bytes received by the emulated kernel,
so exact stack padding is not part of the interface (only the fields the
kernel reads and the copied-back bytes are compared).

### 2.6 Files, sockets, properties, threads

- Files: `/dev/fm` only (opened O_RDWR) plus `dlopen("libfmcust.so")` and
  property read inside it. No sockets, no threads created by the library, no
  alarm handler (the `signal` call is commented out in source).
- Properties: `libfmjni` itself reads none; `libfmcust` reads the property
  named by `chipid_property` in `fm.conf`, default `persist.mtk.wcn.combo.chipid`
  (§3, CONFIG.md).
- Logs: tag `FMLIB_COM`, `FMLIB_CORE`, `FMLIB_ERR`, `FMLIB_JNI`,
  `FMLIB_CUST`; logs are diagnostic and not part of the binary contract.

---

## 3. `libfmcust.so`

### 3.1 ELF

- 13856 bytes, ELF32 ARM, stripped, SONAME `libfmcust.so`; `NEEDED`:
  `libcutils.so`, `libc++.so`, `libdl.so`, `libc.so`, `libm.so`.
- Exactly one defined dynamic symbol: `CUST_get_cfg` at 0x864 (Thumb entry
  0x865), size 528 bytes. Everything else in `.text` is statically linked
  `libc++abi` unwind code.
- Imports include `property_get`, `strcmp`, `__xlog_buf_printf` (MediaTek
  xlog extension; A11 device tree has a compatibility patch for `liblog`),
  `memset`, `__stack_chk_fail`, and libc runtime symbols. No `open`, `read`,
  `write`, `ioctl`, `socket` imports.

### 3.2 Behaviour of `CUST_get_cfg(void *cfg)`

`cfg` is `struct CUST_cfg_ds` (44 bytes on 32-bit ARM, `fmr.h:65-78`):

| offset | type | written value | name / use |
|---|---|---|---|
| 0 | int16 | chip id from property table below, default `0x6627` | `chip`; compared with `FM_IOCTL_GETCHIPID` |
| 4 | int32 | 1 | `band` = `FM_BAND_UE` (87.5..108 MHz) |
| 8 | int32 | 8750 (`0x222e`) | `low_band` = 87.50 MHz in 10 kHz units |
| 12 | int32 | 10800 (`0x2a30`) | `high_band` = 108.00 MHz |
| 16 | int32 | 1 | `seek_space` (100 kHz) |
| 20 | int32 | 80 (`0x50`) | `max_scan_num` |
| 24 | int32 | 4 | `seek_lev` |
| 28 | int32 | 0 | `scan_sort` (`FM_SCAN_SORT_NON`) |
| 32 | int32 | 1 | `short_ana_sup` (true: short antenna switch supported) |
| 36 | int32 | -102 (`-102`) | `rssi_th_l2` (short-antenna RSSI threshold) |
| 40 | pointer | `&static_descriptor` | `fake_chan` |

The static descriptor at `.bss` 0x4028 is `{ int size=3; struct
fm_fake_channel *chan; }`, with `chan` -> `.data` 0x4004 holding three
12-byte `{ int freq; int rssi_th; int reserve; }` records:
`(9600, -107, -1)`, `(10400, -107, -1)`, `(10750, -224, -1)` (96.00, 104.00,
107.50 MHz with thresholds). These are the severe de-sense entries used by
`FMR_SevereDensense`. The records and the 16-row property table below exist
only inside the stock binary, so the replacement gets them from the user's
own `libfmcust.so` through `tools/fm-extract.py` at build/test time; no table
is committed.

`CUST_get_cfg` first stores `(u16)-1` at `cfg+0`, calls
`property_get("persist.mtk.wcn.combo.chipid", buf, NULL)` into a 92-byte
stack buffer (`.bss` stack check canary used), and if non-empty compares the
string against 16 literals in order:

`0x6628`->0x6628, `0x6620`->0x6620, `0x6572`->0x6627, `0x6582`->0x6627,
`0x6592`->0x6627, `0x8127`->0x6627, `0x6752`->0x6627, `0x0321`->0x6627,
`0x0335`->0x6627, `0x0337`->0x6627, `0x6735`->0x6627, `0x8163`->0x6627,
`0x6755`->0x6627, `0x0326`->0x6627, `0x6580`->0x6580, `0x6630`->0x6630.
If none matches or property is empty, logs and stores `0x6627`. Then fills
the rest of the struct and the static descriptor above. Every log entry has
tag `FMLIB_CUST` and level 4; the log text is not part of the contract.
The replacement reads the same fields from the phone's run-time `fm.conf`
through `common/config` (values in CONFIG.md; the reference phone uses the
platform defaults), and reads the property named by `chipid_property`.

On this phone `wmt_loader` writes `persist.mtk.wcn.combo.chipid` as `0x0321`
(MT6735 family), mapping to FM chip id `0x6627`, which matches the
`etc/firmware/mt6627` directory and `fm_open()`'s chip-id table
(`fm_main.c:263-280`).

---

## 4. `/dev/fm`: kernel interface and behaviour

### 4.1 Driver and device node

- Driver directory `drivers/misc/mediatek/fmradio`; `Makefile:10` adds
  `-D MTK_WCN_REMOVE_KERNEL_MODULE`; with `CONFIG_MTK_FM_CHIP="MT6625_FM"`
  (`ct07_go_defconfig:256`, `Makefile:48-60`) it compiles the `mt6627`
  sources with `-DMT6627_FM -DMT6625_FM`. `mt6627_pwruppmcu` accepts chip
  register 0x6625 or 0x6627 and maps both to id 0x6627
  (`mt6627_fm_lib.c:719-726`).
- `fm_dev_init`/`fm_cdev_setup` (`fm_module.c:1370-1442`): dynamic major,
  `alloc_chrdev_region`, `cdev_init(&fm_ops)`, `cdev_add`, `class_create(
  "fm")`, `device_create(..., "fm")` -> `/dev/fm`; `/proc/fm` via
  `proc_create("fm", 0444, ...)` and its read reports `1\n` when RX is on,
  `2\n` when TX on, else `0\n` (`fm_module.c:1281-1318`). Init runs when
  `wmt_loader` issues `COMBO_IOCTL_DO_MODULE_INIT` (`wmt_detect.c:133` ->
  `fm_drv_init.c:23-28` -> `mtk_wcn_fm_init`); `module_init` is compiled out.
- File operations (`fm_module.c:43-52`): `.open=fm_ops_open`,
  `.read=fm_ops_read`, `.llseek=fm_ops_lseek`, `.unlocked_ioctl=
  fm_ops_ioctl`, `.compat_ioctl=fm_ops_compat_ioctl`, `.release=
  fm_ops_release`, `.flush=fm_ops_flush`.
- `open` calls `fm_open` (`fm_main.c:241-317`): if chip not on, queries WMT
  chip id (`mtk_wcn_wmt_chipid_query`) and selects the low-level ops table
  (`0x0321` -> MT6627, chip_id=0x6627), configures EINT; returns 0.
- `read` (`fm_module.c:1212-1238` -> `fm_main.c:379-413`): requires an
  open file and `len >= sizeof(rds_t)` (688) and buffer non-NULL; if buffer
  too small returns 0. If the driver's `rds_event` has `FM_RDS_DATA_READY`
  (1), copies 688 bytes of `rds_t` to user, then clears `event_status` in
  the driver's copy and resets the event; returns 688. If no event returns
  0. (Thus the user copy retains the event bits that were set; a second
  read without a new event returns 0.)
- `lseek` (`fm_module.c:1200-1210`): `SEEK_END` (2) -> `fm_hwscan_stop(fm)`
  (stop hardware scan if scanning); `SEEK_SET` (0) -> sends
  `FM_RDS_DATA_READY` event on `fm->rds_event`; returns the offset argument.
  Any other whence does nothing and returns `off`.
- `release` only clears `filp->private_data`; `flush` calls `fm_close`
  (EINT pin GPIO, no power down).
- `ioctl` (`fm_module.c:91-1190`): if FW subsystem reset is in progress
  returns `-FM_ESRST` (-8? see `fm_err.h`: `FM_ESRST` is enum 1008 -> -1008?
  The enum is `FM_ERR_BASE=1000` then `FM_EOK=1000`, `FM_EBUF=1001`,
  `FM_EPARA=1002`, `FM_ELINK=1003`, `FM_ELOCK=1004`, `FM_EFW=1005`,
  `FM_ECRC=1006`, `FM_EWRST=1007`, `FM_ESRST=1008`; kernel returns negative
  of these, e.g. -1008). Unknown request -> `-EPERM` (`fm_module.c:1184-1185`).
  `compat_ioctl` remaps 32-bit `COMPAT_FM_IOCTL_GET_AUDIO_INFO` (size 4) to
  `FM_IOCTL_GET_AUDIO_INFO` and all other commands by keeping low byte and
  the `0xffffff00` of `FM_IOCTL_POWERUP` (`fm_module.c:68-88`), which is how
  32-bit userspace on arm64 reaches the same handlers.

### 4.2 Ioctl numbers and argument handling

Magic `0xf5`; all `_IOWR` with pointer type => `0xc004f500+nr`, except as
noted (`fm_ioctl.h:8-92`):

| nr | name | request | kernel handler and behaviour |
|---|---|---|---|
| 0 | `POWERUP` | 0xc004f500 | copy 6-byte `fm_tune_parm`; `fm_powerup` (state RX_ON, runs core power-up, sets `parm->err=0`, current freq) then `fm_tune` (rampdown, clear RDS if freq changed, setfreq) and copy 6 bytes back; returns 0 if both succeed. |
| 1 | `POWERDOWN` | 0xc004f501 | copy 4-byte int `type`; type==1 power-down TX, else `pwrdown_flow` (RDS off, state OFF, `pwrdownseq`); if OFF and chipon calls `pwroff`; returns sequence ret. |
| 2 | `TUNE` | 0xc004f502 | copy 6-byte parm; if not RX_ON sets `parm->err=FM_BADSTATUS` and returns `-EPERM` without copy-back; else rampdown, clear RDS if freq differs, setfreq; on setfreq failure `err=FM_TUNE_FAILED` and returns `-FM_EFW` (-1005); success copies 6 bytes back and ret 0. |
| 3 | `SEEK` | 0xc004f503 | copy 8-byte `fm_seek_parm`; if not RX_ON -> err=FM_BADSTATUS, return -EPERM; requires `bi.seek` non-NULL (mt6627 low ops leaves `seek` compiled out in this build, `mt6627_fm_lib.c:1565-1568` is inside `#if 0`; `fm_seek` returns `-FM_EPARA` (-1002) when NULL); when implemented: band/freq range validated, `bi.seek`, on result adjusts `freq /= 10` if `space != 50K` and `fm_get_channel_space(freq)==1`, copies 8 bytes back. |
| 4 | `SETVOL` | 0xc004f504 | copy u32, `fm_setvol`: only RX_ON else -EPERM; clamp to 15, `bi.volset`, returns 0. |
| 5 | `GETVOL` | 0xc004f505 | if RX_ON `bi.volget` writes u32 to user; else -EPERM. |
| 6 | `MUTE` | 0xc004f506 | copy u32; if not RX_ON -EPERM; else `bi.mute(bmute!=0)`, returns 0. |
| 7 | `GETRSSI` | 0xc004f507 | if RX_ON `bi.rssiget`, writes s32; else -EPERM. |
| 8 | `SCAN` | 0xc004f508 | copy fm_scan_parm; `bi.scan` is not set (#if 0); returns error. |
| 9 | `STOP_SCAN` | 0x0000f509 | `_IO`: no data copy; not implemented in blob but `lseek(SEEK_END)` calls hwscan stop. |
| 10 | `GETCHIPID` | 0xc004f50a | `fm_chipid_get` copies `fm->chip_id` (u16) to user; ret 0. Set at open: 0x6627 for this phone. |
| 11 | `EM_TEST` | 0xc004f50b | copy `fm_em_parm`, `bi.em`, ret. |
| 12 | `RW_REG` | 0xc004f50c | copy `fm_ctl_parm`, read/write low-level register; read copies struct back. |
| 13 | `GETMONOSTERO` | 0xc004f50d | `bi.msget` copies u16; error if false. |
| 14 | `GETCURPAMD` | 0xc004f50e | `bi.pamdget` copies u16 PAMD value; used by `COM_active_af`. |
| 15-17 | `GETGOODBCNT`/`GETBADBNT`/`GETBLERRATIO` | ...0f/0x10/0x11 | copy u16 from RDS counters. |
| 18 | `RDS_ONOFF` | 0xc004f512 | copy u16; only RX_ON else -EPERM; `ri.rds_onoff`; error -EPERM if low-level false; enables/disables RDS BLER check. |
| 19 | `RDS_SUPPORT` | 0xc004f513 | always copies `s32 FM_RDS_ENABLE` (1) to user, ret 0. |
| 20-22 | TX power-up/tune/RDS | ...514-516 | transmit; not used and out of scope for receive-only replacement. |
| 23 | `RDS_SIM_DATA` | 0xc004f517 | test hook, handler not shown? returns? unknown; not used by blob. |
| 24 | `IS_FM_POWERED_UP` | 0xc004f518 | copies u32 `(chipon && pwr_state != OFF) ? 1 : 0`. |
| 25-28 | TX support/state/scan | ...519-51c | transmit/test paths, not used. |
| 29 | `OVER_BT_ENABLE` | 0xc004f51d | copy s32, `bi.fm_via_bt`, ret. |
| 30 | `ANA_SWITCH` | 0xc004f51e | copy s32 antenna; sets `fm->ana_type`; only if RX_ON or TX_ON calls `bi.anaswitch(antenna)`; returns its ret (0 on success; `mt6627_SetAntennaType` writes ANTENNA_TYPE bit in `FM_MAIN_CG2_CTRL`). |
| 31 | `GETCAPARRAY` | 0xc004f51f | copies s32 capacitor array value. |
| 32 | `GPS_RTC_DRIFT` | 0xc004f520 | copy struct; requires chipon; returns `fm_get_gps_rtc_info`; used by GPS coexistence. |
| 33 | `I2S_SETTING` | 0xc004f521 | copy `fm_i2s_setting` (3 s32); `bi.i2s_set` is not set (#if 0) -> `-FM_EPARA`. Used by audio HAL path. |
| 34 | `RDS_GROUPCNT` | 0xc004f522 | copy `rds_group_cnt_req_t`; read/write/reset counters; copies back. |
| 35 | `RDS_GET_LOG` | 0xc004f523 | copies `rds_raw_t`; raw log. |
| 36 | `SCAN_GETRSSI` | 0xc004f524 | handler is commented out, returns 0 without copy. |
| 37 | `SETMONOSTERO` | 0xc004f525 | arg value (not pointer); `bi.msset`. |
| 38 | `RDS_BC_RST` | 0xc004f526 | reset RDS block counters. |
| 39 | `CQI_GET` | 0xc004f527 | copy `fm_cqi_req`; validates `ch_num*12 <= buf_size` and non-NULL buf else `-FM_EPARA`; allocates buffer, `fm_cqi_get`: `bi.cqi_get` is NULL in this build -> `-FM_EPARA`; copies results to `cqi_buf` on success. |
| 40 | `GET_HW_INFO` | 0xc004f528 | `fm_get_hw_info`; default chip_id 0x66ff, eco 0, rom 1, patch 0x100 then `mt6627_hw_info_get` overrides chip/eco/patch/rom; copies 20-byte `fm_hw_info`. |
| 41 | `GET_I2S_INFO` | 0xc004f529 | `bi.i2s_get` copies 3 s32 status/mode/rate. |
| 42 | `IS_DESE_CHAN` | 0xc004f52a | copy s32 freq (cast to u16), `fm_is_dese_chan`: `mt6627_is_dese_chan` checks the 12-entry scan-dese list (`mt6627_fm_lib.c:1744-1777`, e.g. 6910, 7680, 7800, 9210, 9220, 9230, 9600, 9980, 9990, 10400, 10750, 10760; if freq < 6400 multiply by 10), returns 1 if listed else 0; copies result back as s32; ret 0. |
| 43-44 | `TOP_RDWR`/`HOST_RDWR` | ...52b/52c | register read/write used by factory/eng paths, not blob. |
| 45 | `PRE_SEARCH` | 0xc004f52d | ignores arg; if `bi.pre_search` and state RX_ON -> `mt6627_pre_search` (RampDown, disable audio I2S), else `-FM_EPARA`; ret. |
| 46 | `RESTORE_SEARCH` | 0xc004f52e | ignores arg; RX_ON -> `mt6627_restore_search` (RampDown, enable I2S), else -FM_EPARA. |
| 47 | `SET_SEARCH_THRESHOLD` | 0xc004f52f | copy struct; `bi.set_search_th` sets long RSSI/desense/SMG thresholds. |
| 48 | `GET_AUDIO_INFO` | 0xc004f530 | `fm_get_aud_info`: copies `fm_audio_info_t` from `mt6627_fm_config.aud_cfg` (`aud_path=FM_AUD_I2S(1), i2s_info={OFF(1), MASTER(0), 32K(0)}, i2s_pad=CONN(0)` by default from `MT6627fm_cust_config_default`, `mt6627_fm_config.c:84-109`; the phone's `etc/fmr/mt6627_fm_cust.cfg` sets only RX thresholds/deemphasis/osc, not audio). Copies 20-byte struct to user, ret 0. Audio HAL uses this to choose analog/I2S path. |
| 49-50 | FM status | ...531/532 | `fm_status_t {int which; bool stat;}` set/get status. |
| 60-62 | SCAN_NEW/SEEK_NEW/TUNE_NEW | ...53c-53e | newer compact API (not used by blob); params have lower/upper/space/ret/etc. |
| 63 | `SOFT_MUTE_TUNE` | 0xc004f53f | copy 12-byte `fm_softmute_tune_t`; if not RX_ON sets `valid=false`, returns -EPERM; else `mt6627_soft_mute_tune(freq,&rssi,&valid)` (chip CQI check with thresholds in `mt6627_fm_config`: long RSSI -296, PAMD -12, MR -67, ATDC 3496, PRX 64, SMG 16421; sets valid true if RSSI>=th and PAMD<=th and ...), copies rssi/freq/valid back; ret 0 on success or -EPERM if low-level false. |
| 64 | `DESENSE_CHECK` | 0xc004f540 | copy 8-byte `fm_desense_check_t`; `mt6627_desense_check(freq,rssi)`: if `is_dese_chan(freq)` and `rssi < desene_rssi_th` (phone cfg file has -240; compiled default -258) returns 1 else 0; syscall return value is that 0/1. |
| 0xff | `DUMP_REG` | 0xc000f5ff? `_IO(0xf5,0xff)` = 0x0000f5ff | dump chip regs. |

The `mt6627` low-level ops in this build: `pwron/pwroff/pwrupseq/pwrdownseq`,
`setfreq`, `mute`, `rampdown`, `volget/volset`, `msget/msset`, `pamdget`,
`anaswitch`, `caparray_get`, `hwinfo_get`, `i2s_info_get`, `is_dese_chan`,
`softmute_tune`, `desense_check`, `pre_search`, `restore_search`, `get_aud_info`
are present (`mt6627_fm_lib.c:1547-1596`). `seek`, `seekstop`, `scan`,
`cqi_get`, `scanstop`, `i2s_set` are inside `#if 0` and therefore NULL, so the
corresponding ioctl handlers return `-FM_EPARA` on this phone. The blob's
software seek/scan and RDS parsing avoid those dead ioctls.

### 4.3 Firmware and config

`mt6627_fm_lib.c:33-42` names the v1..v5 patch/coeff files under
`etc/firmware/mt6627/`; `mt6627_get_patch_path`/`coeff_path` select by DSP
ROM version and fall back one entry if a file is missing
(`:467-519`). Only v1 has real bytes on this phone (1028-byte patch, 1092-byte
coeff); v2..v5 are empty/truncated. The files are command streams
downloaded over the WMT/STP link by the kernel (`mt6627_DspPatch`), not mapped
in userspace. `etc/fmr/mt6627_fm_cust.cfg` is opened relative by
`MT6627fm_cust_config_setup` (`mt6627_fm_config.c:141-165`); it overrides
`FM_RX_DESENSE_RSSI_MT6627=-240` (compiled default -258), while the other
four values equal the defaults (`FM_RX_RSSI_TH_LONG/SHORT=-296`, SMG=16421,
deemphasis=0, osc=0).

### 4.4 Unused / not implemented by this task

Transmit ioctls (`POWERUP_TX`, `TUNE_TX`, `RDS_TX`, TX support/scan/enable)
are never called by `libfmjni` and are deliberately not implemented in the
replacement or tested; FM TX must not be enabled by this stream.

---

## 5. Audio routing: request for the audio component

FM audio is **not** routed by `libfmjni`; the open audio HAL
(`mtk-oss/components/audio`) must do it.  The request is recorded in
`components/fm/AUDIO.md`; it does not edit the audio component.  In summary:

- the FM chip's audio output path is returned by
  `FM_IOCTL_GET_AUDIO_INFO` (`0xc004f530`, `fm_ioctl.h:79`, kernel
  `fm_module.c:1016-1033` -> `fm_main.c:1334-1347` -> default
  `aud_path=FM_AUD_I2S`, I2S status OFF/MASTER/32K, pad CONN from
  `mt6627_fm_config.c:84-109`);
- the kernel has separate FM audio links: `FM_I2S_RX_Playback` card 0 device
  21 (`mt_soc_machine.c:1062-1076`, stream `FM_I2S_Playback`), `FM_MRGTX_Playback`
  device 14 (`mt_soc_dai_stub.c:392-400`, 44100 Hz only), and FM_I2S capture
  device 22; the stock audio HAL has classes `AudioALSAFMController`,
  `AudioALSACaptureHandlerFMRadio`, `AudioALSAStreamOut` FM paths and `WCNChipController`,
  and its only `/dev/fm` call at FM stream open is `FM_IOCTL_GET_AUDIO_INFO`;
- the audio HAL should route `AUDIO_DEVICE_OUT_FM` / `AUDIO_DEVICE_IN_FM_TUNER`
  over the FM I2S path (device 21/22, 44.1 kHz stereo) when digital FM is
  selected, or the analog FM path through the codec/mixer corresponding to the
  kernel's FM RX analog switches, and must not implement chip control itself.

---

## 6. Deliberate differences and unknowns

### Deliberate differences from the stock blobs

None in functional behaviour.  The replacement is intended to be a
behavioural match for the stock `libfmjni.so`/`libfmcust.so` on this phone,
including the quirks listed above (`powerUp` x100, `getAFList` returning an
empty short array because it is not registered, `FMR_open_dev` returning the
close result on a chip-id mismatch, software scan/seek, `COM_seek`'s first
6-byte clear).  Logging text is not guaranteed identical: the replacement
logs through `__android_log_print` instead of MediaTek's `__xlog_buf_printf`,
because it must not depend on the vendor xlog extension and log text is
diagnostic only.  The tests compare return values, data returned to callers,
and the complete `/dev/fm` syscall trace including ioctl request numbers and
argument bytes.

The component ships its own `libfmjni.so` instead of relying on the open JNI
source in `$T/packages/apps/FMRadio/jni/fmr`.  The tree source differs from
the stock blob in two observable ways: `powerUp` multiplies MHz by 10
(`FMR_pwr_up` and the customer `low_band = 8750` require 10 kHz units, i.e.
`freq * 100`), and `COM_active_af` sends an uninitialised `fm_tune_parm.err`
byte to the kernel.  Both are fixed here; the differential tests exercise
the stock blob and this source on the same 16-method JNI contract.

### Unknowns and what would settle them

| question | how to settle |
|---|---|
| Which DSP ROM version the MT6625L reports, hence which patch/coeff files load (v1 is the only pair with data on this phone) | boot the phone and read `dmesg | grep -i mt6627`, or call `FM_IOCTL_GET_HW_INFO` (nr 40) on the phone |
| Does the stock stack complete power-up on this exact chip/board? | the emulated `/dev/fm` answers success; a phone boot/logcat of `FMR_pwr_up` and `/proc/fm` would settle real hardware |
| Real FM audio routing path and mixer controls used by `audio.primary.mt6737t.so` for analog vs I2S FM (the audio component request) | run the stock audio HAL with a fake `/dev/fm` and capture ioctls/PCM/mixer controls on the phone; `audio.primary` disassembly only exposes strings and ioctl requests 0xc004f504/0xc004f530 |
| Exact I2S setting values selected by the audio HAL (`FM_IOCTL_I2S_SETTING` is compiled out in the kernel, so it returns -1002 anyway in this build) | inspect `vendor/mediatek` audio source for a matching chip, or a phone trace |
| Does the stock app ever call the unregistered `getAFList`? | app Java source has the call commented out (`libfm_jni.cpp`); not part of the 16-method JNI table |
| Whether `FM_IOCTL_SEEK` / `FM_IOCTL_CQI_GET` / `FM_IOCTL_I2S_SETTING` are ever reached on this phone | kernel source shows their low-level callbacks compiled out; blob uses software scan/seek and does not call them. A phone trace would confirm |
| Full register-level chip behaviour behind SOFT_MUTE_TUNE / GETCURPAMD / RDS | firmware/DSP code; the kernel source gives the command protocol and threshold logic, the test world uses a deterministic model documented in `SPEC.md` section 7 |

---

# 7. Emulated `/dev/fm` world against the real kernel

This audit checks the world the FM differential tests run in, not only the two
implementations. The tests run the stock `libfmjni.so`/`libfmcust.so` from
`$MTKOSS_SYSROOT` and the replacements from `components/fm/src` under
`run32` with `components/fm/tests/fmrec.so` preloaded. Every answer the shim
gives for `/dev/fm` is listed below with the kernel line that gives the same
answer on the phone, and every answer that is a model of the chip or the
broadcast (RSSI, PAMD, RDS content) is marked as a model.

Kernel source: `drivers/misc/mediatek/fmradio` in the phone's kernel tree
(`$MTKOSS_KERNEL_SRC`). Kernel config:
`arch/arm64/configs/ct07_go_defconfig`. Phone tree: `$MTKOSS_SYSROOT/system`.
No phone was attached.

How to run everything (empty output directory is enough; the script builds the
replacements, the shim and the drivers itself):

```
components/fm/tests/run.sh /tmp/fm-test
```

The script exits non-zero on any difference in stdout or in the shim trace,
and also checks a few lines of the kernel source (`check_world`) so the test
fails if the cited ABI moves. It also asserts representative results in both
runs so a vacuous trace cannot pass.

---

## 1. Answers the shim gives, and the kernel source that gives them

### 1.1 File operations

| shim answer (`tests/fmrec.c`) | kernel source / phone evidence | verdict | test |
|---|---|---|---|
| `open("/dev/fm", O_RDWR)` succeeds and returns a real fd | node created by `device_create(..., "fm")` in `fm_cdev_setup` (`fm_module.c:1403-1442`); permissions `0660 media media` (`ueventd.mt6735.rc:40`, `init.mt6735.rc:438-439`); `fm_ops_open` calls `fm_open` (`fm_module.c:1240-1257`; `fm_main.c:241-317`) and returns 0 | same for an existing node; the shim does not model the "subsystem resetting" `-FM_ESRST` branch (`fm_module.c:1246-1250`) or the open-time WMT chip query failure | every JNI/cust-direct case; `jni_basic` trace starts with `open /dev/fm flags=0x2` |
| `open("/dev/fm")` fails with `ENOENT` under `FMREC_DEV_ERR` | the node exists only after `wmt_loader` issues `COMBO_IOCTL_DO_MODULE_INIT` (`wmt_detect.c:133` -> `fm_drv_init.c:23-28` -> `mtk_wcn_fm_init`; `fmradio/Makefile:10` compiles out `module_init`). Before that VFS gives `ENOENT` | same before module init; `EACCES`/`EPERM` answers in the shim are VFS permission answers of the `0660 media:media` node, not tested by a case | `jni_dev_fail` (`call openDev -> 0`, `open ... -> -1 errno=2`) |
| `close(fd)` returns 0 and logs `close /dev/fm` | VFS release calls `fm_ops_release` (`fm_module.c:1259-1269`), which clears `private_data` and returns 0; `fm_ops_flush` is separate (`:1271-1279`) | same; the shim closes the real `/dev/null` fd used only as a carrier | all open cases |
| `read(fd, buf, n)` with `n >= 688` and a pending RDS event copies 688 bytes and returns 688 | `fm_ops_read` (`fm_module.c:1212-1238`) requires `buf` and `len >= sizeof(rds_t)` and calls `fm_rds_read` (`fm_main.c:379-413`), which copies `sizeof(rds_t)` only when `FM_EVENT_GET(rds_event) == FM_RDS_DATA_READY` (1), clears the driver's `event_status` after the copy, and returns 688 | control flow and return sizes match (`sizeof(rds_t)=688`, checked by `static_assert` in `platform/mt6735-k3.18/fm_kernel.h` and by the read trace); the content is a broadcast model (§1.3) | `jni_basic`, `jni_rds_af`, `jni_rds_af_keep`, `jni_rds_noaf`, `jni_rds_rt`, `jni_direct` |
| `read(fd, buf, n)` returns 0 when no event is pending, or when `n < 688` | same `fm_ops_read` (`fm_module.c:1216-1221`) and `fm_rds_read` (`fm_main.c:397-410`) | same | `jni_basic` second `readRds -> 0`; `jni_errors` read before power/RDS |
| `close`/`ioctl`/`read` after close gives `EBADF` | VFS removes the file on `close`; no handler is reached | same | not relied on by a scenario; code is in the shim for safety |
| `lseek` on `/dev/fm` | `fm_ops_lseek` (`fm_module.c:1200-1210`) implements `SEEK_END` = stop hardware scan and `SEEK_SET` = send `FM_RDS_DATA_READY`; returns `off` | **not modelled** by the shim. Neither `libfmjni` nor the replacement imports `lseek` (the blob's dynamic imports have no `lseek`), so no test path reaches it; a future audio/client test needs to add it | none |

### 1.2 Ioctl dispatch and each used request

All requests are `_IOWR(0xf5, nr, type*)` = `0xc004f500+nr` except where noted
(`inc/fm_ioctl.h:8-92`). `fm_ops_ioctl` copies the argument with
`copy_from_user`/`copy_to_user` and returns the handler's value
(`fm_module.c:91-1190`). Unknown requests return `-EPERM`
(`fm_module.c:1184-1185`). A negative kernel return in `[-4095,-1]` becomes
`-1` with `errno = -ret` in ARM EABI libc; a non-negative return (e.g. the `1`
of `DESENSE_CHECK`) is returned as-is. The shim implements the same conversion
in `user_ioctl_from_kernel()`.

| request / handler | shim answer | kernel source | verdict / test |
|---|---|---|---|
| `POWERUP` 0xc004f500 (`fm_module.c:107-129`) | copy 6-byte `fm_tune_parm`; state -> RX on, `cur_freq = freq`, `err = 0`, copy 6 bytes back, return 0 | `fm_powerup` (`fm_main.c:415-493`): `pwr_state = RX_ON`, `parm->err = FM_SUCCESS`, `fm_cur_freq_set(parm->freq)`; `fm_tune` (`fm_main.c:2030-2115`) sets the frequency; module copies back `sizeof(struct fm_tune_parm)` (6) and returns 0 | handler sequence and fields match; the hardware power-up/DSP-patch result is a **model** (it always succeeds, no WMT/STP errors); `jni_basic`, `jni_rds_af`, `jni_errors`, `jni_direct` |
| `POWERDOWN` 0xc004f501 (`fm_module.c:131-145`) | copy 4-byte `type`; `type == 1` leaves RX state alone (TX not on), `type == 0` turns RX off and clears RDS/pending; return 0 | `fm_powerdown` (`fm_main.c:599-623`): `type == 1` calls `fm_powerdowntx` (`:625-660`), which only changes state if TX on; else `pwrdown_flow` (`:561-597`) sets `FM_PWR_OFF` and disables RDS; then `pwroff` if off and `chipon` | same; `jni_basic`, `jni_errors`, `jni_direct` (`pwr_down_tx` leaves powered=1: output `direct is_fm_pwrup ... value=1`) |
| `TUNE` 0xc004f502 (`fm_module.c:146-167`) | copy 6-byte `fm_tune_parm`; if not RX on: return `-EPERM` with no copy-back; else set `cur_freq = freq`, clear pending if frequency changed, copy 6 bytes back, return 0 | `fm_tune` (`fm_main.c:2030-2115`): `fm_pwr_state_get != FM_PWR_RX_ON` sets `parm->err = FM_BADSTATUS` and returns `-EPERM`; on success clears `pstRDSData` if `fm_cur_freq_get() != parm->freq` and calls `setfreq`; `mt6627_SetFreq` stores `cur_freq_set(freq)` (`mt6627_fm_lib.c:897-908`); the module copies back only when `ret >= 0` (`fm_module.c:152-166`) | error and success control flow match; chip tune failure (`-FM_EFW`) is not injected (always tuned in the model); `jni_basic`, `jni_errors`, `jni_rds_af_keep` (final re-tune to 9800), `jni_direct` |
| `SEEK` 0xc004f503 (`fm_module.c:199-219`) | returns `-1002` (`-FM_EPARA`) without touching the argument | `fm_seek` (`fm_main.c:662-745`) starts with `if (fm_low_ops.bi.seek == NULL) return -FM_EPARA`; the mt6627 ops registration for `bi.seek` is inside `#if 0` (`mt6627_fm_lib.c:1566-1573`) so it is NULL in this build; `fm_ioctl.h:11` would otherwise be `_IOWR(..., struct fm_seek_parm*)` | matches this build (`direct com_seek ret=-1 errno=1002`); a phone with a set `bi.seek` would use the code path at `fm_main.c:710-744` |
| `MUTE` 0xc004f506 (`fm_module.c:464-476`) | copy 4-byte `u32`; if not RX on return `-EPERM`; else record mute state, return 0 | `fm_mute` (`fm_main.c:1466-1491`): requires `FM_PWR_RX_ON`, calls `bi.mute(bmute != 0)` (`mt6627_Mute`), returns its ret (0) | same; `jni_basic`, `jni_errors`, `jni_direct` |
| `RDS_SUPPORT` 0xc004f513 (`fm_module.c:656-666`) | write `s32 1` (`FM_RDS_ENABLE`), return 0 | handler always copies `support = FM_RDS_ENABLE` (`fm_main.h:51` = 1), return 0 | same; `jni_basic`, `jni_errors`, `jni_direct` |
| `IS_FM_POWERED_UP` 0xc004f518 (`fm_module.c:668-683`) | write `u32 (powered ? 1 : 0)`, return 0 | handler: `if (fm->chipon && fm_pwr_state_get(fm)) powerup = 1; else 0;` and copies `u32` (`fm_interface.h` `FM_PWR_OFF=0, RX_ON=1, TX_ON=2`); `chipon` is set true by `fm_powerup` (`fm_main.c:446-452`) and false by `fm_powerdown` (`:617-620`) | same state mapping; `jni_direct` (`value=0` before power, `1` after, `1` after type-1 powerdown) |
| `GETCHIPID` 0xc004f50a (`fm_module.c:577-590`) | write `u16 0x6627`, return 0 | `fm_chipid_get` (`fm_main.c:1616-1629`) copies `fm->chip_id`; `fm_open` selects the mt6627 ops for WMT chip id `0x0321` and sets `chip_id=0x6627` (`fm_main.c:262-280`); the property `persist.mtk.wcn.combo.chipid=0x0321` comes from the WMT loader/launcher on this phone | same for this phone; the test varies the property to test libfmcust mapping and chip-mismatch, while the kernel side is fixed at 0x6627; `jni_basic`, `jni_chip_mismatch`, `jni_direct` |
| `SOFT_MUTE_TUNE` 0xc004f53f (`fm_module.c:169-196`) | copy 12-byte `fm_softmute_tune_t`; if not RX on return `-EPERM` (no copy-back); else lookup `freq` in the station model, write `rssi`, keep `freq`, write `valid`, copy 12 bytes back, return 0 | `fm_soft_mute_tune` (`fm_main.c:2180-2211`): if not RX on sets `parm->valid = false` and returns `-EPERM`; module on `ret < 0` does not copy back (`fm_module.c:183-186`). In RX on it calls `mt6627_soft_mute_tune` (`mt6627_fm_lib.c:1414-1494`), which reads CQI, applies thresholds from `mt6627_fm_config` (`long_ana_rssi_th=-296`, `pamd_th=-12`, `mr_th=-67`, `atdc_th=3496`, `prx_th=64`, `smg_th=16421`; the phone cfg file has the same values except `desene_rssi_th=-240` at `/system/etc/fmr/mt6627_fm_cust.cfg:5` vs compiled -258), sets `*valid`, `*rssi`; module copies the struct back | control flow, byte sizes and error behavior match. **Model:** the station RSSI/valid table in `softmute_lookup()` is a deterministic broadcast model; every valid value is >= -296 so it is consistent with the long-antenna threshold, noise is -450 (< threshold). The two padding bytes at struct offsets 6..7 are copied round-trip by the kernel without being read (`fm_main.h:299-303` has `s32 rssi; u16 freq; fm_bool valid`); the shim compares only `freq` on input and `rssi/freq/valid` on output, which is what the kernel reads and uses. | `jni_seek_scan`, `jni_direct` (success and powered-off error) |
| `IS_DESE_CHAN` 0xc004f52a (`fm_module.c:875-895`) | copy `s32 freq`; write result `s32`; copy 4 bytes back; return 0 | `fm_is_dese_chan` (`fm_main.c:1248-1265`) casts `(fm_u16)tmp` and calls `mt6627_is_dese_chan` (`mt6627_fm_lib.c:1760-1781`); that function multiplies 640..1080 by 10 (`fm_get_channel_space` `fm_main.c:3412-3420`) and matches the 12-entry `mt6627_scan_dese_list` at `mt6627_fm_lib.c:1737-1740` (6910, 7680, 7800, 9210, 9220, 9230, 9600, 9980, 9990, 10400, 10750, 10760); module copies the returned `s32` back | list and scaling match exactly; `jni_direct` (`9600->1`, `9000->0`) |
| `DESENSE_CHECK` 0xc004f540 (`fm_module.c:896-913`) | copy 8-byte `{s32 freq; s32 rssi}`; return `1` if `is_dese_chan(freq) && rssi < -240`, else `0` | `fm_desense_check` (`fm_main.c:1271-1287`) calls `mt6627_desense_check` (`mt6627_fm_lib.c:1783-1798`): `if (is_dese_chan(freq)) if (rssi < mt6627_fm_config.rx_cfg.desene_rssi_th) return 1; return 0`; the phone cfg file sets that threshold to -240 (`etc/fmr/mt6627_fm_cust.cfg:5`); module returns the value as a positive ioctl return (not copy-back) | matches; `jni_seek_scan` reaches `ret=1` for 9600/10750 and `0` for others; `jni_direct` checks 1/0; `softmute_lookup()` 9600 is -280 and 10750 -250 (both < -240), 10400 -150 (not desense) |
| `PRE_SEARCH` 0xc004f52d (`fm_module.c:189-193`) | ignore arg value; if not RX on return `-1002` (`-FM_EPARA`); else return 0 | `fm_pre_search` (`fm_main.c:2141-2158`): `if (bi.pre_search == NULL) return -FM_EPARA; if (pwr != RX_ON) return -FM_EPARA;` then calls `mt6627_pre_search` (`mt6627_fm_lib.c:1391-1402`), which returns 0 after RampDown/I2S writes | state/return match; chip register writes are not modelled (not visible to userspace); `jni_seek_scan` (call inside autoScan), `jni_direct` (success and off error `ret=-1 errno=1002`) |
| `RESTORE_SEARCH` 0xc004f52e (`fm_module.c:194-198`) | same state check/return as PRE_SEARCH | `fm_restore_search` (`fm_main.c:2160-2178`) / `mt6627_restore_search` (`mt6627_fm_lib.c:1404-1412`) | same; `jni_seek_scan`, `jni_direct` (success) |
| `GETCURPAMD` 0xc004f50e (`fm_module.c:613-627`) | write `u16` `pamd_for_freq(cur_freq)` (4, 10 or 15), return 0 | `fm_pamd_get` (`fm_main.c:1675-1695`) calls `bi.pamdget` = `mt6627_GetCurPamd` (`mt6627_fm_lib.c:1318-1368`, 8 chip reads averaged); handler copies `u16` back | control flow matches; numeric PAMD values are a **model** of the chip (`pamd_for_freq`: 9100 -> 15, 8800 -> 10, others -> 4); used to exercise both `COM_active_af` branches | `jni_rds_af`, `jni_rds_af_keep`, `jni_direct` |
| `ANA_SWITCH` 0xc004f51e (`fm_module.c:779-793`) | copy `s32 antenna`; record it; return 0 | `fm_ana_switch` (`fm_main.c:1396-1421`) stores `ana_type` and calls `bi.anaswitch = mt6627_SetAntennaType` (`mt6627_fm_lib.c:283-297`, returns 0) only when RX/TX on; returns its ret | return value matches (0); chip register write not modelled; `jni_basic`, `jni_errors`, `jni_direct` |
| `CQI_GET` 0xc004f527 (`fm_module.c:347-392`) | copy fields; always return `-1002` | module validates `ch_num*12 <= buf_size && cqi_buf`, allocates, calls `fm_cqi_get` (`fm_main.c:1191-1246`); its first check is `bi.cqi_get == NULL` -> `-FM_EPARA`; the op is registered only inside `#if 0` (`mt6627_fm_lib.c:1566-1573`) | matches this build; `jni_direct` (`get_cqi_small` rejects before ioctl, `get_cqi_valid` reaches ioctl and gets `errno=1002`) |
| `I2S_SETTING` 0xc004f521 (`fm_module.c:854-874`) | copy 12-byte struct; return `-1002` | `fm_i2s_set` (`fm_main.c:1967-1991`) checks `bi.i2s_set == NULL` -> `-FM_EPARA`; op in `#if 0` (`mt6627_fm_lib.c:1566-1573`) | matches this build; not called by libfmjni; the audio request says not to use it |
| `GET_AUDIO_INFO` 0xc004f530 (`fm_module.c:1016-1033`) | write 20-byte `fm_audio_info_t`: `aud_path=1 (I2S), status=1 (OFF), mode=0 (MASTER), rate=0 (32K), pad=0 (CONN)`; return 0 | `fm_get_aud_info` (`fm_main.c:1334-1347`) calls `bi.get_aud_info = mt6627fm_get_audio_info` (`mt6627_fm_lib.c:1370-1374`), copying `mt6627_fm_config.aud_cfg`; defaults from `MT6627fm_cust_config_default` (`mt6627_fm_config.c:84-109`): `FM_AUD_I2S`, `FM_I2S_OFF`, `FM_I2S_MASTER`, `FM_I2S_32K`, `FM_I2S_PAD_CONN`; phone cfg file overrides only RX thresholds/deemphasis/osc (`etc/fmr/mt6627_fm_cust.cfg:1-10`) | struct size is 20 (`enum`+12-byte `fm_i2s_info_t`+`enum`, `fm_interface.h:71-94`; `static_assert` in `platform/mt6735-k3.18/fm_kernel.h`), not 28: corrected in SPEC/request. Handler not reached by the libfmjni tests (libfmjni does not call it); it is provided for the audio component request |
| `GET_HW_INFO` 0xc004f528 (`fm_module.c:393-411`) | writes 5 ints `0x6627,1,2,0x100,0` | default in `fm_main.c:1307-1332` is `0x66ff,0,1,0x100,0`; `mt6627_hw_info_get` overrides from chip state (`mt6627_fm_lib.c:1376-1389`, values set during power-up) | **model only**, not exercised by any test; real ROM/ECO/patch versions unknown until a phone boots |
| `GET_I2S_INFO` 0xc004f529 (`fm_module.c:413-431`) | writes `1,0,0` (status/mode/rate) | `fm_get_i2s_info` (`fm_main.c:1351-1359`) -> `mt6627_i2s_info_get` (`mt6627_fm_lib.c:1348-1368`) reads `mt6627_fm_config.aud_cfg.i2s_info` (default 1/0/0) | matches default; not exercised by tests |
| `SETVOL` 0xc004f504 / `GETVOL` 0xc004f505 (`fm_module.c:433-462`) | SETVOL requires RX on else `-EPERM`, records value, return 0; GETVOL writes recorded vol or error | `fm_setvol`/`fm_getvol` (`fm_main.c:1423-1464`): RX-on required else `-EPERM`, clamp to 15, `bi.volset/volget` | model only, not exercised by libfmjni tests; audio request describes it |
| unknown request | return `-1` errno `1` (`EPERM`) | `default: ret = -EPERM` (`fm_module.c:1184-1185`) | same; no scenario sends an unknown request (libfmjni only sends the table above), kept as the shim default rather than inventing 0 |
| `FM_IOCTL_STOP_SCAN` 0x0000f509 | not implemented in shim | `_IO(0xf5,9)` in `fm_ioctl.h:17`; libfmjni does not call it (software scan and `lseek(SEEK_END)` are used on the kernel side) | n/a |

### 1.3 Models that are not kernel constants

These are inputs the kernel only forwards from the FM chip or the broadcast,
not values the kernel computes. The shim's choices are deterministic and are
the same for the stock blob and the replacement:

| model | source of the real value | shim model |
|---|---|---|
| RF channel validity and RSSI (`softmute_lookup`) | `mt6627_soft_mute_tune` CQI registers and thresholds (`mt6627_fm_lib.c:1414-1494`, defaults `mt6627_fm_cust_cfg.h:33-42`) | valid strong stations at 8800 (-180), 9100 (-160), 9600 (-280), 9800 (-200), 10100 (-120), 10400 (-150), 10750 (-250); all other frequencies noise -450 / invalid. Valid RSSIs are >= -296; 9600 and 10750 are desense-listed and below -240; 10400 is desense-listed but above -240 (exercises both `DESENSE_CHECK` results) |
| PAMD per frequency (`pamd_for_freq`) | eight chip reads in `mt6627_GetCurPamd` (`mt6627_fm_lib.c:1318-1368`) | 15 at 9100, 10 at 8800, 4 otherwise, so `COM_active_af`'s PAMD<8, PAMD>=8 and best-not-above-12 branches are all exercised |
| RDS `rds_t` contents | RDS parser (`fm_rds_parser.c`) fed by the chip's RDS interrupts | deterministic 688-byte `rds_t`: PI 0x3412 at +0x18, AF list `{9800, 9100}` (or 8800 under `FMREC_AF_SW`) at +0x1c/+0x50, PS line 3 `"TEST\x7fFM "` at +0x110, radio-text line 3 `"Hello\x01FM 123"` with length 12 at +0x1e2/+0x224, `event_status` from `FMREC_RDS_EVENTS` (default 0xCA = PI|PROGRAMNAME|LAST_RADIOTEXT|AF) at +0x22a. The offsets are checked by `static_assert` against `fm_rds.h:136-153` (`sizeof(rds_t)=688`). |
| RDS event pending | `fm->rds_event` is set by the RDS interrupt path (`fm_rds_parser.c` / timer) and by `lseek(SEEK_SET)` (`fm_module.c:1206-1207`) | set by `RDS_ONOFF` with on=1 (the chip then has a complete group ready); cleared by `read`, `TUNE`/`POWERUP` to a different frequency, and `POWERDOWN`; `mt6627_RDS_OnOff` indeed calls `mt6627_RDS_Init_Data(dst)` on on/off (`mt6627_fm_rds.c:229-255`), and `fm_tune` clears the RDS struct on frequency change (`fm_main.c:2060-2061`). The exact arrival timing of real RDS interrupts is not modelled |
| power-up/audio chip hardware result | WMT/STP firmware download, DSP patch/coeff, register I/O (`mt6627_fm_lib.c:644-...`) | always succeeds; `GET_HW_INFO` values are placeholders (unknown on a real phone); no test relies on hardware failure because the phone's outcome is unknown |

### 1.4 Userspace/libc answers in the test world (not kernel)

| answer | source | note |
|---|---|---|
| `property_get("persist.mtk.wcn.combo.chipid")` | the phone's WMT stack (`wmt_loader`/`6620_launcher`, connectivity component) sets `0x0321`; `libfmcust` maps that to FM chip `0x6627` (`SPEC.md` 3.2) | shim returns `FMREC_PROP_CHIPID`; `run.sh` runs every row of the 16-string table plus unknown and absent |
| `dlopen("libfmcust.so")` | the library resolves the vendor customer library by name (`FMR_get_cfgs`, SPEC 2.3) | shim substitutes `FMREC_CUST_PATH`, records `ok`/`fail` only. The stock side loads `/system/lib/libfmcust.so`; the replacement loads the new `libfmcust.so`; `MISSING` forces the failure branch on both sides |
| `usleep(250000)` in `COM_active_af` | userspace delay between tuning AF candidates | shim records the argument and returns immediately; both sides call it identically (`jni_rds_af`, `jni_rds_af_keep`) and no claim depends on wall-clock time |
| `__android_log_print`/`__xlog_buf_printf` | diagnostic logging | shim suppresses `__android_log_print`; log text is not part of the interface and is not compared. `libfmcust`'s `__xlog_buf_printf` comes from phone `liblog` (weak export) |
| `open`/`close`/`ioctl` on host paths other than `/dev/fm` | VFS/other drivers | forwarded to the host through raw syscalls; the test trace records only `/dev/fm`, property, dlopen and usleep. Both drivers only use `dlopen`/`dlsym` and stdout outside `/dev/fm`. |

---

## 2. Per-binary coverage of the stock blobs

### 2.1 `libfmcust.so`

| element | evidence | test |
|---|---|---|
| one export `CUST_get_cfg(void*)`, 528 bytes, SONAME `libfmcust.so` | `readelf -sW --dyn-syms`; §3 of SPEC | every `cust_*` case loads it with `dlopen` and calls `dlsym("CUST_get_cfg")` |
| property read and 16-row chip table + fallback default 0x6627 | blob addresses in SPEC 3.2; disassembly table at `.rodata` 0x2341-0x23aa | `cust_0x0321`, `cust_0x6628`, `cust_0x6620`, `cust_0x6572`, `cust_0x6582`, `cust_0x6592`, `cust_0x8127`, `cust_0x6752`, `cust_0x0335`, `cust_0x0337`, `cust_0x6735`, `cust_0x8163`, `cust_0x6755`, `cust_0x0326`, `cust_0x6580`, `cust_0x6630`, `cust_0xdead`, `cust_UNSET`; each compares the filled fields and descriptor |
| 44-byte struct fields and 3-entry fake-channel descriptor | SPEC 3.2 offsets; pointer to 0x4028/0x4004 | `fm_cust_driver.c` prints every field and descriptor record; all 18 cases compare identical |
| `__xlog_buf_printf` logging text | not functional | not compared; replacement logs through `__android_log_print` (suppressed in the shim) |
| stack canary failure path | `__stack_chk_fail` import, impossible without corrupting the stack | not tested |

### 2.2 `libfmjni.so`

Every exported dynamic symbol of the stock blob is checked by name against the
replacement (`test` build produced the identical set in the `.dynsym`
comparison during development). What each group reaches:

| exported functions / JNI entries | covered by |
|---|---|
| `JNI_OnLoad`, `openDev`, `closeDev`, `powerUp`, `powerDown`, `tune`, `seek`, `autoScan`, `stopScan`, `setRds`, `readRds`, `getPs`, `getLrText`, `activeAf`, `setMute`, `isRdsSupport`, `switchAntenna` | `jni_basic`, `jni_seek_scan`, `jni_rds_af`, `jni_rds_af_keep`, `jni_rds_noaf`, `jni_rds_rt`, `jni_errors`, `jni_dev_fail`, `jni_chip_mismatch`, `jni_cust_missing`; the 16-method registration table is printed and compared in every JNI case |
| `getAFList` (exported but not in the registration table) | `jni_direct` calls the mangled symbol through `dlsym`; returns empty short array as the stock blob does |
| `FM_interface_init` | called by `FMR_init` in every case |
| `FMR_init`, `FMR_get_cfgs`, `FMR_chk_cfg_data`, `FMR_strerr`, `FMR_seterr` | `FMR_init` in every case; `get_cfgs` success and second `FMR_init -> -1` in `jni_direct`; `get_cfgs` dlopen failure in `jni_cust_missing`; `strerr`/`seterr` in `jni_direct` |
| `FMR_open_dev`, `FMR_close_dev`, `FMR_get_chip_id`, `FMR_pwr_up`, `FMR_pwr_down`, `FMR_tune`, `FMR_set_mute`, `FMR_is_rdsrx_support`, `FMR_turn_on_off_rds`, `FMR_read_rds_data`, `FMR_get_ps`, `FMR_get_rt`, `FMR_active_af`, `FMR_ana_switch`, `FMR_Pre_Search`, `FMR_Restore_Search` | all JNI cases; direct calls in `jni_direct` for several |
| `FMR_seek`, `FMR_seek_Channel`, `FMR_scan`, `FMR_scan_Channels`, `FMR_stop_scan`, `FMR_DensenseDetect`, `FMR_SevereDensense` | `jni_seek_scan`, `jni_direct` (stop scan in basic); `FMR_seek_Channel`/`FMR_scan_Channels` are exercised by every `seek`/`autoScan` |
| `COM_open_dev`, `COM_close_dev`, `COM_pwr_up`, `COM_pwr_down`, `COM_tune`, `COM_seek`, `COM_set_mute`, `COM_is_fm_pwrup`, `COM_is_rdsrx_support`, `COM_turn_on_off_rds`, `COM_get_chip_id`, `COM_read_rds_data`, `COM_get_pi`, `COM_get_ps`, `COM_get_rt`, `COM_Soft_Mute_Tune`, `COM_is_dese_chan`, `COM_desense_check`, `COM_ana_switch`, `COM_pre_search`, `COM_restore_search`, `COM_get_cqi`, `COM_change_string`, `COM_active_af` | `jni_direct` calls them directly (with `dlsym` on the stock mangled names); `COM_active_af` also through `jni_rds_af`, `jni_rds_af_keep`, `jni_rds_noaf`; the rest also through the JNI cases |

Branches of the stock code not reached by the tests, and why:

| branch | reason |
|---|---|
| `FMR_SevereDensense` true return | with the stock `libfmcust` fake table (9600/10400/10750) and `ChannelNo /= 10` on a valid 10 kHz frequency (max 1080) the comparison can never match. The replacement keeps the stock code; the branch is dead on this stack |
| `FMR_scan_Channels` neighbor "cover last channel" / "ignore current" branches, `FMR_Seek_More` cover-by-higher-RSSI branch | the deterministic station model has valid stations at least 200 kHz apart; both sides share the same source logic, but these branches are not asserted by a scenario |
| `FMR_scan_Channels` `scan_stop` mid-scan and `FMR_stop_scan` during an active scan | stopping mid-scan needs another thread; the single-thread driver only calls `stopScan` between scans (it still checks the no-syscall behavior and that `FMR_Pre_Search` clears the flag) |
| `scan_sort` UP/DOWN sorting in `FMR_scan_Channels` | `CUST_get_cfg` returns `scan_sort = 0` (`FM_SCAN_SORT_NON`); the sort loop is unreachable with the stock customer table |
| `FMR_get_cfgs` `dlsym`-missing branch | would need a `libfmcust.so` exporting no `CUST_get_cfg`; the shim only forces `dlopen` failure (`jni_cust_missing`) |
| `FMR_open_dev` `GETCHIPID` ioctl-error branch | the shim never fails `GETCHIPID`; chip-id mismatch is tested instead (`jni_chip_mismatch`) |
| `FMR_SevereDensense`/`COM_get_ps`/`COM_get_rt`/`COM_get_pi` NULL argument asserts | not needed for the app; the direct test calls `COM_get_chip_id` with NULL and gets `-1001` |
| `COM_active_af` `AF_Num > 25` clamp | synthetic RDS template has 2 AF entries |
| `COM_is_rdsrx_support` ioctl-error branch | kernel handler always copies support=1 and returns 0; only the fd<0 branch is tested (`jni_direct` `is_rdsrx_badfd`) |
| `COM_close_dev` close failure and `COM_get_cqi` NULL-pointer branch | not exercised; both are thin wrappers with the same return as the stock code |
| `FMR_get_cfgs`/`FMR_init` `init_func` NULL failure, stack guard, `Open` as a non-`/dev/fm` path | not reachable with the loaded library |

State that survives between calls is exercised by the scenario sequences:
`fmr_data.cur_freq` (powerUp/tune updates, active AF retune updates),
`fmr_data.rds` (read then `getPs`/`getLrText`/`activeAf`), `scan_stop`
(`stopScan` then next `Pre_Search` clears it), the loaded customer handle and
`tbl` callbacks, `FMR_strerr`/`FMR_seterr` static state, and the kernel
emulator's global `fm` state (power/frequency/RDS/mute/antenna). The kernel
driver keeps one `struct fm` for all opens; the shim also keeps one global
state, so a second open would see the same state. Only one open is exercised
per process; multiple opens were not added.

The `COM_active_af` PAMD branch coverage: `jni_rds_af` starts at
9800 (PAMD 4), tunes AF 9100 (PAMD 15), and retunes to 9100; `jni_rds_af_keep`
(start 9800, AF 8800 with PAMD 10) confirms the "best not above 12 -> tune
back to original" branch; `jni_rds_af` second call at 8800 confirms the
"PAMD >= 8, leave frequency" branch; `jni_rds_noaf` confirms the event-absent
branch (`-ERR_RDS_NO_DATA` -> JNI 0).

---

## 3. `SPEC.md` checked against the code

| statement | check | result |
|---|---|---|
| `fm_audio_info_t` size | compilers: three 32-bit members (`aud_path`, `i2s_info`, `i2s_pad`); `static_assert(sizeof(fm_audio_info_t)==20)` in `platform/mt6735-k3.18/fm_kernel.h`; kernel `fm_interface.h:71-94` has the same fields | SPEC/request corrected from 28 to 20 |
| `RDSData_Struct` size/offsets 688, PI 0x18, PS[3] 0x110, TextData[3] 0x1e2, TextLength 0x224, event_status 0x22a | `static_assert`s in `platform/mt6735-k3.18/fm_kernel.h`; kernel `fm_rds.h:136-153`; direct test prints `off=272`/`off=482` and reads `status=0xca` | matches |
| `fm_tune_parm` 6, `fm_seek_parm` 8, `fm_softmute_tune_t` 12, `fm_desense_check_t` 8 | `static_assert`s in `platform/mt6735-k3.18/fm_kernel.h`; traces show 6/8/12/8-byte ioctl arguments | matches |
| `struct CUST_cfg_ds` 44 bytes and `struct fmr_ds` 872 bytes | `static_assert`s in `src/fmr.h`/`src/fm_cust.c`; stock `.dynsym` object sizes in SPEC 2.1 | matches |
| `powerUp` multiplies by 100 | stock blob disassembly at 0x34d0 is `0x42c80000` = 100.0f; trace `powerUp(87.5)` sends `0x222e` = 8750; replacement uses `100.0f` | matches |
| `FMR_SevereDensense` behavior | code divides `ChannelNo` by 10 and compares with fake table; with stock table no match (see above) | documented in SPEC 2.4 and here |
| `COM_Soft_Mute_Tune` input/output | stock and replacement both send `freq`; kernel fills `rssi/valid`; padding at +6..7 is not interpreted by kernel (`fm_main.h:299-303`) | shim trace compares the fields the kernel reads/writes; padding and input rssi/valid are excluded |
| `getAFList` | blob returns an empty short array (0x39f8 calls `NewShortArray(0)`/`SetShortArrayRegion(...,0)`); replacement does the same; `jni_direct` prints `len=0` | matches |
| `libfmcust` property table and descriptor | the 18 `cust_*` cases compare every struct field and the three descriptor rows, not padding bytes | matches |

---

## 4. What the tests do not prove / open risks

1. **No phone was attached.** The kernel side is source-audited; the RF/RDS
   numbers and the hardware result of power-up are models. Whether this MT6625L
   reports ROM v1 (the only real patch/coeff files) and whether the stock app
   and replacement complete power-up on the device remain unknown; a boot with
   `dmesg | grep -i mt6627` and a `/proc/fm` read would settle them.
2. **The shim does not model** `lseek` (not used by either library),
   `FM_IOCTL_STOP_SCAN`, hardware reset, `-FM_EFW` tune failure, `-FM_ESRST`,
   WMT/STP firmware transfer, RDS interrupt timing, or analog/I2S audio paths.
3. **Models are deterministic, not measured:** RSSI/valid per frequency, PAMD
   values, RDS fields and event bits, hardware info values. Both sides see the
   same model, so a difference in either implementation still shows; they do
   not prove the model equals any particular air broadcast.
4. **Logs are suppressed and not compared**; `usleep` is logged and not slept;
   `__xlog_buf_printf` from stock `libfmcust` goes to phone `liblog`.
5. **The stock blob's uninitialized bytes**: input padding/rssi/valid of
   `SOFT_MUTE_TUNE` and the pointer value in `CQI_GET` are not meaningful
   kernel inputs and are normalized; the RDS `rds_t` bytes from the kernel are
   compared in full.
6. **Multiple `/dev/fm` opens in one process** are not exercised; the emulator
   has the kernel's single global `fm` state and one open per scenario.
7. **Audio routing** is a request (`components/fm/AUDIO.md`), not implemented or
   tested here; the audio component's own tests own that path.
