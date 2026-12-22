# media — specification

Open specification of the two closed MediaTek media libraries replaced by this
component, `libm4u.so` and `libbwc.so`, on the MT6735/MT6737 family with the
3.18 kernel (32-bit userspace). Every claim cites either an address in the
stock blob or a file and line in the kernel tree (`drivers/misc/mediatek/...`,
3.18). The partial `libdpframework.so` replacement from the same stream is not
part of this component.

Kernel ABI values shared by every phone of the family (device nodes, ioctl
numbers, structure layouts, sysfs attributes, MediaTek framework property
names and M4U port ids) are in `platform/mt6735-k3.18/media_m4u.h` and
`media_bwc.h` with the kernel file and line for each value. Run-time values
that can differ between phones are in `media.conf` (`CONFIG.md`); the only
such values here are the two `BWC_MONITOR` constants. Stock-only profile
tables are generated from the phone's own `libbwc.so` at build/test time by
`tools/media-extract.py` and are never committed.

## Part 1 — `libm4u.so`

The library exports one class, `MTKM4UDrv`, with no vtable (the class has no
virtual methods) and a single 32-bit field at offset 0, the `/proc/m4u`
descriptor (`MTKM4UDrv::MTKM4UDrv` 0x1d68, destructor 0x1db8).

### 1.1 Exported interface

The port-id constants `M4U_PORT_*` are exported as 4-byte `OBJECT`s. Ports
0..48 are the MT6735 ids in
`drivers/misc/mediatek/m4u/mt6735/mt6735/m4u_port.h:8-61`; the stock library
additionally exports 13 names from the MT6753/MT6795 family whose value is -1
(`0xffffffff`) in `.rodata` at 0x4c50..0x4cf0 (`M4U_PORT_CAM_*`,
`M4U_PORT_DISP_OVL1`, `M4U_PORT_DISP_OD_*`, `M4U_PORT_DISP_FAKE`,
`M4U_PORT_VENC_MVQP/MC/CDMA_VDEC_CDMA/BSDMA_VDEC_POST0/REC_VDEC_WDMA`). Both
sets are in `platform/mt6735-k3.18/media_m4u.h`; `src/m4u.cpp` defines the
exported symbols.

Method signatures (mangled names in the stock `.dynsym`):

| method | stock |
|---|---|
| `MTKM4UDrv()` / `~MTKM4UDrv()` | 0x1d68 / 0x1db8 |
| `m4u_power_on/off(int)` | 0x1dd0 / 0x1e34 |
| `m4u_alloc_mva(int, unsigned long, uint, uint, uint, uint*)` | 0x1e98 |
| `m4u_query_mva(int, uint, uint, uint*)` | 0x1f64 |
| `m4u_dealloc_mva(int, unsigned long, uint, uint)` | 0x1f70 |
| `m4u_config_port(M4U_PORT_STRUCT*)` | 0x2028 |
| `m4u_port_array_init(m4u_port_array*)` | 0x20a0 |
| `m4u_port_array_add(m4u_port_array*, int, int, int)` | 0x20ac |
| `m4u_config_port_array(m4u_port_array*)` | 0x20f4 |
| `m4u_config_mau(int, uint, uint, bool, bool, bool)` | 0x2158 |
| `m4u_enable_tf(int, bool)` | 0x2230 |
| `m4u_monitor_start/stop(int)` | 0x2298 / 0x22fc |
| `m4u_dump_info(int)` | 0x2360 |
| `m4u_cache_sync(int, M4U_CACHE_SYNC_ENUM, uint, uint)` (old) | 0x23c4 |
| `m4u_cache_sync(int, M4U_CACHE_SYNC_ENUM, unsigned long, uint, uint)` (new) | 0x23e4 |
| `m4u_dump_pagetable(int, unsigned long, uint, uint)` | 0x2458 |
| `m4u_cache_flush_all(int)` | 0x24c8 |
| `m4u_dma_map_area/unmap_area(int, M4U_DMA_DIR, unsigned long, uint, uint)` | 0x252c / 0x25a4 |

All remaining exported methods share the single body at 0x2024
(`mov r0, #0; bx lr`) and return 0 without a syscall:
`m4u_insert_wrapped_range`, `m4u_insert_tlb_range`, `m4u_invalid_tlb_range`,
`m4u_invalid_tlb_all`, `m4u_manual_insert_entry`, `m4u_config_port_rotator`,
`m4u_reset_mva_release_tlb`, `m4u_dump_reg`, `m4u_register_buffer`,
`m4u_enable_m4u_func`, `m4u_disable_m4u_func`, `m4u_print_m4u_enable_status`,
`m4u_check_m4u_en`.

`m4u_query_mva` always stores 0 to `*p_mva` and returns -1 (0x1f64).

### 1.2 Device node and ioctl numbers

The constructor calls `open("/proc/m4u", O_RDONLY)` (string at 0x3f8c,
0x1d78; flags 0). The descriptor is stored at offset 0, or -1 on failure; the
destructor closes it when not -1 and writes -1 back (0x1db8). The proc node is
created by `proc_create("m4u", 0, NULL, &m4u_fops)` (`m4u.c:2609`).

Ioctl words are from `mt6735/m4u_priv.h:306-336` (magic `'g'`, size `int`):
`_IOW('g',0,int)` = 0x40046700, `_IOWR('g',4,int)` = 0xc0046704,
`_IOW('g',5,int)` = 0x40046705, `_IOW('g',10,int)` = 0x4004670a,
`_IOW('g',11,int)` = 0x4004670b, `_IOW('g',14)` = 0x4004670e,
`_IOW('g',15)` = 0x4004670f, `_IOW('g',21)` = 0x40046715,
`_IOW('g',23)` = 0x40046717, `_IOW('g',26)` = 0x4004671a,
`_IOW('g',27)` = 0x4004671b, `_IOW('g',28)` = 0x4004671c,
`_IOW('g',29)` = 0x4004671d. Each ioctl passes a stack copy of the argument
and returns 0 if `ioctl()` returned >= 0, otherwise -1 (`errno` is logged).

The kernel handler is `MTK_M4U_ioctl` at `2.0/m4u.c:1974-2170`. It implements
POWER_ON/OFF, ALLOC/DEALLOC_MVA, DUMP_INFO (a no-op after copy), CACHE_SYNC,
DMA_OP, CONFIG_PORT, MONITOR_START/STOP, CACHE_FLUSH_ALL (returns 0),
CONFIG_PORT_ARRAY, CONFIG_MAU and CONFIG_TF. Commands 21 (DUMP_PAGETABLE),
18 (QUERY_MVA), 22 (REGISTER_BUFFER), 6..9, 13, 16 and 17 hit the default
`-EINVAL` arm of the switch; the stock library still sends an ioctl for 21,
but the running kernel rejects it.

The userspace is 32-bit, so every call reaches `MTK_M4U_COMPAT_ioctl` first
(`2.0/m4u.c:2302-2400`, selected by compat syscall handling in
`fs/compat_ioctl.c:1592-1607`). That switch translates
ALLOC/DEALLOC/CACHE_SYNC/DMA_OP and forwards POWER, DUMP_INFO, CONFIG_PORT,
MONITOR, CACHE_FLUSH_ALL, CONFIG_PORT_ARRAY and SEC_INIT. It does **not**
list CONFIG_MAU, CONFIG_TF, DUMP_PAGETABLE or unknown commands, so those
return `-ENOIOCTLCMD` -> `-ENOTTY` for a 32-bit caller. Consequently
`m4u_config_mau` and `m4u_enable_tf` always return -1 on this kernel even
when the property enables MAU; the native handler's support for them is
unreachable at this ABI.

### 1.3 Structures

32-bit layouts (`platform/mt6735-k3.18/media_m4u.h`; the kernel has its own
compat path at `m4u.c:2174-2410` for the pointer-bearing structures):

* `M4U_MOUDLE_STRUCT` (28 bytes): `+0 int port`, `+4 unsigned long BufAddr`,
  `+8 uint BufSize`, `+12 uint prot`, `+16 uint MVAStart`, `+20 uint MVAEnd`,
  `+24 uint flags` (`m4u_priv.h:278-286`). The stock ALLOC fills every field
  from its arguments except `MVAEnd` (leave uninitialised, 0x1e98-0x1edc;
  the kernel only reads `port..flags` and copies back `MVAStart` at
  `m4u.c:2005-2021`). DEALLOC only initialises `port` and `MVAStart` (0x1f70);
  the kernel reads only those two at `m4u.c:2026-2037`.
* `M4U_CACHE_STRUCT` (20 bytes): `port`, enum `eCacheSync`, `unsigned long va`,
  `uint size`, `uint mva` (`m4u_priv.h:288-294`).
* `M4U_DMA_STRUCT` (24 bytes): `port`, `eDMAType` (0 map, 1 unmap),
  `eDMADir`, `unsigned long va`, `uint size`, `uint mva`
  (`m4u_priv.h:296-303`; enums `m4u_v2.h:60-68`).
* `M4U_MAU_STRUCT` (20 bytes): `int port`, `bool write`, pad 3, `uint mva`,
  `uint size`, `bool enable`, `bool force`, pad 2 (`m4u_priv.h:128-135`).
* `M4U_TF_STRUCT` (8 bytes): `int port`, `bool fgEnable`
  (`m4u_priv.h:137-140`).
* `M4U_PORT_STRUCT` (24 bytes, passed straight through): `ePortID`,
  `Virtuality`, `Security`, `domain`, `Distance`, `Direction` (`m4u_v2.h:33-40`).
* `struct m4u_port_array`: the stock userspace ABI zeroes and accepts 51
  attribute bytes (port 50), while this kernel's `struct m4u_port_array` is
  `unsigned char ports[M4U_PORT_NR]` with `M4U_PORT_NR = M4U_PORT_UNKNOWN = 48`
  (`m4u_v2.h:42-47`, `mt6735/m4u_port.h:63`); the kernel copies the first 48
  bytes (`m4u.c:2113`). The replacement keeps the 51-byte stock ABI type in
  `media_m4u.h`.

### 1.4 Behaviour per method

* `m4u_power_on/off(id)`: if fd < 0 return -1; else ioctl with `&id`
  (0x1dd0, 0x1e34), return 0 if ioctl >= 0.
* `m4u_alloc_mva(port, va, size, prot, flags, p_mva)`: if fd < 0 log
  `m4u_alloc_mva failed fd=%d`, return -1 without touching `*p_mva`. Builds the
  struct with `MVAStart = *p_mva`; on ioctl failure stores 0 to `*p_mva` and
  returns -1; on success stores the returned `MVAStart` to `*p_mva`, returns 0
  (0x1e98-0x1f60).
* `m4u_dealloc_mva(port, va, size, mva)`: fd < 0 returns -1; else ioctl
  `DEALLOC_MVA` with `port` and `MVAStart=mva`; returns 0/-1 (0x1f70).
* `m4u_config_port(p)`: NULL or fd < 0 returns -1 without ioctl; otherwise
  ioctl `CONFIG_PORT` passing `p` itself (0x2028).
* `m4u_port_array_init(a)`: `memset(a, 0, 51)`, returns `a` (the value
  `memset` returns, 0x20a0).
* `m4u_port_array_add(a, port, virt, sec)`: if `port > 50` log and return -1.
  Otherwise store `virt ? 3 : 1`, then OR 4 when `sec != 0`; return 0
  (0x20ac). Negative port values are not checked; the stock writes before the
  array.
* `m4u_config_port_array(a)`: fd check then ioctl with the pointer (0x20f4).
* `m4u_config_mau(port, mva, size, write, enable, force)`: first calls
  `property_get("mtk.m4u.mau.enable", buf, "0")` and `atoi(buf)`. If 0, logs
  `m4u_config_mau failed` and returns -1 without checking fd. Then fd check,
  ioctl `CONFIG_MAU`, returns 0/-1 (0x2158-0x2204). The property name is in
  `media_m4u.h`.
* `m4u_enable_tf(port, enable)`: fd check then ioctl `CONFIG_TF` with the
  8-byte struct, returns 0/-1 (0x2230).
* `m4u_monitor_start/stop(port)`, `m4u_dump_info(id)`: fd check then ioctl
  with pointer to the int argument, return 0/-1 (0x2298, 0x22fc, 0x2360).
* old `m4u_cache_sync(port, sync, mva, size)` only logs
  `error!! use old m4u_cache_sync interface!!` and returns -1; it makes no
  ioctl and does not check fd (0x23c4).
* new `m4u_cache_sync(port, sync, va, size, mva)`: fd check, ioctl
  `CACHE_SYNC`, 20-byte struct, return 0/-1 (0x23e4).
* `m4u_dump_pagetable(port, va, size, mva)`: fd check, ioctl
  `DUMP_PAGETABLE`, struct fields at +0,+4,+8,+16 (the stock leaves +12
  uninitialised; the kernel has no handler for the command so it returns
  `-EINVAL`, 0x2458; `m4u.c:2165-2168`).
* `m4u_cache_flush_all(id)`: fd check, ioctl with NULL argument, return 0/-1
  (0x24c8; kernel `m4u.c:2105`).
* `m4u_dma_map_area/unmap_area(port, dir, va, size, mva)`: fd check,
  `DMA_OP` ioctl with `eDMAType = 0` / `1`, return 0/-1 (0x252c, 0x25a4).
* All no-op methods (0x2024) return 0 even when the fd is -1.

### 1.5 Kernel-side meaning and emulation notes

For `ALLOC_MVA` the kernel reads the 28-byte struct with `copy_from_user`
(`m4u.c:2005`), calls `m4u_alloc_mva(client, port, BufAddr, NULL, BufSize,
prot, flags, &MVAStart)` and writes back only `MVAStart`
(`m4u.c:2005-2021`). `m4u_alloc_mva` at `m4u.c:595-717` checks the port and
size; `prot` bits are `M4U_PROT_READ/WRITE/CACHE/SHARE/SEC` (`m4u_v2.h:10-14`),
flags `M4U_FLAGS_SEQ_ACCESS/FIX_MVA/SEC_SHAREABLE` (`m4u_v2.h:16-20`). The
replacement passes the same fields and makes no claim about the MVA value,
which comes from the kernel.

`DEALLOC_MVA` reads `port` and `MVAStart` only (`m4u.c:2026-2037`).
`CACHE_SYNC` reads all 20 bytes (`m4u.c:2049-2059`) and forwards them to
`m4u_cache_sync` (`m4u.c:1017`). `DMA_OP` reads all 24 bytes
(`m4u.c:2061-2071`). `CONFIG_PORT_ARRAY` reads the struct (`m4u.c:2109-2125`).
`CONFIG_MAU` reads 20 bytes (`m4u.c:2127-2138`) and calls `config_mau`
(`m4u_hw.c`); `CONFIG_TF` reads 8 bytes (`m4u.c:2140-2152`).

No device node exists on the test host, so `tests/emu.c` answers `/proc/m4u`
and logs ioctl numbers and the fields the kernel reads; the answers are
checked in `tests/answers.c` against the kernel lines above (see Part 4).

## Part 2 — `libbwc.so`

The exported C++ classes and free functions are `BWCProfile`,
`BWCProfileAdapter`, `BWCProfileHelper`, `BWCHelper`, `BWC`, `BWC_MONITOR`,
`BWC_SIZE`, `BWC_SETTING`, `BWC_INT`, `BwcProfileType_GetStr` and
`mmdvfs_query`/`mmdvfs_set`. The stock library also exports Binder service
classes (`BWCService`, `BnBWCService`, `BpBWCService`, `IBWCService`,
`BWCClient`, `BWManager`); they are **not implemented** here (Part 3).

### 2.1 Interface and profile tables

`BWCProfile::BWCProfile(int, char*, int, char*)` (0x72b0) stores
`[0]=profile id`, `[4]=smi profile`, `[8]=emi string`, `[12]=name`; getters
are 0x72be, 0x72c2, 0x6664, 0x72c6. `BWCProfileAdapter` (0x72ca) is
`{BWCProfile *profiles; int count}`.

The stock static constructor (0x5258) fills two 16-entry tables. The values
are not compiled into this repository: `tools/media-extract.py` reads the
stock initializer and emits `media_stock_generated.h` at build/test time. On
the reference phone the tables are:

| id | name | platform smi/emi (`profileAdaptor`) | default smi/emi (`defaultProfileAdaptor`) |
|---|---|---|---|
| 0 | BWCPT_NONE | 0 / CON_SCE_NORMAL | 0 / CON_SCE_NORMAL |
| 1 | BWCPT_VIDEO_NORMAL | 1 / CON_SCE_NORMAL | 1 / CON_SCE_NORMAL |
| 2 | BWCPT_CAMERA_PREVIEW | 1 / CON_SCE_VSS | 1 / CON_SCE_NORMAL |
| 3 | BWCPT_CAMERA_ZSD | 1 / CON_SCE_VSS | 1 / CON_SCE_NORMAL |
| 4 | BWCPT_CAMERA_CAPTURE | 1 / CON_SCE_VSS | 1 / CON_SCE_NORMAL |
| 5 | BWCPT_CAMERA_ICFP | 8 / CON_SCE_VSS | 1 / CON_SCE_NORMAL |
| 6 | BWCPT_VIDEO_SWDEC_PLAYBACK | 2 / CON_SCE_VPWFD | 3 / CON_SCE_NORMAL |
| 7 | BWCPT_VIDEO_PLAYBACK | 3 / CON_SCE_VPWFD | 3 / CON_SCE_NORMAL |
| 8 | BWCPT_VIDEO_TELEPHONY | 1 / CON_SCE_VSS | 1 / CON_SCE_NORMAL |
| 9 | BWCPT_VIDEO_RECORD | 7 / CON_SCE_VSS | 1 / CON_SCE_NORMAL |
| 10 | BWCPT_VIDEO_RECORD_CAMERA | 1 / CON_SCE_VSS | 1 / CON_SCE_NORMAL |
| 11 | BWCPT_VIDEO_RECORD_SLOWMOTION | 4 / CON_SCE_VSS | 1 / CON_SCE_NORMAL |
| 12 | BWCPT_VIDEO_SNAPSHOT | 10 / CON_SCE_VSS | 1 / CON_SCE_NORMAL |
| 13 | BWCPT_VIDEO_LIVE_PHOTO | 5 / CON_SCE_NORMAL | 0 / CON_SCE_NORMAL |
| 14 | BWCPT_VIDEO_WIFI_DISPLAY | 6 / CON_SCE_VPWFD | 0 / CON_SCE_NORMAL |
| 15 | BWCPT_FORCE_MMDVFS | 11 / null | 0 / null |

`profileHelper` (0xd114) is `{defaultProfileAdaptor, profileAdaptor}`. Its
`getName`/`getEmiProfileStr` try the platform adapter first and fall back to
the default one when the platform answer is null; `getSMIProfile` (0x73c8)
uses the platform answer when it is `>= 0`, falls back to default otherwise,
and returns 0 when the platform adapter pointer is null. `BwcProfileType_GetStr`
(0x5df8) returns the helper name, or the literal `"Unknown profile."` after
logging `Invalid profile_type = %d` for ids outside 0..15.

`BWC_MONITOR` (0x5dd0) is a 4-byte object starting at -1; `start`/`stop`
(0x5dcc) are no-ops returning 0; `get_smi_bw_state` (0x5df0) returns the
constant `0x7e9000` (1920x1080x4); `query_hwc_max_pixel` (0x5cd4) returns
that when non-zero, else `0xdd7c00` (1920x1080x7), so in practice it returns
`0x7e9000`. The two constants are run-time configuration keys
(`monitor_smi_bw_state`, `monitor_hwc_max_pixel`) whose platform defaults are
the stock values (`media_defaults.h`, `CONFIG.md`).

### 2.2 Device nodes and ioctls

| path | use | kernel / ABI |
|---|---|---|
| `/dev/MTK_SMI` | BWC and MMDVFS ioctls | `smi_common.c:1310-1385`, `smi_info_util.c:9-36`, device at `smi_common.c:1565-1573` |
| `/sys/bus/platform/drivers/mem_bw_ctrl/concurrency_scenario` | EMI scenario string | `emi_bw_ctrl_set` 0x5f98, open O_WRONLY; `emi_bwl.c:23-27,535,566-567` |
| `/sys/bus/platform/drivers/ddr_type/ddr_type` | DDR type text | `emi_ddr_type_get` 0x60e0, open O_RDONLY; `emi_bwl.c:30-34,455,573-577` |

Ioctl words are computed from `include/mt-plat/mt_smi.h:20-41,143-152`:

* `_IOW('O',24,MTK_SMI_BWC_CONFIG)` = `0x40084f18`; 8-byte struct
  `{int scenario; int b_on_off;}`, handled at `smi_common.c:1319-1330`.
* `_IOWR('O',28,MTK_SMI_BWC_INFO_SET)` = `0xc00c4f1c`; 12-byte struct
  `{int property; int value1; int value2;}`, handled in `smi_info_util.c:9-22`,
  applying `smi_bwc_mm_info_set` (`smi_info_util.c:38-85`).
* `_IOWR('O',29,MTK_SMI_BWC_MM_INFO)` = `0xc0384f1d`; 56-byte struct
  `smi_bwc_mm_info_t` copied out (`smi_info_util.c:25-35`).
* `_IOW('O',88,MTK_MMDVFS_CMD)` = `0x401c4f58`; 28-byte struct
  `{uint type; int scen; uint sensor_size; uint sensor_fps; uint camera_mode;
  uint venc_size; uint ret;}`, handled by `mmdvfs_handle_cmd`
  (`mmdvfs_mgr.c:310-360`).

The userspace is 32-bit, so SMI ioctls enter `MTK_SMI_COMPAT_ioctl`
(`smi_common.c:1861-1965`); its compat structs have the same sizes and the
compat command numbers therefore equal the ones in the table. It forwards
CONFIG, INFO_SET/GET, DUMP_LARB/COMMON and MMDVFS, and turns any other
command into `-ENOTTY` (`smi_common.c:1960-1961`,
`fs/compat_ioctl.c:1599-1604`). An out-of-range scenario in CONFIG is
rejected by `smi_bwc_config` with raw `-1` (`smi_common.c:1007-1010`), which
the syscall layer reports as `-1` with `errno = EPERM`.

`set_bwc_mm_property` (0x61f8) opens `/dev/MTK_SMI` O_RDONLY, sends
`SMI_BWC_INFO_SET`, logs and closes; failure of the ioctl returns -1, and a
failing `close()` also returns -1 (0x62b0-0x62ea). `get_bwc_mm_property`
(0x6324) opens the same node O_RDONLY, sends `SMI_BWC_INFO_GET` straight into
the caller's 56-byte buffer, closes and returns 0 when the ioctl and close
succeed. Both log and return -1 on open/ioctl failure.

`emi_ddr_type_get` (0x60e0) opens the ddr_type sysfs file O_RDONLY and reads
one byte at a time into a 128-byte stack buffer until `\n`, `\r`, EOF/error or
127 bytes, NUL-terminates, closes, then compares with `strncmp(..., 128)`:
`LPDDR2` -> 0, `DDR3` -> 1, `LPDDR3` -> 2, `mDDR` -> 3, anything else -> -1.
If the open fails it logs, calls `fsync(1)` and returns -1 (0x6102-0x612c).

`emi_bw_ctrl_set` (0x5f98) gets the profile's EMI string from the helper; if
null logs two errors and returns -1 without touching sysfs. Otherwise it
builds `emi + " ON"` or `emi + " OFF"` (64/65 strings at 0x9810/0x9814) in a
128-byte buffer, opens the mem_bw_ctrl sysfs file O_WRONLY, logs the string,
writes `strlen` bytes, closes, returns 0 (0x6004-0x6090). On open failure it
logs, calls `fsync(1)` and returns -1. The stock ignores the write return.

`smi_bw_ctrl_set` (0x5e50) opens `/dev/MTK_SMI` O_RDONLY, maps the profile id
through `profileHelper.getSMIProfile`; a result of -1 logs and returns -1. It
sends `SMI_BWC_CONFIG` with `{scenario=mapped, b_on_off=enable?1:0}`, closes,
and returns 0 on success or -1 if the ioctl fails (0x5e9c-0x5f58). Logs the
scenario and ON/OFF.

The SMI/MMDVFS header structs and ioctl numbers are in
`platform/mt6735-k3.18/media_bwc.h`, including the distinct userspace
`MTK_SMI_BWC_MM_INFO_USER` type name required by the stock C++ mangling.

### 2.3 BWC class methods

`Profile_Change(profile, enable)` (0x5918) is a non-static method (the `this`
pointer in r0 is passed along to the sub-calls and otherwise unused), so the
C++ ABI has `type` in r1 and `enable` in r2, matching the call site in
`libcamdrv.so` at 0x23b68 (`r0=sp`, `r1=type`, `r2=0/1`). It:

1. zeroes a 56-byte `MTK_SMI_BWC_MM_INFO_USER`, calls `get_bwc_mm_property`;
2. copies the 11 fields sensor, video-record, display, TV, fps, venc, vdec
   into a 44-byte `BWC_SETTING` and calls `DumpInfo` (0x5946-0x597c);
3. logs `DDR Type = emi_ddr_type_get()` (0x5986);
4. calls `smi_bw_ctrl_set(type, venc_codec, enable)` and
   `emi_bw_ctrl_set(type, venc_codec, enable)`, ignoring their returns
   (0x599c-0x59f6);
5. calls `profile_add(&info, type)` when `enable`, else `profile_remove`
   (0x59f8-0x5a0c);
6. logs the profile name and `profile_get(&info)` and returns 0
   (0x5a0e-0x5a42).

`profile_add`/`profile_remove` (0x6438/0x644c) modify bit `1 << profile` of
`info->concurrent_profile` and send property 0 (`SMI_BWC_INFO_CON_PROFILE`)
with the new 32-bit mask through `set_bwc_mm_property`; `profile_get`
(0x6462) returns the field. The kernel stores it in
`g_smi_bwc_mm_info.concurrent_profile` (`smi_info_util.c:40-42`). For ids
outside 0..31 the stock's ARM `lsl` produces 0; the replacement does the same.

`SensorSize_Set/Get`, `VideoRecordSize_Set/Get`, `DisplaySize_Set/Get`,
`TvOutSize_Set/Get` (0x5a74..0x5b52) map to property ids 1,2,3,4 and the
matching fields of the 56-byte struct. `Fps_Set/Get` (0x5b54/0x5b68) use
property 5; `VideoEncodeCodec_Set/Get` (0x5b82/0x5b96) property 6;
`VideoDecodeCodec_Set/Get` (0x5bb0/0x5bc4) property 7. Setters return the
result of `set_bwc_mm_property` (0 or -1). Getters zero the return struct
before the call and copy the kernel's fields when the call succeeds.
`SensorSize_Set` and the other setters are non-static methods with the
argument in r1; the getters return `BWC_SIZE` via the sret pointer in r0.

`_Profile_Set` (0x5be0) only logs the "not supported" warning; `_Profile_Add`
(0x5bfc), `_Profile_Remove` (0x5c3c), `_Profile_Get` (0x5c7c) read the mm info,
add/remove/read a profile and log the warning about use outside the library.
`property_name_str_get` (0x5cb8) logs the warning and returns 0.
`modem_speed_profile_set` (0x5dcc) returns 0.

`BWC_SETTING::CalcThroughput_VR/VT` (0x5780/0x57c2) are pure integer/float
calculations over the struct:

```
VR: area = s + vr + disp; r = area*2; if (tv != 0) r += tv;
    result = (uint32)((float)(fps * r) * 1.5f)
VT: r = 2*(s + vr) + vr + 2*disp; if (tv != 0) r += 2*tv;
    result = (uint32)((float)(fps * r) * 1.5f)
```

(`s = sensor_w*sensor_h`, etc., all 32-bit wrapping.) `DumpInfo` (0x580c)
logs the 7 fields.

`BWC_SIZE::LoadFromProperty`/`SetToProperty` and
`BWC_INT::LoadFromProperty`/`SetToProperty` (0x5710-0x577c) are unsupported
and only log the warning, returning the value returned by
`__android_log_print`.

### 2.4 mmdvfs_query / mmdvfs_set

Both are C-linkage functions taking a profile type as the first argument and
a varargs list of `(type, value)` integer pairs terminated by type 8 (the
terminator is a single int; value is not read). The parser at 0x5ce8 fills a
28-byte `MTK_MMDVFS_CMD`: type 0 -> sensor_size (offset 8), 1 -> sensor_fps
(+12), 2/3/4/5 -> camera_mode bits 2/4/8/16, 7 -> venc_size (+20), 8 ends the
list; type 6 and values >7 log `unknown parameter`. Camera-mode bit 1
(`MMDVFS_CAMERA_MODE_FLAG_DEFAULT`) is set initially in `mmdvfs_query`; in
`mmdvfs_set` the initial value is the last camera_mode saved in the library's
`.data` (initially 1) and is written back after parsing (0x6576-0x6588).

Both map the first argument through `profileHelper.getSMIProfile` (a -1
result becomes scenario 0), open `/dev/MTK_SMI` O_RDONLY once into a static
descriptor (initial -1, data at 0xd004), issue `MTK_IOC_MMDVFS_CMD`,
`mmdvfs_query` sets `type=1` and `mmdvfs_set` sets `type=0` before the ioctl.
On ioctl failure both log, close the descriptor and store -1; `mmdvfs_query`
returns `cmd.ret` (0 when the kernel rejected the command), `mmdvfs_set`
returns -1 (0x64e8-0x6532 vs 0x65e0-0x662c). On success both return the
`ret` word written by the kernel. The kernel's D1 handler
(`mmdvfs_mgr.c:309-368`) answers `ret` from `mmdvfs_set_step`/`mmdvfs_query`;
the emulator's values are documented in Part 4.

### 2.5 Configuration and generated data

`BWC_MONITOR::get_smi_bw_state` and `query_hwc_max_pixel` read
`monitor_smi_bw_state` and `monitor_hwc_max_pixel` with
`mtkoss_config_load("media")`, defaulting to `MEDIA_DEFAULT_MONITOR_SMI_BW_STATE`
and `MEDIA_DEFAULT_MONITOR_HWC_MAX_PIXEL` in
`platform/mt6735-k3.18/media_defaults.h` (the stock constants). The profile
tables are regenerated by `tools/media-extract.py` from the stock
`libbwc.so`; no profile table is embedded in the source.

## Part 3 — Deliberate differences

The implemented C++ API matches the stock binaries on every tested return
value, syscall, ioctl argument and sysfs write. The differences that exist
are deliberate:

* **Binder service classes are not implemented.** The stock `libbwc.so`
  exports `BWCService`, `BnBWCService`, `BpBWCService`, `IBWCService`,
  `BWCClient` and `BWManager`; this replacement provides only the C++ media
  API (`BWC`, `BWCProfile`, `BWCProfileAdapter`, `BWCProfileHelper`, `BWCHelper`, `mmdvfs_*`). Reason: no blob in the
  reference image imports those classes and the task covers the C++ API; if a
  runtime lookup of the Binder service exists it will not find one (unknown,
  Part 5).
* **Run-time configuration for the two monitor constants.** The stock
  `BWC_MONITOR` returns fixed literals; the replacement reads the same values
  as defaults from `media.conf` so a phone with different panel constants can
  override them without rebuilding. With no configuration the values are
  identical to the stock library.
* **Unused structure padding is zeroed.** The replacement zeroes
  `M4U_MOUDLE_STRUCT` (including `MVAEnd`) and the dump-pagetable argument
  before filling the fields the kernel reads; the stock leaves some of those
  bytes uninitialised. Reason: deterministic data passed to the kernel; the
  kernel never reads `MVAEnd` (`m4u.c:2011-2013,2034`) and the 32-bit compat
  path rejects `DUMP_PAGETABLE` before reading it (`m4u.c:2398-2399`). No
  observable behaviour changes.
* **Log text is diagnostic.** The replacement keeps the stock log messages
  for the API paths, but logs are not part of the binary contract and are not
  compared by the differential tests.

## Part 4 — Emulated kernel answers (audit)

`tests/emu.c` answers the calls both libraries make; `tests/answers.c` checks
its answers against the kernel ABI, and `tests/run.sh` compares the printed
answers and key trace lines. Kernel configuration checked:
`arch/arm64/configs/ct07_go_defconfig` has `CONFIG_ARCH_MT6735=y` (:24),
`CONFIG_MTK_SMI_EXT=y` (:196), `CONFIG_MTK_EMI_D1P=y` (:280); `CONFIG_MTK_M4U`
and `CONFIG_MTK_EMI_BWL` default to `y`; no Trustonic TEE is configured
(`M4U_TEE_SERVICE_ENABLE` undefined, `m4u_priv.h:10-12`). The userspace is
32-bit, so compat ioctl dispatch applies (`fs/compat_ioctl.c:1543-1610`).

### 4.1 `/proc/m4u`

The node is created by `proc_create("m4u", 0, NULL, &m4u_fops)`
(`2.0/m4u.c:2609`). Answers:

| emulator answer | kernel evidence |
|---|---|
| `open("/proc/m4u")` succeeds | `m4u.c:2609`, `.open = MTK_M4U_open` (`m4u.c:2409-2416`) |
| POWER_ON/OFF, DUMP_INFO, MONITOR_START/STOP -> 0 | compat forwards (`m4u.c:2388-2395`); handlers `m4u.c:1986-2001,2040-2047,2088-2103`; power/monitor return 0 (`m4u_hw.c:784-792,1387-1430`) |
| ALLOC_MVA writes MVAStart at +16 and returns 0; size 0 -> `-EINVAL`; fixed-MVA overlap/zero -> `-EINVAL`; injected failure -> `-ENOMEM` | compat translates 28-byte struct (`m4u.c:2310-2349`); handler copies and calls `m4u_alloc_mva`, copies back `MVAStart` (`m4u.c:2004-2022`); size check `m4u_mva.c:206-207` -> `m4u.c:642-647`; fixed checks `m4u_mva.c:259-296` |
| DEALLOC_MVA success removes state; unknown/injected -> `-EINVAL` | compat forwards (`m4u.c:2350-2366`); miss check `m4u.c:773-787` |
| CACHE_SYNC range types 0..2 match known allocation (va/size equal) -> 0, mismatch/unknown -> raw -1 (`EPERM`); sync 3 -> 0; sync 4 -> raw -1; sync 5 or >=6 -> 0 | compat translates 20 bytes (`m4u.c:2368-2380`); handler `m4u.c:2049-2059`; `m4u_cache_sync` checks `m4u.c:1041-1046,1049-1054,1068-1070,1065-1077` |
| DMA_OP matching allocation -> 0; mismatch -> raw -1 (`EPERM`) | compat translates 24 bytes (`m4u.c:2382-2396`); handler `m4u.c:2061-2071`; `m4u_dma_op` `m4u.c:1123-1132,1195` |
| CONFIG_PORT -> 0; CONFIG_PORT_ARRAY -> 0; CACHE_FLUSH_ALL -> 0 | forwarded (`m4u.c:2391-2395`); handler `m4u.c:2074-2083,2105-2106,2109-2125` |
| CONFIG_MAU, CONFIG_TF, DUMP_PAGETABLE, unknown -> `-ENOTTY` (compat default); SEC_INIT -> `-EINVAL` | not in `MTK_M4U_COMPAT_ioctl` switch (`m4u.c:2309-2400`), `-ENOIOCTLCMD` -> `-ENOTTY` (`fs/compat_ioctl.c:1599-1604`); SEC_INIT forwarded but native TEE arm compiled out -> default `-EINVAL` (`m4u.c:2153-2168`) |

### 4.2 `/dev/MTK_SMI` and EMI sysfs

The device is created at `smi_common.c:1565-1573`; compat dispatch is
`smi_common.c:1861-1965`. Answers:

| emulator answer | kernel evidence |
|---|---|
| BWC_CONFIG scenario 0..13 -> 0; outside or injected -> raw -1 (`EPERM`) | compat forwards (`smi_common.c:1868-1894`); `smi_ioctl` calls `smi_bwc_config` (`:1319-1330`); range check raw -1 (`:1007-1010`), success 0 (`:1189-1197`) |
| INFO_SET stores properties 0..7 of the 56-byte state and returns 0 | compat translates/forwards (`smi_common.c:1896-1919`); handler calls wrapper (`:1333-1336`); `smi_bwc_mm_info_set` (`smi_info_util.c:9-22,40-85`) |
| INFO_GET returns the 56-byte state, initial `hw_ovl_limit=0xdd7c00` | compat translates (`smi_common.c:1922-1954`); copy-out (`smi_info_util.c:25-35`); initializer `smi_common.c:274-278`, macro `:54-55` |
| MMDVFS SET updates state and returns 0 (ret=-1 for scen >= 20); QUERY returns 2/3/4/5 per step comparison; type 2 leaves ret untouched | compat forwards (`smi_common.c:1957-1959`); handler copies 28 bytes (`:1365-1380`, struct `mt_smi.h:88-99`); `mmdvfs_handle_cmd` (`mmdvfs_mgr.c:309-368`), `mmdvfs_set_step` (`:234-296`), steps (`:75-84`); query comparison `:335-356`; unknown type BUGs (`:363-365`) |
| unknown SMI ioctl -> `-ENOTTY` | compat default `-ENOIOCTLCMD` (`smi_common.c:1960-1961`) -> `-ENOTTY` |
| ddr_type read returns `LPDDR3_1600\n` or `LPDDR2_1066\n` | driver/attribute `emi_bwl.c:573-577`; `ddr_type_show` emits exactly those strings from `get_dram_type()` reading `DRAMC_ACTIM1` bit 28 (`:340-349,431-438`) |
| concurrency_scenario store returns count for any string matching one of the four D3 strings + ON/OFF | registered `emi_bwl.c:562-567`; store compares `con_scen_str` and `ON`/`OFF` (`:508-533`), returns count regardless (`:532`) |
| injected open/ioctl failures | test-only controls, not kernel answers |

### 4.3 Assumptions and limits

1. **M4U MVA token.** The emulator returns `0x10000000`, `+4 KiB` per
   allocation, and tracks it; the kernel returns whatever `m4u_do_mva_alloc`
   finds (`m4u_mva.c:197-257`) and fixed allocations follow
   `m4u_do_mva_alloc_fix` (`:259-...`). The replacement never invents an MVA.
2. **Failure injections.** `EMU_M4U_FAIL_*`, `EMU_SMI_FAIL_*`,
   `EMU_FAIL_*_OPEN` are artificial; they check error paths and their errno
   values are not claims about hardware.
3. **M4U register programming.** CONFIG_PORT, CONFIG_PORT_ARRAY, monitor and
   power return values match the kernel success paths, but LARB registers and
   clocks are not modelled; invalid-port hardware errors are not exercised.
4. **SMI state.** The emulator stores the 56-byte `g_smi_bwc_mm_info` but
   does not maintain concurrency tables or recompute `hw_ovl_limit` after
   scenario changes (`smi_common.c:100-102,1064-1157`). No test reads
   INFO_GET after a scenario change.
5. **MMDVFS hardware state.** The emulator models `is_vcorefs_can_work()`
   returning true (`mmdvfs_mgr.c:244-245`, `mt_vcore_dvfs_1.c:297-302`).
   That depends on `dram_can_support_fh()` reading DRAM register `0xf4`
   bit 15 (`mt_dramc.c:944-957`), which is **unknown** on a real phone; if
   clear, `mmdvfs_set_step` returns 0 without updating the step and the
   sequence `set 8 -> query 8` would answer LOW2LOW (2) instead of HIGH2HIGH
   (5). The default step is LOW on this 240x320 panel
   (`mmdvfs_mgr.c:109-124`); only ICFP (8) and FORCE_MMDVFS (11) query HIGH
   in the D1 build (`:170-176`); `MMDVFS_SCEN_COUNT` is 20
   (`mmdvfs_mgr.h:128-131`); `CONFIG_MTK_SMI_EXT=y` selects D1
   (`smi/Makefile:16-19`).
6. **DDR string.** `EMU_DDR_TYPE` defaults to `LPDDR3_1600`, but the kernel
   can return either `LPDDR3_1600` or `LPDDR2_1066` depending on the DRAM
   strap. The tests feed both real strings and four non-kernel strings
   (`LPDDR2`, `DDR3`, `LPDDR3`, `mDDR`, plus `HBM`) to cover every parser
   branch. Which one the phone returns is unknown without reading the
   register.
7. **Property values.** The emulated property service reads
   `EMU_PROP_MTK_M4U_MAU_ENABLE` and otherwise returns the caller's default;
   the reference system tree sets none of the media properties. A phone's
   `build.prop` could differ.
8. **Per-process state.** The emulator starts fresh in each driver process;
   on a phone SMI/MMDVFS/M4U state is kernel-global across processes. The
   tests compare process-local sequences and do not claim cross-process
   state.

## Part 5 — Unknowns and open questions

* Whether any non-linked runtime lookup uses the stock `libbwc.so` Binder
  service (`BWCService`/`BWCClient`) is unknown; no blob in the reference
  tree imports those classes. A `dlsym` or `ServiceManager` lookup would not
  find a service.
* Whether `dram_can_support_fh()` is true on the phone (the MMDVFS `ret`
  values above), and whether the DRAM strap reports `LPDDR3_1600` or
  `LPDDR2_1066`.
* The actual property values (`mtk.m4u.mau.enable`) on a booted phone; the
  test world controls them.
* The synthetic MVA returned by the emulator is not a prediction of the
  kernel allocator; physical addresses, LARB registers, cache/SMI state and
  clock programming are not modelled.
* No phone run is claimed: the tests prove that both libraries make the same
  calls, receive the same answers and return the same results under the
  audited kernel model, not behaviour on hardware.

## Part 6 — Build-time data and tests

`tools/media-extract.py` reads the static initializer of the stock
`libbwc.so` (dynamic symbol `BWCProfile` constructor calls in `.init_array`)
and emits `media_stock_generated.h` with the profile entries; no vendor
table or blob is committed. The profile count comes from the exported
`profileSetting`/`defaultProfileSetting` data symbols (16 bytes per
`BWCProfile`), and the initializer is identified by checking that its
constructor calls write exactly those two exported tables in order — the
MT6735 stock library has 16 profiles, the MT6757 stock library 18, and the
two tables can differ per entry (the MT6757 default table repeats id 7 at
index 9, where the platform table has id 9), so the generated header carries
per-table id and name fields. The device names the stock library in
`BoardConfig.mk` as `MTKOSS_media_STOCK_BWC_LIB`; the build falls back to
`$(MTKOSS_SYSROOT)/system/lib/libbwc.so`, and the tests use
`$MTKOSS_SYSROOT`.

`tests/run.sh <outdir>` builds the generated table, the replacements with
`-DMTKOSS_CONFIG_DIR=<test dir>` (installing
`devices/${MTKOSS_DEVICE}/media/*.conf` there), a no-configuration build, an
override-configuration build, the emulated kernel shim, the ABI probe and the
drivers. It checks:

* the platform ABI constants and emulated kernel answers against the kernel
  lines in Part 4 (`tests/answers.c`, expected output and trace patterns);
* stock vs replacement stdout and complete kernel trace for libm4u (`normal`,
  `openfail`, `allocfail`, `deallocfail`) and libbwc (`normal`, `setget`,
  `change`, `ctrl`, `ddr` over eight strings, `mmdvfs`, `helpers` and the
  failure injections);
* the no-configuration build against the stock `setget` run, proving the
  platform defaults reproduce the stock library;
* the two `media.conf` keys with an override directory (state non-zero and
  state zero fallback).

Logs, traces and generated files stay under `<outdir>`; none are committed.

## Part 7 — MT6757 (Meizu Pro 7s) port

The same component source compiles for the MT6757 platform headers
(`platform/mt6757-k4.4/media_m4u.h`, `media_bwc.h`); every stock ABI
difference sits behind a capability macro defined in one platform header
only. Stock addresses below are file offsets in the Pro 7s
`system/vendor/lib/libbwc.so` / `libm4u.so` (Thumb, symbol value includes
the thumb bit); kernel citations are the pristine 4.4 drop
(`drivers/misc/mediatek/...`).

### 7.1 Stock ABI differences found by the differential test

| area | MT6735 stock | MT6757 stock | macro (defined on) |
|---|---|---|---|
| `BWC::emi_bw_ctrl_set` | 3 args, internal buffer, fsync on open failure, info log on success | 4 args `(profile, codec, on, char* buf)`: NULL buf or unmapped profile -> -1; `strcpy`+`strcat` into the caller buffer; no fsync, no success log (0x7070) | `MEDIA_BWC_EMI_CTRL_SET_WITH_BUFFER` (mt6757) |
| DDR type read | `emi_ddr_type_get` reads the sysfs file inline | exports `emi_ddr_type_string_get(char*, int)` (0x7144): byte-at-a-time read via `__read_chk`, stops at `\n`/`\r`/short read, returns `close()`'s result; error paths return the log result; `emi_ddr_type_get` (0x71d0) parses through it, result unchecked; `Profile_Change` calls it directly | `MEDIA_BWC_DDR_TYPE_STRING_GET` (mt6757) |
| `BWCProfile` ctor | `(int, char*, int, char*)` | `(int, const char*, int, const char*)` | `MEDIA_BWC_PROFILE_CTOR_CONST` (mt6757) |
| `BWC::_Profile_Add`/`_Profile_Remove` | return the `__android_log_print` result (0x5c30/0x5c70 tail, plain epilogue) | return 0: the stack-canary epilogue overwrites r0 with the canary difference (0x6df0-0x6e00, 0x6e68-0x6e78) | `MEDIA_BWC_PROFILE_ADD_RETURNS_LOG` (mt6735) |
| the seven `BWC::*_Set` wrappers | return the `set_bwc_mm_property` result | return 0: same canary epilogue discards the helper result, even on failure (SensorSize_Set 0x6a36-0x6a46, Fps_Set 0x6c36-0x6c46) | `MEDIA_BWC_SETTER_RETURNS_HELPER_RESULT` (mt6735) |
| MMDVFS vararg protocol | types 0-7, terminator 8; camera types 2-5 | types 0-10, terminator 11; camera types 2-9 (7/8 alias IVHDR, 9 aliases STEREO); parse loop 0x7538, jump table 0x7564-0x758c | `MEDIA_MMDVFS_ARG_*` / `MEDIA_MMDVFS_CAMERA_ARGS` (both headers) |
| MMDVFS exports | `mmdvfs_query`/`mmdvfs_set` only | adds `mmdvfs_get_current_step` (0x76f8), `mmdvfs_get_current_mmclk` (0x7702), `mmdvfs_get_current_mmclk_step` (0x7628), `mmdvfs_platform_config` (0x7710, returns 0 always — canary epilogue), `mmdvfs_resovle_step_from_cmd` (0x761c), `mmdvfs_resovle_mmclk_from_cmd` (0x7620), `mmdvfs_direct_mmclk_step_set` (0x78f8) | `MEDIA_BWC_MMDVFS_V2_EXPORTS` (mt6757) |
| MMDVFS command struct | 28 bytes, ioctl 0x401c4f58, types SET/QUERY/MMSYS_SET | 40 bytes (adds boost_disable, ddr_type, step, venc_size), ioctl 0x40284f58, types SET/QUERY/GET/CONFIG/STEP_SET | platform header struct + `MEDIA_MMDVFS_V2_MODEL` (mt6757) |
| `mmdvfs_query`/`mmdvfs_set` | zero cmd, camera_mode=DEFAULT before parse, type after parse; set keeps a static camera_mode across calls | identical behaviour (verified: query 0x7430 sets camera_mode=1 at 0x7462 via the post-incremented base register, type=1 at 0x747e; set 0x77e4 loads/stores the camera_mode global at 0x7816-0x782e, type=0 at 0x7838; both zero the full 40-byte cmd with NEON stores) | unchanged code |
| `libm4u.so` exports | 61 `M4U_PORT_*` OBJECT symbols | none; adds `m4u_cache_flush_by_range(int, unsigned long, unsigned int, unsigned int)` (0x1bec) issuing DMA_OP with `M4U_DMA_FLUSH_BY_RANGE`, eDMADir left uninitialised | `MEDIA_M4U_EXPORT_PORT_CONSTANTS` (mt6735), `MEDIA_M4U_DMA_TYPE_FLUSH_BY_RANGE` (mt6757) |
| fortified syscalls | plain `read`/`write` (interposable) | `__read_chk`/`__write_chk`; the phone's libc `__write_chk` (0x50cac) tail-branches to an internal implementation that bypasses LD_PRELOAD | `MEDIA_BWC_FORTIFY_SYSCALL_WRAPPERS` (mt6757, test emulator interposes the chk variants) |
| profile tables | 16 profiles, 32 ctor calls | 18 profiles (adds `BWCPT_VIDEO_PLAYBACK_HIGH_FPS`, `BWCPT_VIDEO_PLAYBACK_HIGH_RESOLUTION`), 36 ctor calls, const ctor mangling; default table repeats id 7 at index 9 | extracted by symbol, `tools/media-extract.py` |

### 7.2 MMDVFS v2 emulated kernel model (audit)

`tests/emu.c` answers the 40-byte `MTK_IOC_MMDVFS_CMD` with the v2 model
behind `MEDIA_MMDVFS_V2_MODEL`; `tests/answers.c` probes it and
`platform/mt6757-k4.4/media-answers.expected` holds the hand-computed
values, which the run confirmed. Kernel evidence (pristine drop):

| emulator answer | kernel evidence |
|---|---|
| init: every scenario voltage DEFAULT_STEP, current step = default step, mmsys clk MEDIUM, `g_mmdvfs_cmd` zeroed | `mmdvfs_mgr_v2.c:1436-1452` (mmdvfs_init), `:126` (current_mmsys_clk), `:1422-1431` (init_ddr: LPDDR3 -> is_lpddr4=0 else 1) |
| default step: LPDDR4 -> LOW_LOW (3), else LOW (0) | `mmdvfs_get_default_step` `:201-212` (MMDVFS_O1) |
| SET: update_cmd keeps non-zero sensor_size/fps and always camera_mode; concurrency bit missing -> ret=-1; else set_step(query, clk_query) | `mmdvfs_handle_cmd` `:1208-1221`; `mmdvfs_update_cmd` `:400-415`; concurrency mask from the SMI table `smi_common.c:1547-1566` |
| query fills the cmd in place from the last SET cmd when sensor_size/fps are 0 and camera_mode == DEFAULT(1); VR/VSS -> get_vr_step, VR_SLOW -> get_smvr_step, ICFP -> HIGH, else default step | `mmdvfs_query` `:270-321`; `get_vr_step` O1 `:713-748`; `get_smvr_step` O1 `:767-773`; voltage enum `mtk_smi.h:71-76` |
| get_vr_step: sensor >= 10 MP or camera_mode & (PIP\|VFB\|EIS\|STEREO) -> HIGH, else LOW; IVHDR joins the mask only on a WQHD panel | `get_vr_step` O1 `:722-748`; `MMDVFS_PIXEL_NUM_SENSOR_FULL` |
| mmsys clk query: VR -> HIGH on >=10 MP or PIP\|STEREO, else MEDIUM; VR_SLOW/ICFP -> HIGH; else MEDIUM | `mmsys_clk_query` `:220-267` |
| set_step: scen >= 24 -> -1; recompute final = any HIGH ? HIGH : any LOW ? LOW : any LOW_LOW ? LOW_LOW : DEFAULT_STEP; mmsys clk = final==HIGH ? HIGH : MEDIUM | `mmdvfs_set_step_with_mmsys_clk_low_low` O1 `:842-1000` (scen check `:880-884`, final `:946-971`) |
| QUERY: rank table {1,2,-1,0} over {LOW,HIGH,DEFAULT_STEP,LOW_LOW}; current<query -> LOW2HIGH(4), > -> HIGH2LOW(3), equal -> HIGH?HIGH2HIGH(5):LOW2LOW(2) | `mmdvfs_handle_cmd` QUERY `:1225-1258` |
| GET: ret = current_step & 0xFF \| (mmsys_clk << 8) & 0xFF00 | `:1260-1270`; field masks `mmdvfs_mgr.h:126-128` |
| CONFIG: ret untouched; ddr_type == 0xFF -> init_ddr else is_lpddr4 = ddr_type | `:1272-1281` |
| STEP_SET: ret = set_step(scen, step&0xFF, (step>>8)&0xFF); range check only logs | `handle_step_mmmclk_set` `:1176-1197` |
| unknown type: ret untouched, no BUG (D1 BUGs) | `:1286-1289` default case |
| SMI CONFIG updates the concurrency count/mask (off only when the count is non-zero) | `smi_bwc_config` `smi_common.c:1547-1565` |
| ioctl copies the mutated cmd back to userspace | `smi_common.c:1837-1858` |
| DMA_OP FLUSH_BY_RANGE: same buffer lookup as MAP/UNMAP (unknown mva or size/va mismatch -> raw -1), direction ignored | `m4u/2.0/m4u.c:1150-1180` (lookup), `:1239-1240` (flush ignores dir) |
| MMDVFS ioctl number 0x40284f58 (40-byte struct) | `mtk_smi.h:178` (`_IOW('O', 88, MTK_MMDVFS_CMD)`) |

Simplifications of the v2 model (all also listed in the emu.c header
comment): `mmdvfs_notify_scenario_enter/exit` voltage effects are not
modelled (only the SMI concurrency mask is tracked); `is_force_camera_hpm()`
and `is_force_max_mmsys_clk()` are assumed false; the LCD resolution is FHD
unless `EMU_MMDVFS_LCD_WQHD` is set (the Pro 7s panel is 1080x1920), so the
get_vr_step HPM mask excludes IVHDR; the `check_if_enter_low_low` display
limiting is not modelled; `mmdfvs_adjust_mmsys_clk_by_hopping` is modelled
as always accepting (current_mmsys_clk follows the final step);
`is_boost_disable` (camera monitor only) is not modelled; the mmsys clk
request argument of set_step does not influence the modelled clock (the
kernel recomputes it from the scenario voltages).

### 7.3 Test status

`components/media/tests/run.sh` passes against the Pro 7s stock blobs
(`MTKOSS_SYSROOT` = the Pro 7s system dump, `MTKOSS_PLATFORM=mt6757`,
`MTKOSS_DEVICE=meizu-pro7s`): the ABI probe matches
`platform/mt6757-k4.4/media-answers.expected` and the trace patterns, and
every driver scenario (m4u normal/openfail/allocfail/deallocfail; bwc
normal/setget/change/ddr over seven strings/ctrl/mmdvfs/helpers plus the
failure injections, the no-configuration build and the two config overrides)
produces identical stdout, exit status and emulated kernel trace between
the stock libraries and the replacement. The CT07 run still passes with
all outputs byte-identical to the pre-port baseline. Not claimed: behaviour
on the phone; the Binder service classes remain unimplemented on both
platforms.

## Part 8 — MT6735/MT6737 on the 4.9 kernel (Meizu M5c)

The M5c stock `libm4u.so` has the same `.text` as the CT07 one; only the port
constants differ (D2 list, `platform/mt6735-k4.9/media_m4u.h`). The kernel
spells port 16 `IMGO2O`, the library exports it as `M4U_PORT_IMG2O`.

The stock `libbwc.so` was built for the 3.18 kernel of the phone:

| | stock library | 4.9 kernel |
|---|---|---|
| scenario numbers | 3.18 `mt_smi.h:34-47` (VR 1, VP 3, ICFP 8, VSS 10) | `mtk_smi.h:44-65` (VR 12, VP 9, ICFP 17, VSS 14) |
| MMDVFS command | 28 bytes, 0x401c4f58 | 44 bytes, 0x402c4f58 |

On 4.9 the stock library therefore reports the wrong scenario (its ICFP is read
as SWDEC_VP) and its MMDVFS requests end in -ENOTTY. The replacement keeps the
stock numbers in the profile tables and the C++ API and converts them at the
ioctl (`kernel_scenario()` in `bwc.cpp`, list `MEDIA_BWC_STOCK_SCENARIOS` in the
platform header).

Tests: the stock library runs with `EMU_STOCK_ABI=1`, where the emulated node
converts its requests to the 4.9 form before handling and logging them, so equal
traces mean an equal request in 4.9 terms. The conversion list is checked by
name against the 3.18 platform header, and one case runs the stock library
without the variable to show the refused command.

The emulated MMDVFS follows the SMI_D2 build of `smi/mmdvfs_mgr.c`. Limits: the
panel is HD, and the 4 s timeout of the camera monitor is not modelled. Not
claimed: behaviour on the phone.

## Part 9 — the 64-bit libraries (Meizu M5c, Meizu Pro 7s)

Same source, tables and requests as the 32-bit ones. What differs:

| | 32-bit stock | 64-bit stock |
|---|---|---|
| M4U structures with a user address | 28, 20, 24 bytes (kernel compat path) | 40, 24, 32 bytes (the kernel's own structures) |
| `BWC_SIZE`, the sizes in `BWC_SETTING` | 4 bytes each | 8 bytes each: the members are `long` (`SensorSize_Set` reads offsets 0 and 8, M5c 0x7d08-0x7d10, Pro 7s 0xa578-0xa57c) |
| `CalcThroughput_VR/VT` | 32-bit arithmetic, wraps | 64-bit arithmetic, returns `unsigned long` (M5c 0x7890, 0x78e8) |
| `profile_add`/`profile_remove`, id outside 0..31 | bit mask 0 | shift modulo 32 (`lsl w`, M5c 0x8c94) |
| `m4u_port_array_init` return value | the array | undefined on the M5c (0x2570 leaves x0 alone); not compared |
| MT6757 setters, `_Profile_Add`/`_Profile_Remove` | return 0 (part 7.1) | return the real result: the canary check uses x8 (Pro 7s 0xa588-0xa590) |

The size members matter most: a caller compiled for the 64-bit library passes
two 8-byte numbers, so a build with `int` members would read a wrong height.

The profile tables are extracted from the 32-bit library for both builds. The
64-bit comparison prints every entry through the stock helper, so it fails if
the two stock libraries ever disagree.

On the M5c the 64-bit users are the same six as the 32-bit ones (hwcomposer,
libacdk, libcam3_hwpipeline, libcamdrv, libcamdrv_FrmB, libvcodec_utility). They
import nine functions, all implemented here.
