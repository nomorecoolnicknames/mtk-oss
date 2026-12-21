# nvram — specification

Replacement for the stock NVRAM stack: `libcustom_nvram.so`, `libnvram.so`,
`libnvram_platform.so`, `libnvram_sec.so`, `libnvram_daemon_callback.so`,
`nvram_daemon`, `libnvramagentclient.so` and `nvram_agent_binder` on
MT6735/MT6737 with a MediaTek 3.18 kernel and 32-bit userspace.  `libfile_op.so`
and `libhwm.so` are analysed here but stay stock.

This file merges the stream's per-binary specifications.  Addresses are virtual
addresses or `.dynsym` values in the stock binary; `file:line` is the kernel,
device or Android source line that supports the claim.  A claim marked guess
lists what would settle it under Unknown.

## Deliberate differences from the stock binary

Each difference below is deliberate and is exercised by `tests/run.sh`:

1. **An existing record file is never replaced by defaults.**  A version
   mismatch, a checksum mismatch, a size mismatch or a damaged version file is
   reported; the record keeps its bytes and the version file records the table
   version.  The stock library resets or converts records in those cases
   (`libnvram` spec).  Reason: calibration data loss.
2. **Every record and version-file write is atomic.**  `write_file_atomic()`
   writes a temporary file in the same directory, preserves the replaced file's
   mode and owner, fsyncs, renames, and fsyncs the directory.  The stock library
   opens the destination with `O_TRUNC`; a crash or full disk loses the record
   there (`tests/run_faults.sh` shows it).
3. **Restore and conversion paths refuse.**  `NVM_RestoreFromFiles_OneFile`,
   `NVM_RestoreFromBinRegion_OneFile`, `NVM_DataVerConvert` and
   `NVM_DataVerConvertAll` validate arguments, log and write nothing, because
   the backup-area layout has not been verified against a phone partition.
   `NVM_GetBackupFileNum` refuses instead of returning invented zeros for the
   same reason.  Reason: never rewrite calibration data without a verified map.
4. **A negative LID is refused.**  The stock `NVM_GetFileDesc` bounds check only
   checks the upper end and reads before the table; the replacement returns
   `{-1, lid, isRead}`.
5. **Special LID 59 (`PRODUCT_INFO`) is read-only.**  A write handle is refused
   because that partition holds product/serial identity data.
6. **The binder agent and client refuse identity writes.**  LIDs 1 (`BT_Addr`),
   53 (`WIFI`) and 59 (`PRODUCT_INFO`), and names containing `BT_Addr`,
   `PRODUCT_INFO`, `WIFI` (except `WIFI_CUSTOM`), `IMEI` or `Barcode`, are
   refused with a log line.  Reads are unchanged.  Reason: the stock service has
   no permission check and lets any binder caller write identity data.
7. **`NVM_CheckBackFlag`/`NVM_CheckMDBackFlag` return false on regular files.**
   This matches the stock code's five-byte-then-sixth-byte read; the earlier
   replacement accepted them, which was wrong.
8. **`NVM_DataVerConvert` and `NVM_DataVerConvertAll` do not migrate.**  See
   item 3.
9. **The stock `NVM_UpdateFileVerNo` legacy add path is not replicated.**
   Once the version file has been rewritten to the record form, a `get()` of
   a valid LID whose record file does not exist yet makes the stock library
   seek to `lid * 4` -- the legacy four-bytes-per-LID layout -- and write the
   new version byte there, inside the 74-byte-record file, corrupting an
   unrelated record.  Evidence: `mov.w r1, sl, lsl #2` at `0x3bb8` with the
   `lseek` at `0x3bbe` in `NVM_UpdateFileVerNo` on both phones' blobs (CT07
   `libnvram.so` build 35327ad6..., M5c build 7cf6b9f1...; the record-form
   path computes `lid * 74 + 74` with `mla` at `0x4144`, record size loaded
   at `0x4140`).  Reproduced empirically on both blobs: on the M5c a get of
   LID 74 wrote `000\0` at offset 296 over AUXADC's record name; on the CT07
   a get of LID 73 wrote at offset 292 over BT_Addr's version.  The
   replacement appends a properly formed record instead.  Reason: replicating
   a data-corruption bug would destroy calibration data.  The differential
   test derives its probe LIDs from the device's LID count
   (`tests/run_misc.sh`) so the corrupted-record comparison never fires.

## Exported interfaces and structures

The shared structures are in `include/nvram.h` and `include/nvram_records.h`:
`F_ID` (12 bytes, returned by value), `F_INFO` (86 bytes), `TCFG_FILE`
(100 bytes), `NVRAM_PLATFORM_T`, `TABLE_FOR_SPECIAL_LID`.  The record table
contains 49 common and 25 custom LIDs; the generated C sources are produced at
build/test time by `tools/nvram-extract-defaults.py` from the phone's own
`/system/lib/libcustom_nvram.so`, so no vendor bytes live in this repository.

## Test world audit

Every answer of the emulated kernel in `tests/sandbox.c` comes from the platform
headers (`platform/mt6735-k3.18/nvram_kernel.h` and `nvram_platform.h`), which
cite the kernel or framework line:

| emulated answer | kernel evidence |
|---|---|
| `/dev/mtk-adc-cali`, ioctls `_IOW('k',1..3,int)` copy 36/36/4 bytes and return 0 | `drivers/misc/mediatek/auxadc/mt_auxadc.c:144-149,544-616,1706-1709` |
| `/dev/gsensor` (only sensor node built), ioctl numbers, answer 0 for libhwm's commands and `-EINVAL` otherwise | `arch/arm64/configs/ct07_go_defconfig:225-229`, `drivers/misc/mediatek/accelerometer/mir3da/mir3da_cust.c:81,608-809,818,1547`, `drivers/misc/mediatek/hwmon/include/sensors_io.h:29-38` |
| `/sys/class/BOOT/BOOT/boot/boot_mode`, 0644, prints `%d\n`; `ADVMETA_BOOT = 5` | `drivers/misc/mediatek/include/mt-plat/mt_boot_common.h:6,11,22-24`, `drivers/misc/mediatek/boot/mt_boot_common.c:126-128,144,192-205` |
| `MEMGETINFO` fields type 4, flags 0x400, size from file, erasesize 128 KiB, writesize 512, oobsize 0 | `drivers/misc/mediatek/dum-char/v2/dumchar.c:617-627`, `include/uapi/mtd/mtd-abi.h:97,102,126-134` |
| `MEMERASE` 0xFF-fills the range and returns 512 for non-empty erase | `drivers/misc/mediatek/dum-char/v2/dumchar.c:628-698` |
| `/data/nvram` symlink to `/nvdata`, fstab partition layout, only gsensor and auxadc nodes exist | `platform/mt6735-k3.18/nvram_platform.h` (init.mt6735.rc:110-111, fstab.mt6735:18,26-29), `devices/ctyon-ct07/nvram/fixtures/testworld.env`, `fixtures/fstab.mt6735`, `nvram.conf` |

`tests/run.sh` asserts these answers after the differential runs.  The libhwm
test uses its own shim, `tests/hwm_sandbox.c`; its answers are audited in
`AUDIT.md`.

The second platform, `platform/mt6735-k4.9` (Meizu M5c), is audited the same
way by the k4.9 branch of `tests/run.sh`; its citations live in
`platform/mt6735-k4.9/nvram_kernel.h`.  Two answers there are a **modeled
superset**, not kernel-verified: no driver in the 4.9 tree answers
`MEMGETINFO`/`MEMERASE` for the NVRAM partitions (the 3.18 dum-char driver is
absent; only `drivers/mtd/mtdchar.c:712,726` implements them and no MTD chip
or char driver is enabled, `arch/arm64/configs/m5c_defconfig:1097-1161`), so
the test world keeps the 3.18 emulation to keep the differential comparison
valid, and `tests/run.sh` prints these as NOTE lines rather than PASSes.  On
the phone the ioctls would fail; what the stock blob does then is unknown and
would be settled by an on-phone adb run.

Two opens appear only on the stock side of the differential runs and are
filtered as noise in `tests/run_diff.sh` and `tests/run_daemon.sh`: stock
`libnvram.so` NEEDs `libfs_mgr.so` and `libc++.so` (readelf -d on both
phones' blobs), which pull in libselinux/libcrypto (BoringSSL reads
`/proc/cpuinfo` at init for CPU feature detection) and libcutils' klog
(opens `/dev/kmsg` on first use).  The replacement NEEDs neither, so it never
opens those files; the record data compared is unaffected.


---

## The record table and the file format

Everything here is what the rest of the phone depends on: other blobs call
`NVM_GetFileDesc` and size their buffers from the numbers in this table.  Get a
record size wrong and a calibration blob writes past the end of its buffer.

Evidence comes from two blobs, `libcustom_nvram.so` (the table) and
`libnvram.so` (the format).  Addresses are file virtual addresses.

### `TCFG_FILE`, 100 bytes

From the Android 11 tree, `vendor/mediatek/hidl/bluetooth/{libnvram.h,
CFG_file_public.h}` (a copy of MTK's header, so the field names are theirs), and
confirmed byte by byte by walking the arrays:

| off | size | field |
|---|---|---|
| 0 | 70 | `char cFileName[FILENAMELENGTH]` — absolute path |
| 70 | 4 | `char cFileVer[FILEVERLENGTH]` |
| 76 (0x4c) | 4 | `int i4RecSize` |
| 80 (0x50) | 4 | `int i4RecNum` |
| 84 (0x54) | 4 | `FILE_DEFAULT_TYPE stDefualType` (sic) |
| 88 (0x58) | 4 | `char *pDefualtVaule` |
| 92 (0x5c) | 4 | `int bDataProcessingType` |
| 96 (0x60) | 4 | `pfConvertFunc NVM_DataConvertFunc` |

`FILENAMELENGTH` 70 and `FILEVERLENGTH` 4 are the constants in that header.

### `F_ID` — what `NVM_GetFileDesc` returns

```
typedef struct { int iFileDesc; int ifile_lid; bool bIsRead; } F_ID;   /* 12 bytes */
```

Returned **by value through a hidden pointer**: every caller in the stock
binaries passes a stack buffer as `r0` (`str F_ID` in the disassembly, for
example `nvram_daemon` at 0x17fa).  The visible parameters follow:
`(int lid, int *pRecSize, int *pRecNum, bool isRead)`.

### `F_INFO`, `NVRAM_PLATFORM_T`, `TABLE_FOR_SPECIAL_LID`

Same header:

```
typedef struct { char cFileVer[4]; char cFileName[70]; int i4RecSize;
                 int i4RecNum; int i4MaxFileLid; } F_INFO;         /* 86 bytes */
typedef struct { int log_block; int resv_block; int DM_block;
                 int layout_version; int header_offset; } NVRAM_PLATFORM_T;
typedef struct { int lid; off_t start_address; off_t size; } TABLE_FOR_SPECIAL_LID;
```

### The two tables

| what | where | count |
|---|---|---|
| `g_akCFG_File` | `libcustom_nvram.so` `.data.rel.ro` 0x51a0, 100 bytes per entry | 49 (`g_i4CFG_File_Count`) |
| `g_akCFG_File_Custom` | same section, 0x64c4 | 25 (`g_i4CFG_File_Custom_Count`) |
| protect list | — | 0 (`g_i4CFG_File_Protect_Count`) |

`tools/nvram-extract-defaults.py` regenerates `the generated records table` from the
blob, including the 36 default-data blobs the `pDefualtVaule` pointers refer to
(applying the relocations, since the table lives in a relocated section).

The LIDs other code uses by name, all confirmed by the diff test:

| LID | entry | size × count | directory |
|---|---|---|---|
| 0 | `FILE_VER` | — (not a record file) | APRDCL |
| 1 | `BT_Addr` | 64 × 1 | APRDEB |
| 2 | `AUXADC` | 76 × 1 | APRDCL |
| 14 | `OMADM_USB` | 76 × 1 | APRDCL |
| 49 | first custom entry (`iCustomBeginLID`) | | |
| 53 | `WIFI` | 494 × 1 | APRDEB |
| 54 | `WIFI_CUSTOM` | 4 × 1 | APRDEB |
| 59 | `PRODUCT_INFO` | 1024 × 1 | special, see below |
| 73 | last common entry | | |
| 74 | `iNvRamFileMaxLID` — one past the last | | |

The camera entries are the large ones (90000 bytes × 3 and similar); their sizes
are in `records.c` and are compared against the blob by the diff test, so they
are not repeated here.

### Paths

`cFileName` is an absolute path under `/data/nvram/APCFG/`, and init links
`/data/nvram` to `/nvdata`:

* `bDataProcessingType` selects APRDCL (calibration, read-mostly) or APRDEB
  (dynamic).  `libnvram.so` builds `/data/nvram/APCFG/APRDCL/<name>` for the
  first and `/data/nvram/APCFG/APRDEB/<name>` for the second; the table's
  `cFileName` already carries the right one.
* Files are created on demand with mode 0660 (`open(..., O_RDWR|O_CREAT,
  0660)`), directory `0751`? — the mode of the directory creation is what the
  stock `open_file_with_dirs` does; the replacement copies it and the diff test
  compares the resulting tree with modes, so a mismatch shows up there.

### File format

A record file is exactly

```
i4RecSize * i4RecNum bytes of record data, followed by
0xAA, then one checksum byte
```

* The checksum covers the record data only, not the `0xAA` and not itself.
* Algorithm, from `libnvram.so` (`NVM_ComputeCheckNo`, byte loop, 8-bit):
  for index `i` from 0 to `len-1`: if `i` is even, `sum += data[i]`; if `i` is
  odd, `sum ^= data[i]`.  The result is the checksum byte.
* `NVM_CheckFile(path)` reads the whole file and requires both that the length
  is `i4RecSize*i4RecNum + 2` and that the last two bytes are `0xAA` and the
  computed checksum.  A file that fails is *not* repaired: `NVM_GetFileDesc`
  for writing refuses it (see spec/libnvram.md).
* `NVM_SetCheckNo(path, hasTrailer)` appends the two trailer bytes; the
  `hasTrailer` argument distinguishes "the file already ends with 0xAA, leave
  it" from "append".
* **`FILE_VER` has no trailer.**  It is `74`-byte records `{char name[70]; char
  ver[4]}` and nothing else.  See below.

### The version file `FILE_VER`

`/data/nvram/APCFG/APRDCL/FILE_VER`, 74-byte records:

* record 0: a leading record the stock code writes without initialising it
  (four bytes at offset 70 that change on every run — observed `d9 40 59 49`,
  `8c e2 58 fe`);
* record 1: name `NVRAM_VER_INFO`, version `"000"`;
* record `2 + lid`: `{basename of the file, cFileVer from the table}`;
* total 5624 bytes (`74 * (2 + 74)`).

That layout is what the stock library produces in the diff-test scenario, and
the replacement reproduces it byte for byte there (record 0 masked, since it is
uninitialised).  The stock daemon's *first-boot* path writes the same entries
one record earlier (record 0 = `NVRAM_VER_INFO`, 5550 bytes), so the leading
record is not stable across the blob's own code paths — see SPEC.md, open
items.

### Special LIDs

`libcustom_nvram.so` exports

```
const int g_new_nvram_lid_count = 1;
const int g_new_nvram_lid[] = { 59, 0, 0x100000 };   /* {lid, start, size} */
```

so LID 59 (`PRODUCT_INFO`, 1024 × 1) is not a file at all: `NVM_GetFileDesc`
returns a descriptor on the proinfo partition (`/dev/block/mmcblk0p1` on this
phone, see spec/libnvram.md), positioned at offset 0, and the caller reads a
1 KiB record from it.  The entry is logged as `%d is in new nvram partition!!!`.

### Counts and feature switches

All from `libcustom_nvram.so`:

```
const int g_i4CFG_File_Count = 49;
const int g_i4CFG_File_Custom_Count = 25;
const int g_i4CFG_File_Protect_Count = 0;
const int g_RecordCaller_Count = 2;      /* aRecordCallerList: Barcode, IMEI */
const int g_Check_File_Count = 0;
const int g_Performance_Count = 30;
const int g_BackupToBinRegion_Count = 12;
int nvram_check_exist_feature;           /* 0 */
int nvram_read_back_feature;             /* 0 */
int nvram_misc_log_feature;              /* 0 */
```

The identity records are the `aRecordCallerList` entries `{"Barcode", 1}` and
`{"IMEI", 2}`: they are *copied byte for byte* and nothing in this tree writes
them, per the rules for this work.

### Default data

36 of the 49+25 entries carry a default blob (`pDefualtVaule`); the rest are
`NULL` and are zero-filled on creation.  `NVM_ResetFileToDefault(lid)` writes
`i4RecSize * i4RecNum` bytes (the default repeated, or zero) and then the
trailer, and it refuses a LID whose file does not match the table.

Two entries have a *computed* default:

* LID 1 `BT_Addr`: `nvram_bt_default_value()` reads
  `persist.mtk.wcn.combo.chipid` (ten retries, 500 ms apart) and picks a 64-byte
  record per chip id.  The table and the ten records are in `records.c`;
  `0x6582` → `0xe821`-based record, for example.
* LID 2 `AUXADC`: eight 1000s, ten zeroes and a flag; the daemon overrides the
  flag with 10 before reading (see spec/nvram_daemon.md).

### Checksums of the *other* region

The raw `nvram` partition carries a backup area with its own header and a
checksum over the backup flags (`NVM_ComputeBackflagCheckSum`,
`NVM_CheckBackFlag`, `NVM_CheckMDBackFlag`).  The header layout is **unknown**:
nothing in this tree writes it, and reading it would need
`libfile_op.so:FileOp_BackupToBinRegion_All` (0x9245) or the kernel side.  What
would settle it: a dump of the first 4 KiB of the nvram partition from a phone,
or a full read of that function.

---

## lib/libcustom_nvram.so

Stock file: `/system/lib/libcustom_nvram.so`, 70 KiB, the board's half of the
NVRAM stack: the record table, its default data, the feature switches and the
two conversion functions.  **Replaced**, and the replacement is compared
against the blob by `tests/t_custom_nvram.c` (118 lines of transcript,
identical).

### What it exports

Codes, addresses from `.dynsym`:

| symbol | addr | meaning |
|---|---|---|
| `g_akCFG_File[49]` | `.data.rel.ro` 0x51a0 | the record table, 100 bytes per entry |
| `g_akCFG_File_Custom[25]` | 0x64c4 | the custom half |
| `g_i4CFG_File_Count` / `_Custom_Count` / `_Protect_Count` | — | 49 / 25 / 0 |
| `g_RecordCaller_Count` | — | 2 (`aRecordCallerList`: `{"Barcode",1}`, `{"IMEI",2}`) |
| `g_Check_File_Count`, `g_Performance_Count`, `g_BackupToBinRegion_Count` | — | 0 / 30 / 12 |
| `iFileVerInfoLID` … `iFilePRODUCT_INFOLID`, `iCustomBeginLID`, `iNvRamFileMaxLID` | — | 0, 1, 2, 14, 54, 53, 59, 49, 74 |
| `g_new_nvram_lid_count`, `g_new_nvram_lid[]` | — | 1, `{59, 0, 0x100000}` |
| `nvram_check_exist_feature`, `nvram_read_back_feature`, `nvram_misc_log_feature` | — | 0, 0, 0 |
| `aCheckExistList` | `.bss` 0x11bc4 | see below |
| `nvram_new_partition_name` | — | non-NULL, points at `""` |
| `nvram_emmc_support` (0x194f), `nvram_evdo_support` (0x194f), `nvram_new_partition_support` (0x194f) | | 4-byte functions returning 1 |
| `nvram_md5_support`, `nvram_ecci_c2k_support`, `nvram_multi_storage_support` (0x1b99) | | 4-byte functions returning 0 |
| `nvram_bt_default_value` | 0x1955 | 580 bytes, see below |
| `BT_ConvertFunc` | 0x1919 | 54 bytes |
| `SBP_ConvertFunc` | 0x1b9d | 152 bytes |

The table, its layout, the LIDs and the default data are in
spec/nvram_records.md — that is the part other blobs depend on, and
`tools/nvram-extract-defaults.py` regenerates all of it from the blob.

#### `aCheckExistList`

`.bss` at 0x11bc4, declared with size 0 in `.dynsym`, and the only importer in
the system tree is `lib/libfile_op.so`.  It is a per-LID flag array; the
replacement declares 74 bytes (one per LID, `iNvRamFileMaxLID`), because that
is the index range libfile_op's own `FileOp_CheckFileExist` walks.  The stock
libcustom_nvram never touches it, so its contents are only ever written by
libfile_op.  The exact extent is a **guess**; what would settle it: the size of
the `.bss` region between this symbol and the next one in a build with symbols.

### `nvram_bt_default_value`, 0x1955

Called by the daemon's Bluetooth thread (spec/nvram_daemon.md) with a pointer
to the 64-byte record to fill.  It

1. `property_get("persist.mtk.wcn.combo.chipid", …)`, retried 10 times with
   500 ms between attempts, logging `Get combo chip id retry %d`;
2. maps ten chip ids to 64-byte records: `0x321`→0x8c0c, `0x335`→0xed5c,
   `0x337`→0xdd54, `0x6580`→0x7a98, `0x6582`→0xe821, `0x6592`→0x7e80,
   `0x6628`→0xdcd0, `0x6630`→0x81a4, `0x6752`→0xdd14, `0x6755`→0xa598 (the
   values are the addresses of the records in the blob's `.data`; the records
   are copied into the replacement by `tools/nvram-extract-defaults.py`);
3. logs `Combo chip id %x` and returns non-zero when it filled the record, zero
   when the chip id is unknown.

Measured: with `persist.mtk.wcn.combo.chipid = 0x6582` the daemon logs
`Combo chip id 6582` and the 64-byte record written to `BT_Addr` is identical
between the blob and the replacement (`dfiles.stock.txt`).

### The conversion functions

`BT_ConvertFunc(oldid, newid, buf)`: when `oldid == 0 && newid == 1` it copies
30 bytes to the start of the buffer and zeroes the 34 that follow, otherwise it
returns the new id unchanged.  `SBP_ConvertFunc` copies two words and stamps
version bytes, returning the new id.  Both are called through
`TCFG_FILE.NVM_DataConvertFunc` by the data-version migration path in
libnvram.so, which this tree never runs (spec/libnvram.md).  They are
implemented and compared to the blob so that a migration, if it ever happens,
starts from the same behaviour.

### Unknown

* The extent of `aCheckExistList` (above).
* `nvram_bt_default_value`'s behaviour for a chip id that is not in its table
  on a phone: the blob returns 0 and the daemon then leaves the all-zero record
  alone.  Measured only with `0x6582` and with no property at all.

---

## lib/libnvram.so

Stock file: `/system/lib/libnvram.so`, 32-bit ARM, Thumb code, stripped except
for `.dynsym`.  All addresses below are function values from that symbol table;
the disassembly was read with `tools/sweep.py`.

This is the library every other blob in the stack goes through, so its return
conventions and the file format are the parts that must be right.  The format
and the record table are in spec/nvram_records.md; this spec is the API.

### Exported interface

```
F_ID  NVM_GetFileDesc(int lid, int *pRecSize, int *pRecNum, bool isRead); /* 0x9161 */
bool  NVM_CloseFileDesc(F_ID id);                                        /* 0x96e1 */
int   NVM_Init(void);                                                    /* 0x2ecd */
int   NVM_GetLIDByName(char *filename);                                  /* 0x3351 */
const TCFG_FILE *NVM_GetCfgFileTable(int lid);                           /* 0x3535 */
```

plus the version-file, checksum, device, journal and restore functions listed at
the end of this file.  `F_ID`, `F_INFO`, `NVRAM_PLATFORM_T` and `TCFG_FILE` are
in spec/nvram_records.md; the copies in `include/nvram.h` are the ones this
tree compiles against.

The library also exports its state as data: `g_NVRAM_PROINFO_DEVICE[128]`,
`g_LOG_DEVICE[128]`, `g_NVRAM_BACKUP_DEVICE[128]`, `g_MISC_DEVICE[128]`,
`g_NVRAM_NVDATA_DEVICE[128]`, `g_i4MaxNvRamLid`, `nvram_gpt_flag`,
`nvram_init_flag`, `NvRamBlockNum`, `BinRegionBlockTotalNum`, `gFileStartAddr`,
and the five mutexes `dirlock`, `gFileStartAddrlock`, `recoverlock`,
`backuplock`, `generateFileVerlock`.

### `NVM_Init`, 0x2ecd — device names

Measured by running the blob (see the diff test) and read in the disassembly:

1. `property_get("ro.hardware", hw, "")`, then
   `/data/nvram/fstab.%s` with `hw`.  On a phone with no `ro.hardware` this is
   `/data/nvram/fstab.` and init fails — that is exactly what the stock
   `nvram_daemon` hits on the build host.
2. Parse the fstab for the `emmc` / mount flags; the parsed result decides
   `nvram_gpt_flag`.
3. `emmc` branch (this phone):

   | global | value |
   |---|---|
   | `g_NVRAM_BACKUP_DEVICE` | `/dev/block/mmcblk0p2` |
   | `g_MISC_DEVICE` | `/dev/block/mmcblk0p6` |
   | `g_NVRAM_NVDATA_DEVICE` | `/dev/block/mmcblk0p18` |
   | `g_NVRAM_PROINFO_DEVICE` | `/dev/block/mmcblk0p1` |
   | `g_LOG_DEVICE` | same as the backup device |
   | `nvram_gpt_flag` | 1 |

   The non-emmc branch uses `/dev/nvram`, `/dev/misc`, `/dev/pro_info` and
   leaves `nvram_gpt_flag` 0.  The partition numbers are in the blob's rodata,
   not in the fstab.
4. `nvram_platform_callback(&platform)` from libnvram_platform.so; it sets
   `log_block = 2`, `resv_block = 2`, `DM_block = 1` and logs
   `nvram_layout_callback will run!!!`.
5. `g_i4MaxNvRamLid = 74`; returns 74.  A return of 0 means "not configured"
   and the daemon exits.

`nvram_init_flag` is set so a second call is a no-op.

### `NVM_GetFileDesc`, 0x9160

Returns `{-1, lid, isRead}` and does nothing else when

* `NVM_CheckWritePermission(isRead, lid)` fails (libnvram_sec.so; it reads
  `/sys/class/BOOT/BOOT/boot/boot_mode` and refuses *writes* when the byte is
  `'5'`, i.e. factory mode, for a LID on the protect list — that list is empty
  on this phone);
* the LID is **above** the table (a negative LID is *not* caught: the check is
  `lid >= count`, so `-1` reads `&g_akCFG_File[-1]` and the blob opens the
  empty string and reports whatever is in memory as the record geometry;
  measured, `run.repl.norm`);
* the entry's `cFileName` is `"Reserved"`;
* the LID is `iFileVerInfoLID` (0).  The version file is never handed out
  through this call — even the refusal still fills `*pRecSize`/`*pRecNum`, and
  the blob creates and generates the version file on the way (its
  `NVM_ResetFileToDefault(0)` is a call into `NVM_GenerateFileVer`).

Otherwise:

* `*pRecSize` and `*pRecNum` get the table values.
* The file is opened `O_RDONLY` when `isRead`, else `O_RDWR|O_CREAT`, creating
  `/data/nvram/APCFG/{APRDCL,APRDEB}` as needed (`open_file_with_dirs`,
  0x2284).  That helper calls `umask()` and then `chmod()` (0x22ac, 0x24b6), so
  a file it creates is 0660 whatever the umask is; the record that
  `NVM_ResetFileToDefault` writes by itself is 0640 under a umask of 022
  (measured).  The replacement reproduces both.
* A **missing** file is filled through `NVM_ResetFileToDefault(lid)` (0x6c14):
  the default data plus the `0xAA`+checksum trailer, written with
  `open(…, O_RDWR|O_CREAT|O_TRUNC)` and one `write` — which is neither atomic
  nor safe against a full disk (`tests/run_faults.sh` shows what that costs).
* An **existing** file goes through `NVM_CheckFileSize` (0x44d4),
  `NVM_CmpFileVerNo` (0x7248) and `NVM_ProtectDataFile` (0x6f48), and the last
  three decide by *writing over it*:

  | what is wrong | what the blob does | measured |
  |---|---|---|
  | version differs, `bDataProcessingType == 1` (73 of the 74 records) | `NVM_ResetFileToDefault(lid)`, i.e. the defaults replace the record | yes, `NVM_ResetFileToDefault : 1 ++` |
  | version differs, `bDataProcessingType != 1` (only BT_Addr, the record with `BT_ConvertFunc`) | `NVM_DataVerConvert(lid)`; if it reports failure, the defaults | yes |
  | size differs from `i4RecSize * i4RecNum` | logs `NVM_CheckFileSize:File size not match!!!` and resets to the defaults, then returns a handle | yes |
  | checksum wrong (`NVM_ProtectDataFile` → `NVM_CheckFile`) | logs `NVM_ProtectUserData:Check Failed!!!` → `Restore or Reset!` → `Restore Fail! Reset!!` and resets | yes |

  None of that is reproduced by this tree: see SPEC.md, "Data safety".  The
  replacement hands out the file it finds and never overwrites one that holds
  data.
* The special LIDs in `g_new_nvram_lid` (LID 59 only) get a descriptor on
  `g_NVRAM_PROINFO_DEVICE`, positioned with `lseek` at `start_address`; it logs
  `%d is in new nvram partition!!!`.

### `NVM_CloseFileDesc`, 0x96e1

For a read handle: closes, logs
`NVM_CloseFileDesc: Open by Readonly, no need to check when close`, returns
true.  For a write handle: `NVM_CheckFile`, `NVM_ComputeCheckNo`,
`NVM_SetCheckNo`, `NVM_ProtectDataFile`, logs
`NVM_CloseFileDesc ProtectDataFile Success!!`, then closes.  A checksum that
cannot be written is reported (false), the descriptor is closed either way.

### Version file

`NVM_GenerateFileVer` 0x35a8, `NVM_CheckVerFile` 0x38cc, `NVM_UpdateFileVerNo`
0x3930, `NVM_CmpFileVerNo` 0x7248, `NVM_ReadFileVerInfo` 0x7dfc.  One record per
file: `{ char cFileName[70]; char cFileVer[4]; }`, 74 bytes, the name being the
*base* name of the record file (`AUXADC`, not the full path).

Two shapes of the file exist, **both written by this library**:

| shape | bytes | record 0 | who writes it |
|---|---|---|---|
| header 1 | 5550 | `NVRAM_VER_INFO` + `"000"` | `NVM_GenerateFileVer` 0x35a8, and `NVM_ResetFileToDefault(0)`, which is a call into it.  This is what `nvram_daemon` leaves on the first boot (measured). |
| header 2 | 5624 | 70 zero bytes + 4 bytes that differ on every run | `NVM_UpdateFileVerNo` with a flag other than 0: it reads the whole file, then `open(path, O_RDWR|O_TRUNC)` (0x407c, flags 0x202) and one `write` of `old length + 74` (0x40b4 / 0x42c6).  The extra record is never initialised, hence the varying bytes. |

`NVM_CmpFileVerNo` reads the file like this (0x7249…0x751e):

1. read record 0 (70 bytes) and `strcmp` it with `NVRAM_VER_INFO`;
2. **equal** ("New version info file", message at 0xdbbb): the per-LID record
   is at `74 * (lid + 1)`; if the name there is not the one wanted, every
   record of the file is scanned and compared by name; the four version bytes
   at `+70` are then compared with the table's `cFileVer`;
3. **not equal** ("Old version info file", 0xdbd2): the file is treated as the
   older shape, an array of 74 four-byte version numbers, and the value at
   `4 * lid` is compared with the table.

So a header-2 file is *not* understood by the reader: it takes branch 3 and
compares bytes out of a name field with a version.  What that costs depends on
which LID is asked for first, which is measured in `matrix.txt`:
LID 0 (what `nvram_daemon` asks for first) regenerates the file and the rest of
the run is fine; any other LID is seen as a version mismatch and reset.

`NVM_CheckVerFile(In_NVM)` is `stat()` + `S_ISREG` (`st_mode` at offset 16 of
the stat buffer, measured on this ABI) and returns 1 without looking when the
argument is 0.  It does *not* parse the file.

`NVM_UpdateFileVerNo(lid, flag)`: flag 0 rewrites one record in place and logs
`This File LID is belong to common lid!` / `… custom lid` first; flags 1 and 2
take the whole-file path above.  What the flag values mean beyond that is
**unknown**: the function is 2764 bytes and only its tail was decoded.

### Checksums

`NVM_ComputeCheckNo` 0x43fc, `NVM_SetCheckNo` 0x459c, `NVM_CheckFile` 0x46d8,
`NVM_CheckFileSize` 0x44d4.  Algorithm and trailer in
spec/nvram_records.md.

### Restore and backup — deliberately refused here

`NVM_RestoreFromFiles_OneFile` 0x47dd, `NVM_CheckData_OneFile` 0x61c1,
`NVM_RestoreFromBinRegion_OneFile` 0x64a9, `NVM_DataVerConvert` 0x75c0,
`NVM_DataVerConvertAll` 0x7a68.  These are the only functions in the stack that
rewrite calibration data on their own initiative, and they need the layout of
the backup area in the raw nvram partition, which is not in any header in the
tree (see spec/nvram_records.md, "unknown").

The replacement implements them as checks and refusals: they validate the LID
against the table, log which function was called with which LID, and return
false without writing anything.  That changes nothing on a phone whose backup
area is empty — which is what a fresh flash looks like — and a refusal cannot
lose a record that exists.  (A refusal is still a departure from the blob: a
file that only the blob could restore stays missing here.  And the refusal
functions were not the data-loss path; that was `NVM_GetFileDesc`.)
`tests/run_diff.sh` does not compare these refusal paths as stock behaviour.

### Backup bookkeeping

`NVM_CheckBackFlag` 0x2689, `NVM_CheckMDBackFlag` 0x2785,
`NVM_ComputeBackflagCheckSum` 0x28ad, `NVM_GetBackupFileNum` 0x2975,
`NVM_AddBackupNum` 0x2e49, `NVM_AddBackupFileNum` 0x2e4d.

* `NVM_CheckBackFlag` / `NVM_CheckMDBackFlag` take a **descriptor**, not a path.
  The blob's own code (`0x269c-0x2780`) requires `fstat().st_size == 5`
  (`0x26d6`), then reads five single bytes with the xor/add alternation starting
  on xor, then reads a **sixth** byte and compares it with the sum.  A five byte
  file has no sixth byte, so the read fails and the answer is false; a larger
  file is rejected by the size test.  Measured with six shapes (5 and 6 bytes,
  right and wrong parity, empty, a bad descriptor): false every time
  (`misc.backup.stock.out`).  It is a check that cannot succeed
  on a regular file, and `lib/libfile_op.so` is the only caller.
* `NVM_GetBackupFileNum` (`0x2974`) computes `BinRegionBlockTotalNum` from the
  device geometry, reads the last block of the raw partition, checks a 4-byte
  header there and takes a 4-byte AP count and a 2-byte MD count from the block
  (`0x2d04-0x2d68`).  On a tree whose partition holds no such header it answers
  false and leaves both out parameters **untouched** (measured).  The exact
  offsets are **unknown**; this tree answers false rather than inventing zeroes.
* `NVM_AddBackupNum` is a 4-byte stub in the blob too (a tail call into
  `NVM_AddBackupFileNum`).

### Journal and sequence numbers

`NVM_HistoryLog` 0x8699, `NVM_MiscLog` 0x8ded, `NVM_GetSequenceNum` 0x8245,
`NVM_IncSequenceNum` 0x843d, `NVM_MiscGetSeqNum` 0x8995, `NVM_MiscIncSeqNum`
0x8bad.

They do **not** append to a file from the start.  Every one of them works the
geometry out from the device (`NVM_HistoryLog` 0x86c4-0x8762,
`NVM_GetSequenceNum` 0x8264-0x8352, `NVM_MiscGetSeqNum` 0x89f4-0x8ac2):

```
pages_per_block = device_info.erasesize / device_info.writesize
slots           = (log_block - 1) * pages_per_block
base            = device_info.size - log_block * device_info.erasesize
record offset   = base + writesize * (sequence % slots)        /* history      */
                = base + writesize * ((sequence + 1) % slots)  /* misc         */
super page      = device_info.size - erasesize                 /* history      */
                = device_info.size - misc_log_block * erasesize/* misc         */
```

With this phone's numbers (16 MiB nvram, 128 KiB erase block, 512 byte page,
`log_block` 2, `misc_log_block` 2) the history record for sequence 18 is at
`0xFC2400` and its super page at `0xFE0000`; the misc record for sequence 35 is
at `0xC0000 + 512*36` of the **misc** partition and its super page at `0xC0000`
of the same partition.  Measured, both libraries, in
`misc.logs.*.out`.

The two families use different devices and magics:

| | device | magic | record[4] |
|---|---|---|---|
| `NVM_HistoryLog`, `NVM_GetSequenceNum`, `NVM_IncSequenceNum` | `g_LOG_DEVICE` = the backup device (`mmcblk0p2`) | `0x5a5a7b7b` | 1 |
| `NVM_MiscLog`, `NVM_MiscGetSeqNum`, `NVM_MiscIncSeqNum` | `g_MISC_DEVICE` (`mmcblk0p6`) | `"NVRM"` (`0x4d52564e` stored) | 1 |

The super page carries the magic at +0, zero at +4, the sequence at +8 and the
time at +0xc; `NVM_IncSequenceNum` stores the argument **+1** (`0x8538-0x8548`),
which is why a getter answers 18 after `Inc(0x11)`.

The record: magic, flag, sequence, time, function name at `0x10`, line at
`0x40`, length at `0x44`, and `snprintf("%s:%s", ctime(&t), log)` at `0x48`
(`0x8808-0x8854`).  A `level` of 0 answers true without writing (`0x86b0`).

### Device helpers

`NVM_GetDeviceInfo` 0x2559 and `NVM_EraseDeviceBlock` 0x260d wrap
`ioctl(MEMGETINFO)` and `ioctl(MEMERASE)`:

```
MEMGETINFO = 0x80204d01      /* drivers/misc/mediatek/dum-char/v2/dumchar.c */
MEMERASE   = 0x40084d02
```

`CONFIG_MTK_DUM_CHAR` is not set in the CT07 defconfigs, so on this phone the
character devices do not exist and the `lseek`/GPT branch is the one that runs;
the ioctl path is kept for kernels that do have dumchar.
`struct mtd_info_user` and `struct erase_info_user` come from
`include/uapi/mtd/mtd-abi.h` in the 3.18 tree.

### Boot and permission helpers

`Check_FileVerinFirstBoot` 0x9819, `Check_UpdateStatus` 0x9a04,
`Change_DataNvramPermission` 0x98c8, `NVM_ProtectDataFile` 0x6f48,
`NVM_InSpecialLidList` 0x90f1.

`Check_UpdateStatus` repairs the ownership of `/data/nvram` after an update; the
stock code runs `chown -R root:system /data/nvram`,
`chown root:net_bt_stack /data/nvram/APCFG/APRDEB/BT_Addr` and
`chmod 0771 /data/nvram/APCFG` (and the `/nvdata` twin) when the ids it stats do
not match 1000 / 0xbc0.  The fields are `st_uid` at 0x18 and `st_gid` at 0x1c
of bionic's LP32 `struct stat` (measured with the ARM compiler in this tree:
`st_mode` 0x10, `st_nlink` 0x14, `st_uid` 0x18, `st_gid` 0x1c, `st_size` 0x30),
so the comparison is about owner and group ids: 1000 is `AID_SYSTEM`
(`system/core/libcutils/include/private/android_filesystem_config.h:55`);
0xbc0 is 3008, which the Android 11 header does not name — the group it stands
for on the stock 6.0 image is **unknown** (settle with `ls -ln
/nvdata/APCFG/APRDEB/BT_Addr` on a phone).  The replacement runs the same
command strings through `Change_DataNvramPermission`, logs the output and
reports success unless popen/pclose fails, matching the stock return values.

### Things this spec does not claim

* Nothing here was run on the phone.
* `NVM_DataVerConvert`'s migration table (47 four-byte slots,
  `aNvRamConvertFuncTable` in libcustom_nvram.so) is copied faithfully but never
  exercised: it runs only when a stored version is older than the table's.
* The `emmc` fstab parsing was read, not measured: the diff test feeds it the
  phone's own fstab fixture and compares the resulting device names, which is
  the part that matters.

---

## lib/libnvram_platform.so

Stock file: `/system/lib/libnvram_platform.so`.  One exported function:

```
int nvram_platform_callback(NVRAM_PLATFORM_T *platform);   /* 0x71d, 40 bytes */
```

40 bytes is short enough to read completely.  Measured by the diff test
(`tests/t_nvram.c` calls `NVM_Init`, which calls this) and read in the
disassembly:

* `platform->log_block  = 2`
* `platform->resv_block = 2`
* `platform->DM_block   = 1`
* `layout_version` and `header_offset` are left as the caller passed them (the
  caller zeroes the struct first).
* logs `nvram_layout_callback will run!!!` through `__android_log_print` with
  tag `NVRAM`.
* returns 1.

Those three numbers are the block numbers the backup area uses in the raw
`nvram` partition; they are the same on every MT6737/MT6735 stock image seen in
this tree, but nothing in the kernel headers confirms them, so they are copied,
not derived.  Replacement: `src/libnvram_platform/nvram_platform.c`, identical
behaviour, compared against the blob by the diff test.  A phone can override
the three numbers with the `log_block`, `resv_block` and `dm_block` keys in
`nvram.conf` (`CONFIG.md`); the defaults are in
`platform/mt6735-k3.18/nvram_platform.h`.

---

## lib/libnvram_sec.so

Stock file: `/system/lib/libnvram_sec.so`.  Four exported functions:

```
int NVM_CheckWritePermission(int isRead, int file_lid);  /* 0xbb5, 284 bytes */
int NVM_Enc_Dnc_File(int file_lid, int encOrDnc);        /* 0xcd1, 976 bytes */
int sec_nvram_enc(int file_lid, char *buf, int len);     /* 0xbb1, 4 bytes  */
int sec_nvram_dec(int file_lid, char *buf, int len);     /* 0xbb1, 4 bytes  */
```

* `NVM_CheckWritePermission` reads
  `/sys/class/BOOT/BOOT/boot/boot_mode`, which is `'5'` in the factory
  (meta) mode.  Anything other than `'5'`, or a read, is allowed.  In mode 5 a
  *write* to a LID on the protect list is refused; `g_i4CFG_File_Protect_Count`
  is 0 in libcustom_nvram.so, so the list is empty and the call always returns
  1 on this phone.  A failed open of `boot_mode` is also allowed (measured: the
  build host has no `/sys/class/BOOT` and writes still go through).
* `NVM_Enc_Dnc_File` logs `no need to enc/dnc` and returns 1: the encrypted
  container is not used on this phone, whatever `encOrDnc` is.
* `sec_nvram_enc` and `sec_nvram_dec` are 4-byte functions (`movs r0,#0;
  bx lr` in Thumb) — they return 0 and touch nothing.  They are the weak
  hooks libnvram calls when encryption is compiled in.

Replacement: `src/libnvram_sec/nvram_sec.c`.  `NVM_CheckWritePermission` is
exercised by the diff test through every `NVM_GetFileDesc`, and the daemon run
covers it again with `boot_mode` present.

Unknown: whether boot mode `'5'` is the only value that matters.  The blob
compares one byte with `'5'`; a second value (for example `'4'`, charger mode)
would be invisible to this reading.  What would settle it: the `boot_mode`
values the CT07 kernel writes, in `drivers/misc/mediatek/boot/`.

---

## lib/libnvram_daemon_callback.so

Stock file: `/system/lib/libnvram_daemon_callback.so`.  Two exported
functions, 28 bytes each:

```
int init_callback(void);   /* 0x7b5 */
int my_callback(void);     /* 0x799 */
```

* `init_callback` stores `my_callback` in the global function pointer
  `callback_for_nvram_daemon`, which libnvram.so exports as data; the stock
  `nvram_daemon` calls it at 0x1254 and then calls through the pointer, logging
  the result (`Callback return %d`).
* `my_callback` returns 0.  Measured: the daemon run in `tests/run_diff.sh`
  logs `Callback return 0` with both the stock and the replacement library.

This library is the vendor hook where a board could run its own code at daemon
start-up.  On the CT07 it does nothing, which makes it a candidate for
deletion rather than replacement — but other blobs may depend on the symbol
being present, so the replacement keeps the two functions with the same effect
(`src/libnvram_daemon_callback/nvram_daemon_callback.c`).

---

## bin/nvram_daemon

Stock file: `/system/bin/nvram_daemon`, 32-bit ARM, ET_DYN, 21 KiB, stripped
apart from `.dynsym`.  Everything below cites an address in that file.  Where a
statement comes from running it, it says so.

Disassembly was produced with `tools/sweep.py`, which takes the function starts
from `.ARM.exidx` and picks ARM or Thumb per function: the binary mixes both
(the C runtime is ARM, the rest is Thumb), so `objdump` alone decodes half of it
wrong.

### Interface

An executable, `e_entry` 0x1594 (ARM `_start` handing `main` at 0x1160 to
`__libc_init`).  No exported symbols other than the constants it publishes to
nobody: none.  `stADCDefualt` at 0x6054 is `GLOBAL` in `.dynsym` (76 bytes) but
nothing in the system tree imports it.

Needed libraries, in `.dynamic` order: `libc.so`, `libcutils.so`,
`libnvram.so`, `libcustom_nvram.so`, `libfile_op.so`,
`libnvram_daemon_callback.so`, `libhwm.so`, `libc++.so`, `libdl.so`, `libm.so`.

Imported from the NVRAM stack: `NVM_Init`, `NVM_GetFileDesc`,
`NVM_CloseFileDesc`, `nvram_emmc_support`, `nvram_new_partition_support`,
`nvram_bt_default_value`, `Check_UpdateStatus`, `Check_FileVerinFirstBoot`,
`FileOp_RecoveryData`, `init_callback`, `callback_for_nvram_daemon`,
`iFileAuxADCLID`, `iFileWIFILID`, `iFileCustomWIFILID`, `iFilePRODUCT_INFOLID`
(all via `.rel.plt`, verified by tools/sweep.py `functions`).

From libhwm: `gsensor_{open,close,read_nvram,set_cali}`,
`gyroscope_{open,close,read_nvram,set_cali}`,
`alsps_{open,close,read_nvram,set_cali,set_threshold}`.

### It is a one-shot, not a service

`main` ends at 0x1462 with `sleep(10)`, `sync()`, then `exit(0)` at 0x14a2.
There is no loop and no binder.  The name "daemon" is historical; init runs it
once per boot.  (Read in the disassembly; also visible in the strace below,
where the process ends after the sleep.)

### Start-up order, `main` at 0x1160

| addr | what |
|---|---|
| 0x11a4 | `strcpy(cmd, "cp fstab* -f /data/nvram/")`, `system(cmd)` |
| 0x11c0 | `strcpy(cmd, "chmod 644 /data/nvram/fstab*")`, `system(cmd)` |
| 0x11d2 | `ret = NVM_Init()` |
| 0x11de | log `Total nvram Lid number is %d` |
| 0x11ea | `umask(0)` |
| 0x11fc | if `ret == 0`: log `Total nvram Lid number is 0`, `exit(1)` |
| 0x1206 | if `nvram_emmc_support() && !Check_UpdateStatus()`: log `fail to check upgrade status in first boot` |
| 0x1218 | if `!FileOp_RecoveryData()`: log `Bin Region Restore to NvRam Fail` |
| 0x122c | if `!Check_FileVerinFirstBoot()`: log `Check FILE_VER in first boot, and fail to generate FILE_VER` |
| 0x1240 | if `nvram_new_partition_support()`: log `Begin excute customer callback!!!` |
| 0x1254 | `init_callback();` then `r = callback_for_nvram_daemon ? callback_for_nvram_daemon() : -1` and log `Callback return %d` |
| 0x1284 | `property_get("service.nvram_init", buf, "")` and `property_get("ro.crypto.state", …)` |
| 0x1462 | log `NVRAM daemon sleep !`, `sleep(10)`, `sync()`, log `NVRAM daemon exits !`, `return 0` |

The three-way branch after 0x1284 (all from the disassembly):

* `ro.crypto.state` empty → log `ro.crypto.state property get fail`; if
  `service.nvram_init` is empty, set it to `Pre_Ready` and start **only** the
  PRODUCT_INFO thread (0x172c); otherwise log
  `property error, nvram_init property cc=%s`.
* `ro.crypto.state == "unencrypted"` → log `enter unencrypted state`; if
  `service.nvram_init` is empty, set it to `Ready` and start all seven threads
  (0x16cc); otherwise log `nvram_init property cc=%s`.
* otherwise → log `enter encrypted state`, read `vold.decrypt`, log
  `state: %s`, then: `trigger_restart_framework` → set `Ready`, start all
  threads; `trigger_restart_min_framework` → set `Pre_Ready`, start only the
  PRODUCT_INFO thread; anything else → set `Ready`, start all threads.

Errors from `property_set` are logged with `strerror(errno)` (`Set property
failed, %s`, `Set Ready property failed, %s`, `Set Pre_Ready property failed,
%s`) and do not stop the daemon.

### The thread table

`.data` 0x6000, seven 12-byte entries `{const char *name; pthread_t tid;
void *(*fn)(void *);}`; names are rodata 0x3c04..0x3c30:

| index | name | entry point | what it does |
|---|---|---|---|
| 0 | Battery | 0x17bd | AUXADC calibration |
| 1 | Bluetooth | 0x1a05 | BT radio record |
| 2 | WIFI | 0x187d | 5 GHz property, Wi-Fi LIDs |
| 3 | HWMON_ACC | 0x1c9d | accelerometer calibration |
| 4 | HWMON_GYRO | 0x1d61 | gyroscope calibration |
| 5 | HWMON_PS | 0x1e25 | light/proximity calibration |
| 6 | PROUDCT_INFO | 0x1c21 | product info record |

`init_all_threads` (0x16cc) creates them in table order with a NULL argument
and joins them in reverse order; a creation or join failure returns 0 and the
caller only logs `init all threads fail`.  `init_productinfo_thread` (0x172c)
walks the same table by name, starts and joins the `PROUDCT_INFO` entry only,
and logs `PROUDCT_INFO thread is not in init list` if the name is gone.

### Battery thread, 0x17bc — AUXADC

1. `memcpy(rec, template, 76)` from rodata 0x47ac, then `rec[72..76] = 10`.
   Template: `1000 × 8, 0 × 10, 5` (as 19 little-endian ints) — the same values
   as `stADCDefualt` in `.data` 0x6054.  Record = nine slopes, nine offsets,
   one flag (76 bytes = `AP_CFG_RDCL_FILE_AUXADC_LID`'s `i4RecSize`).
2. log `NVRAM AP_CFG_RDCL_FILE_AUXADC_LID:%d`.
3. `NVM_GetFileDesc(iFileAuxADCLID, &rec_size, &rec_num, false)`,
   `read(fd, rec, rec_size * rec_num)`, `NVM_CloseFileDesc`.
4. `open("/dev/mtk-adc-cali", O_RDWR)`; if that fails the thread returns.
5. `ioctl(fd, 0x40046b01, rec)`, `ioctl(fd, 0x40046b02, rec + 36)`,
   `ioctl(fd, 0x40046b03, &flag)` where `flag` is the record's last int; then
   `close`, `pthread_exit(NULL)`.

The three ioctls are `SET_ADC_CALI_Slop`, `SET_ADC_CALI_Offset` and
`SET_ADC_CALI_Cal` from `drivers/misc/mediatek/auxadc/mt_auxadc.c:147-149`.
The driver copies 36, 36 and 4 bytes from the user pointer
(`mt_auxadc.c:557-594`), which is why the daemon passes the record, then
`record + 36`.  The driver maps a slope of 0 or 1 to 1000 (`mt_auxadc.c:562`).
The daemon ignores all three return values.

### Bluetooth thread, 0x1a04

1. `NVM_GetFileDesc(1, &rec_size, &rec_num, false)`; log
   `FD %d rec_size %d rec_num %d`.
2. `rec_num != 1` → log `Unexpected record num %d`, close, exit thread.
   `rec_size != 64` → log `Unexpected record size %d ap_nvram_btradio_struct %d`,
   close, exit thread.
3. `read(fd, rec, 64)`; on failure log `Read NVRAM fails %d` (errno), close,
   exit thread.
4. log the 30 fields of the record (BDAddr 6, Voice 2, Codec 4, Radio 6, Sleep
   7, BtFTR 2, TxPWOffset 3, CoexAdjust 6 — the byte order of the format
   arguments is the byte order in the record; the last 28 bytes of the 64 are
   not printed).
5. If the record is all zeros (`memcmp` against a zeroed 64-byte buffer) and
   `nvram_bt_default_value(rec)` returns non-zero: `lseek(fd, 0, SEEK_SET)` and
   `write(fd, rec, rec_size * rec_num)`.  **The stock daemon does not recompute
   the file checksum afterwards**, so the trailer disagrees with the record
   until the file is rewritten.  Kept identical in the replacement; see
   SPEC.md.
6. `NVM_CloseFileDesc`, `pthread_exit(NULL)`.

LID 1 is hard-coded here (`movs r1, #1`), not read through
`iFileBTAddrLID`.

### WIFI thread, 0x187c

1. log `[NVRAM Daemon]wifi lid %d ++` with `iFileWIFILID`.
2. `NVM_GetFileDesc(iFileWIFILID, &rec_size, &rec_num, true)`; if the descriptor
   is not -1: `lseek(fd, 197, SEEK_SET); read(fd, &support, 1);
   lseek(fd, 262, SEEK_SET); read(fd, &enable, 1)`.  197 and 262 are byte
   offsets in the 494-byte WIFI record.
3. `b_5g = support && enable`; `property_set("ro.wlan.mtk.wifi.5g", b_5g ? "1" :
   "0")` (rodata 0x3ca4 = `"1"`, 0x3ca6 = `"0"`), then `property_get` of the
   same key and `b_5g = (strcmp(value, "1") == 0)`; log
   `[wifi] wifi FD %d rec_size %d rec_num %d, ucSupport5GBand %d
   ucEnable5GBand %d, b_5Gsupport=%d`; close.
4. Same for `iFileCustomWIFILID`: `NVM_GetFileDesc`, log
   `[wifi] wifi custom FD %d rec_size %d rec_num %d`, close.  No read.

### Product info thread, 0x1c20

`NVM_GetFileDesc(iFilePRODUCT_INFOLID, …, true)`, log
`[NVRAM Daemon]product info lid %d ++` and
`[NVRAM Daemon] product info FID %d rec_size %d rec_num %d`, close, and log
`[NVRAM Daemon] close product info error` when `NVM_CloseFileDesc` reports
failure.  The record itself is never read: the thread exists so that a first
boot creates the file (LID 59 is a special LID served from the proinfo
partition, see spec/nvram_records.md).

### Sensor threads, 0x1c9c / 0x1d60 / 0x1e24

Accelerometer and gyroscope share one shape:

```
int handle = -1;
<type>_open(&handle);              /* return value ignored */
if (handle < 0) { log("null <type> file handle pointer: %p!", handle);
                  log("stop due to err"); }
else {
    <type>_read_nvram(rec);        /* rec is a zeroed stack buffer */
    if (ret != 0) log("read nvram fail: %d(%s)", errno, strerror(errno));
    else if ((ret = <type>_set_cali(handle, rec)) != 0)
        log("set calibration fail: %d(%s)", errno, strerror(errno));
    else log("write calibration done");
}
if (handle > 0) <type>_close(handle);
pthread_exit(NULL);
```

The light/proximity thread is the same plus `alsps_set_threshold(handle, rec)`
after `alsps_set_cali`, and it logs `null alsps file handle pointer: %p!`.

That message is a defect the blob carries and this tree reproduces: the
daemon's prototype is `int alsps_open(int *handle)` (hence `%p`), while the
library's `alsps_open` takes no argument and *returns* the fd (libhwm.so:0x448c,
return -1 at 0x44d0 - spec/libhwm.md).  The handle the daemon tests is
therefore never set and the light/proximity calibration is skipped on every
boot, in the blob and here.  `tests/run_diff.sh` shows the same line on both
sides (`null alsps file handle pointer` in dlog.stock.txt).

The buffer size for `*_read_nvram` is not visible in the daemon (the callee
fills it); libhwm decides.  It is **12 bytes** for all three sensors - the
records `HWMON_ACC` (LID 12), `HWMON_GYRO` (13) and `HWMON_PS` (18) are 12 bytes
each, and libhwm's own buffer is 12 (`__read_chk` bound 0xc at 0x274e in
libhwm.so) - so the replacement uses 12.  See spec/libhwm.md.

### Files, sockets, properties, threads

* Files it opens itself: `/dev/mtk-adc-cali` (read/write), and through
  `system(3)` the `/system/bin/sh` it starts for `cp`/`chmod`.
* Files it touches through the NVRAM stack: whatever `NVM_GetFileDesc` opens,
  plus `/data/nvram/RestoreFlag` and the fstab copy under `/data/nvram/`.
* No sockets of its own; `__android_log_print` uses logd's socket.
* Properties read: `service.nvram_init`, `ro.crypto.state`, `vold.decrypt`,
  `ro.wlan.mtk.wifi.5g` (and `persist.mtk.wcn.combo.chipid` indirectly through
  `nvram_bt_default_value`).  Properties written: `service.nvram_init`,
  `ro.wlan.mtk.wifi.5g`.
* Threads: seven, as above, all joined before the sleep.

### What was checked against the running blob

The stock binary cannot be run against a redirected tree on the build host: it
opens absolute paths and bionic ignores `LD_PRELOAD`, and the container has no
user namespaces to bind-mount a fake root.  What was run is
`run32 -strace /system/bin/nvram_daemon` with no redirection, which confirms
the order of the first steps (exec, the two `system()` calls, `NVM_Init`, the
fstab open with the empty `ro.hardware`, exit) but stops at the first missing
directory.  Everything else in this spec comes from the disassembly, plus the
differential run described in SPEC.md, where **our** daemon is the driver and
the stock libraries are compared against ours.

### Unknown

* The intermediate `stat` in `Check_FileVerinFirstBoot` (libnvram.so:0x9850)
  builds a path from two globals and compares a size with `74 * (max_lid + 1)`.
  Which buffer and what it does when the sizes match is not decoded; it would
  be settled by reading the relocations at 0x11e48 and 0x11e58 in libnvram.so.
* Which of the three 12-byte values libhwm's calibration maths treats as what
  (axis, reference, threshold) - the sizes are known, the meaning is not.
* Whether `callback_for_nvram_daemon()` is ever non-NULL on this phone depends
  on libnvram_daemon_callback, whose `my_callback` returns a constant here.

---

## lib/libfile_op.so

Stock file: `/system/lib/libfile_op.so`, 71 KiB, the largest piece of the
stack and **not replaced** by this tree.  This spec records what is known and
why it was left alone.  The layout of the backup area in the raw nvram
partition is decoded; it has never been compared with a real
partition, because that needs a phone.

Evidence below is from the blob, read only.  Addresses are `.text`/`.data`
virtual addresses of `libfile_op.so`; every function here is Thumb (the
`.dynsym` values have the low bit set, e.g. `FileOp_BackupToBinRegion_All` =
0x9245, code at 0x9244).  `N` = `NvRamBlockNum`, `BS` = `iBlockSize`.

### Exported interface

```
bool FileOp_BackupAll_NvRam(void);                 /* 0x7708 */
bool FileOp_RestoreAll_NvRam(void);                /* 0x7750 */
bool FileOp_BackupToBinRegion_All(void);           /* 0x9244 */
bool FileOp_BackupToBinRegion_All_Ex(void);        /* 0x9f58 */
bool FileOp_RestoreFromBinRegion(bool cleanBoot);  /* 0x6f74 */
bool FileOp_RestoreFromBinRegion_ToFile(void);     /* 0x8918 */
bool FileOp_RestoreFromBinRegionForDM(void);       /* 0x80ac */
bool FileOp_BackupToBinRegionForDM(void);          /* 0x77ac */
bool FileOp_BackupDataToFiles(void);               /* 0x5078 */
bool FileOp_RestoreFromFiles(void);                /* 0x3814 */
bool FileOp_RestoreData_All(void);                 /* 0x6de0 */
bool FileOp_BackupData_Special(void);              /* 0x6bf8 */
bool FileOp_CmpBackupFileNum(void);                /* 0x2f64 */
bool FileOp_CheckBackUpResult(bool checkCleanBoot);/* 0x907c */
bool FileOp_CheckFileExist(void);                  /* 0x3584 */
bool FileOp_GetCleanBootFlag(void);                /* 0x2b70 */
bool FileOp_SetCleanBootFlag(bool flag);           /* 0x22e8 */
bool FileOp_RecoveryData(void);                    /* 0x8784 */
bool Fileop_SetBackupFileNum(int num);             /* 0x2630 */
int  FileOp_GetBadBlockBitMap(void);               /* 0x1f58 */
int  FileOp_CreateBinRegionBadBlockBitMap(void);   /* 0x3318 */
void change_md_nvram_attr(void);                   /* 0x3810, 2 bytes */
```

Data: `NvRamBlockNum` (0x12040), `BinRegionBlockTotalNum` (0x12038),
`gFileStartAddr` (0x12048), `gFileExistMark[40]` (0x12010),
`strDMFileFolderPath` (0x12008), an unnamed bad-block map pointer (0x1204c),
the checksum triple (0x12050/54/58), the DM marker `0x12121212` (`0x12004`) and
the two mutexes `dirlock`, `gFileStartAddrlock`.

It imports `aCheckExistList` from libcustom_nvram.so (a `.bss` array the stock
libcustom_nvram only defines — the replacement declares it as 74 bytes, one per
LID, because that is how this library indexes it) and reads these constants:

| symbol | defined in | value |
|---|---|---|
| `aBackupToBinRegion` | libcustom_nvram `.data 0xd004` | 12 entries × 132 = `{char name[128]; int lid;}`, the files that are backed up: FILE_VER 0, BT_Addr 1, AUXADC 2, FACTORY 10, HWMON_ACC 12, HWMON_GYRO 13, HWMON_PS 18, SDIO 21, MD_SBP 25, GPS 50, WIFI 53, WIFI_CUSTOM 54 |
| `g_Backup_File_Count` | libcustom_nvram `.rodata 0x3528` | 12 |
| `g_Check_File_Count` | libcustom_nvram `.rodata 0x3520` | 0 — so `FileOp_CheckFileExist` is a no-op on this build |
| `nvram_platform_log_block` | libnvram | 2 (`nvram_platform_callback` 0x71c stores 2 at +0) |
| `nvram_platform_resv_block` | libnvram | 2 (2 at +4) |
| `nvram_platform_DM_block` | libnvram | 1 (1 at +8) |
| `nvram_platform_layout_version` | libnvram | 0 (`.bss`, no store found in any library in the tree) |
| `nvram_check_exist_block_offset` | libcustom_nvram | 1 |

### Geometry

The same five lines appear at the head of `FileOp_RestoreFromBinRegion`
(0x6fe0), `FileOp_RestoreFromBinRegion_ToFile` (0x89b0),
`FileOp_GetBadBlockBitMap` (0x1faa), `FileOp_CreateBinRegionBadBlockBitMap`
(0x33a8) and `FileOp_BackupToBinRegionForDM` (0x7c1f):

```
T = device_info.size / device_info.erasesize              /* 0x89c6, 0x1fbc */
if (layout_version == 0)                                   /* 0x89c0, 0x1fb4 */
    BinRegionBlockTotalNum = T - log_block - resv_block    /* 0x89d4..0x89e0 */
else
    BinRegionBlockTotalNum = T                             /* 0x89e4..0x89f2 */
NvRamBlockNum = BinRegionBlockTotalNum - DM_block          /* 0x8a12..0x8a2a */
byte offset of block k = k * erasesize                     /* 0x96de, 0x98a6 */
```

With the values on this phone (16 MiB nvram, 128 KiB erase blocks, 2 + 2 + 1):
T = 128, `BinRegionBlockTotalNum` = 124, `NvRamBlockNum` = 123 - which is what
the daemon's own log says (`BinRegion BlockTotalNum 124 , NvRamBlockNum=123`).
Round 3 wrote 8/8/2 here and then derived 112/110 from them; those numbers were
wrong.

### Where the backup lives

Three blocks are chosen out of the `N` blocks of the bin region, by scanning
the bad block map from the bottom and the top (0x964a…0x9684, 0x96a8, 0x9ae4):

```
mapBlock    = lowest usable block                       /* 0x964a..0x9684 */
dataBlocks  = the next usable blocks, ascending,
              no gaps: one image, striped                /* 0x9ae4..0x9b10 */
backupBlock = highest usable block above mapBlock        /* 0x97a0..0x97dc */
```

#### mapBlock: the file table (12-byte header, then the `AllMap` image)

| offset | size | field | evidence |
|---|---|---|---|
| +0x00 | 4 | `iMapFileSize` | written first at 0x9600, read back 0x9760 |
| +0x04 | 4 | `iDatFileSize` | 0x95fc, 0x9608 |
| +0x08 | 4 | `iCleanBootFlag`: `0xFFFFFFFF` (armed) or `0x12345678` | memset 0xff at 0x925c; 0x2486..0x2494 |
| +0x0C | `iMapFileSize` | the `AllMap` image | 0x960e |
| +0x0C + `iMapFileSize` | 4 | `iAPBackupFileNum`, or `0xFFFFFFFF` | 0x2948 / 0x2956 |
| +0x10 + `iMapFileSize` | 2 | `iMDBackupFileNum`, or `0xFFFF` | 0x295a |

Written with `lseek(BS * mapBlock)` and one `write` of `align_up(iMapFileSize +
12, device_info.writesize)` (0x96da…0x96f6); the map must fit in one block
(0xf7fb, 0x94e8).

The `AllMap` image starts with three 32-bit words (`FileOp_GetCheckSum`,
0x1ae0…0x1b4e, into the globals 0x12050/54/58; word 0 is the saved checksum,
0x9170), then a platform header of 0x20/0x24/0x28 bytes at +0x0C
(0x67b4…0x68a0; `nvram_platform_header_offset` selects its size — **not
decoded**), then one 140-byte record per backed-up file:

```
+0x00  u32 iType          constant 7 (0x57bc), never read in this library
+0x04  u32 iStartAddr     the value of gFileStartAddr when the record was written (0x57e0)
+0x08  u32 iSize          (logged per file, message at 0xe42e)
+0x0C  char szName[128]   the full path
```

`gFileStartAddr` is zeroed when the map is built (0x68f6…0x690a) and increased
by `iSize` after every record (0x581a…0x5826) under `gFileStartAddrlock`: the
records of the data image follow each other in one concatenated image, in table
order, with no per-file header of their own.

#### backupBlock: the bad block bitmap and a copy of the map

Verified instruction by instruction in `FileOp_BackupToBinRegion_All`:

```
buf[0 .. N)        copy 1 of the bad block map     memcpy 0x986c
buf[N .. 2N)       copy 2                          memcpy 0x9876
buf[2N .. 3N)      copy 3                          memcpy 0x9884
buf[3N]            u32 0xAABBCCDD (magic)          str at 0x9894, literal 0x9548
buf[3N + 4 ..)     the AllMap image again          memcpy 0x989c
rest of the block  0xFF                            memset 0x984c
```

written with `lseek(BS * backupBlock)` and one `write` of `BS` (0x98a6…0x98b8),
then copies 1 and 2 are read back and compared (0x98d0…0x9a32).
`FileOp_BackupToBinRegion_All_Ex` (0x9f58) writes the same thing.

The bad block map is **one byte per block**, not bits: `0` usable, `1` bad,
`N` bytes, allocated at 0x3406 and kept at 0x1204c.  A block is marked bad when
`NVM_EraseDeviceBlock` (libnvram 0x260c, `ioctl(MEMERASE)`) fails, and only
when the platform is not eMMC (0x348e…0x34c6).  The reader accepts the map when
copy 1 equals copy 2 (0x210e) and copy 1 equals copy 3 (0x21b0), then installs
copy 1; the log line is `Find bad block bit map!` (0xcac9).  There is no
checksum on the bitmap itself.

### Bookkeeping in the map block

`Fileop_SetBackupFileNum` (0x2630) reads the count of modified AP files from the
first `u32` of `/data/nvram/BackupFlag` (0x26ae…0x2714) and the MD count from
the first `u16` of `/data/nvram/md/NVRAM/IMPORTNT/MP0D_000` (0x2734…0x27c8),
then stores them at `+0x0C+iMapFileSize` and `+0x10+iMapFileSize` of the map
block; `0xFFFFFFFF` / `0xFFFF` clear them, and `FileOp_CmpBackupFileNum`
(0x31d6…0x3214) compares what it reads back.

`gFileExistMark[40]` is a 40-byte record at partition offset `iPartitionSize -
BS * (log_block + nvram_check_exist_block_offset)` (i.e. base + `(T-9)*BS`):
`u32 0x54535845` ("EXST") at +0, then a LID bitmap (`idx = lid / 32 + 1`,
`bit = lid % 32`), written as the first 0x28 bytes (0x35d6…0x3754).  It is
gated by `g_Check_File_Count`, which is 0 on this build, so the write never
happens.

### `FileOp_RecoveryData`, 0x8784 — the one live call on the boot path

Reachable surface (whole-tree scan this round): exactly three files in the
system tree `NEED` libfile_op.so — `bin/nvram_daemon`, `lib/libhwm.so` and
`bin/ppl_agent` — and nothing dlopens it (no other `libfile_op` string
anywhere in the tree).  Each imports exactly one function:

| consumer | imports | reachable in this tree? |
|---|---|---|
| `bin/nvram_daemon` | `FileOp_RecoveryData` | **yes** — called at every boot (stock 0x1218; open source `src/nvram_daemon/nvram_daemon.c:440`) |
| `lib/libhwm.so` | `FileOp_BackupToBinRegion_All` | no — called only from the `*_write_nvram` entry points, and no file in the tree imports any `*_write_nvram` |
| `bin/ppl_agent` | `FileOp_BackupToBinRegionForDM` | no — shipped in the image (A11 `proprietary-files.txt`) but no rc service and no sepolicy entry starts it in either tree |

(`bin/ccci_fsd` imports `NVM_RestoreFromBinRegion_OneFile` from **libnvram**,
not from libfile_op; that entry is one of the paths the open libnvram already
refuses — "Deliberate differences" item 3.)

So the only live entry point is `FileOp_RecoveryData`, decoded completely
(blob 0x8784-0x88b4; this corrects the earlier reading of the stat branch and
adds the flag write and the DM tail).  All log calls are
`__android_log_print(3, "NVRAM", …)`:

```
NVM_Init();
change_md_nvram_attr();
if (stat("/data/nvram/RestoreFlag", &st) == 0) {
    fd = open("/data/nvram/RestoreFlag", O_RDONLY);
    if (fd < 0)                  { log("[NVRAM]:Open Restore Flag file failed,go to restore!!!"); goto clean_boot; }
    if (read(fd, &magic, 4) != 4) { log("[NVRAM]:Read retore Flag file failed,go to restore!!!"); close(fd); goto clean_boot; }
    if (magic != 0x12345678)     { log("[NVRAM]:Restore Flag is error, go to retore!!!"); close(fd); goto clean_boot; }
    close(fd);
    return true;                             /* 0x87f8 -> 0x88b0, the only "true" path */
}
/* any stat failure falls here (0x87fa tests return+1 == 0); the branch to
   "return true" for other stat errors is unreachable with a real stat(2),
   which only returns 0 or -1 */
clean_boot:
    log("enter clean boot\n");
    NVM_MiscLog(1, "FileOp_RecoveryData", 0xc93, "Enter clean boot, Restore From BinRegion");
    if (FileOp_RestoreFromBinRegion(true) == 0) {
        log("FileOp_RecoveryData:recovery all data fail\n"); return false;
    }
    fd = open("/data/nvram/RestoreFlag", O_RDWR|O_CREAT|O_TRUNC, 0660);  /* 0x883e, flags 0x242 */
    if (fd < 0) { log("FileOp_RecoveryData:set claenboot done file fail\n"); return false; }
    write(fd, "\x78\x56\x34\x12", 4);        /* 0x12345678: a successful restore arms the flag */
    close(fd);
    log("Leave clean boot, Restore From BinRegion\n");
    NVM_MiscLog(1, "FileOp_RecoveryData", 0xcac, "Leave clean boot, Restore From BinRegion");
    ret = FileOp_RestoreFromBinRegionForDM();
    if (ret == 0) { log("FileOp_RecoveryData:RestoreFromBinRegionForDM fail\n"); return false; }
    return ret;
```

So `0x12345678` in `/data/nvram/RestoreFlag` means "the data in `/nvdata` is
authoritative, skip the restore" — that is the normal boot.  Anything else
(flag absent, unreadable, short read, wrong magic) is a **clean boot**: the AP
records are restored from the bin region in the raw partition, a successful
restore writes the flag so that later boots skip, and the DM records are
restored afterwards.  The daemon logs `Bin Region Restore to NvRam Fail`
whenever the function returns false (stock daemon 0x1218, open
`nvram_daemon.c:440`).

`FileOp_RestoreFromBinRegion_ToFile` (0x8918) parses no per-file records: it
finds `backupBlock` (three copies and the magic at `3N`), takes `mapBlock` as
the lowest usable block, reads `iMapFileSize`/`iDatFileSize` from it, rebuilds
the two checksums and lets `FileOp_CheckBackUpResult` (0x907c) compare them
with an alternating XOR/ADD sum over 32-bit words (0x90f0…0x9166).

### Why it is not replaced

The live surface is now narrow — one function — but its clean-boot branch is
exactly the part that cannot be written safely yet:

* A faithful open `FileOp_RecoveryData` must restore the AP records from the
  raw partition, and `aBackupToBinRegion` includes the identity-bearing
  records (`BT_Addr`, `WIFI`).  The bin-region layout has never been compared
  with a real partition and still has unknown fields (below); writing
  somebody's calibration and identity data from an unverified map is the one
  thing this work must not do.
* The alternative — an open library that keeps the flag check and refuses the
  clean-boot restore — would behave identically on a phone whose flag is
  present, but would drop the factory-restore capability in exactly the case
  it exists for (a wiped `/data` with the raw partition intact).  That is a
  behaviour change on the owner's phone, not a proof, so it is not shipped as
  a replacement.

What would settle it: the state of `/data/nvram/RestoreFlag` on the owner's
phone, and a dump of the first 4 KiB of `/dev/block/mmcblk0p2` plus the two
blocks this spec calls `mapBlock` and `backupBlock`.  With real bytes the
restore path can be decoded against them and differentially tested like every
other component here.

### Round oss-misc2 item 5: can the daemon skip the call?

**On a normal boot, yes - the call is only a flag read.**  With
`/data/nvram/RestoreFlag` present and holding the magic `0x12345678`,
`FileOp_RecoveryData` does nothing but `NVM_Init()`, `change_md_nvram_attr()`
and the flag `stat`/`open`/`read`/`close` before returning true (decoded
0x8784-0x88b4 above).  Two of those three are already covered or empty:

* the open daemon calls `NVM_Init()` itself at `nvram_daemon.c:429`, before
  the call at :440 (the stock daemon does the same double call, so one call
  is strictly less initialisation, not different initialisation);
* `change_md_nvram_attr` is two bytes at blob 0x3810: `bx lr`, a no-op on
  this build (verified by disassembly this round).

**What breaks if the restore never runs: only the clean-boot path.**  When
the flag is absent, unreadable or has the wrong magic (a wiped `/data`), the
stock library restores the twelve AP records of `aBackupToBinRegion` from the
bin region in the raw partition - `FILE_VER`, `BT_Addr`, `AUXADC`, `FACTORY`,
`HWMON_ACC/GYRO/PS`, `SDIO`, `MD_SBP`, `GPS`, `WIFI`, `WIFI_CUSTOM` - then the
DM records, then writes the flag.  Without the restore, a wiped phone keeps
no factory `BT_Addr`/`WIFI` (identity data this project must not write
anyway), no sensor/AUXADC/GPS calibration, and `FILE_VER` is regenerated by
the daemon's own `Check_FileVerinFirstBoot` (`nvram_daemon.c:442`) right
after.  Nothing else in the daemon gates on the return value - only the
`Bin Region Restore to NvRam Fail` log line.

**A flag-check-only open replacement is not enough to delete the file.**
The Android 11 image user scan of this round (all 318 `proprietary-files.txt`
entries checked against the stock tree with `readelf -d`; the pinned
`vendor/mediatek` revision 1ab7db9 checked with `git ls-tree`) finds exactly
three `NEEDED` users of `libfile_op.so`:

| user | state in the A11 image | entry taken |
|---|---|---|
| `bin/nvram_daemon` | open (`components/nvram`) | `FileOp_RecoveryData`, every boot |
| `lib/libhwm.so` | open (`components/nvram/src/libhwm/hwm.c`) | `FileOp_BackupToBinRegion_All`, from the three `*_write_nvram` entries only (hwm.c:139, 276, 426) |
| `bin/ppl_agent` | closed, ships (`proprietary-files.txt:327`) | `FileOp_BackupToBinRegionForDM`; nothing starts it - no rc service, sepolicy entry, `ctl.start` or dlopen string in either tree, and no ppl_agent in the pinned `vendor/mediatek` revision |

The libhwm write entries have no caller in the open image (the open daemon
uses only `open`/`close`/`read_nvram`/`set_cali`/`set_threshold`; the open
sensors HAL never references libhwm; no binary in the stock tree even
contains the string `write_nvram` except libhwm itself), but they are
differentially tested with the backup call interposed
(`tests/run_hwm.sh:113`, `tests/hwm_sandbox.c:373`), so dropping the call is
a behaviour change in tested code, not a dead-code removal.  The backup also
copies the identity-bearing records, so open-coding it is out of bounds for
the same reason as the restore.

**Deletion path (three steps, none taken this round):**

1. the open daemon skips the `FileOp_RecoveryData` call (safe on a normal
   boot per above; the clean-boot restore is lost - document it, and note
   that whether the owner's phone ever clean-boots is unknown without the
   phone);
2. the open libhwm write entries drop the `FileOp_BackupToBinRegion_All`
   call, with the difference documented in `tests/run_hwm.sh`;
3. the device tree drops `bin/ppl_agent` from `proprietary-files.txt`
   (nothing starts it - proof above).

After all three, nothing in the image `NEEDED`s `libfile_op.so` and the file
can be left out.  Until then it stays closed, installed as a prebuilt from
the phone's own files (`MTKOSS_nvram_STOCK_DIR`).

### Unknown

* `iType = 7` in the per-file record: written, never read by this library.
* The field names of `device_info` at +0x04 (0x400) and +0x10 (0x200, used as
  the map alignment); +0x08/+0x0c are proven to be the partition size and the
  erase size.
* The contents of the 0x20/0x24/0x28-byte platform header at `AllMap+0x0C`
  (`nvram_platform_header_offset` chooses its size).
* The meaning of `AllMap+0x04` and `+0x08` (they are passed to
  `NVM_DataVerConvertAll`, 0x7776 as "old common/custom file counts").
* Whether `nvram_platform_*` is ever rewritten at run time: no store exists in
  any library in this tree; a writer outside it is not excluded.
* The DM region's stripe order (`FileOp_BackupToBinRegionForDM`, 0x77ac): the
  base block `BinRegionBlockTotalNum - NvRamBlockNum` and the marker
  `0x12121212` are proven, the bad-block skipping bookkeeping is not.
* On eMMC (no erase loop) only `align_up()` bytes are written, so each block
  keeps stale bytes after the data; whether anything reads them is unknown.

---

## lib/libhwm.so

Stock file: `/system/lib/libhwm.so`, 42 KiB, **replaced** by `src/libhwm/hwm.c`.
It is the sensor calibration library: `gsensor_*`, `gyroscope_*` and `alsps_*`
entry points over `/dev/gsensor`, `/dev/gyroscope` and `/dev/als_ps`, moving the
three 12-byte NVRAM records (HWMON_ACC/GYRO/PS) to and from the devices.

Evidence: blob addresses below are virtual addresses from the stock `.dynsym`;
kernel citations name file:line in the 3.18 tree. The differential test
(`tests/run_hwm.sh`, wired into `tests/run.sh`) runs the stock blob and the
replacement through the same scripted scenario against the same emulated kernel
and compares stdout, the kernel log (opens, ioctl numbers and argument bytes,
log priorities, FileOp and sync calls) and the resulting record files, in three
fault modes (none, record read EIO, record write ENOSPC): 19/19 checks pass.
The daemon-level tests also run against the open library
(`LD_LIBRARY_PATH=$BUILD_DIR/build` puts it in front of the stock one).

### Entry points (19, all implemented)

| function | blob | behaviour |
|---|---|---|
| `gsensor_open` / `gyroscope_open` | 0x21dc / 0x355c | `if (*fd > 0) return 0; *fd = open(node, O_RDONLY);` success (fd >= 0) returns 0; failure printf + log(6) `"%s: Couldn't find or open file sensor (%s)"` (no trailing newline), returns -errno. |
| `alsps_open` | 0x448c | Takes **no argument** (stock defect, kept): returns the fd itself; failure printf + log(6) `"%s: Couldn't open als_ps (%s)"`, returns -1. |
| `gsensor_close` | 0x2248 | `if (fd > 0) close(fd);` — fd == 0 is *not* closed. Returns 0. |
| `gyroscope_close` | 0x35c8 | `if (fd >= 0) close(fd);` — fd == 0 **is** closed (differs from `gsensor_close`). Returns 0. |
| `alsps_close` | 0x44e8 | fd >= 0 → close, return 0. fd < 0 → printf + log(6) `"%s: %s() %d\n"` (the name twice), return -1. |
| `gsensor_read_nvram` / `gyroscope_read_nvram` / `alsps_read_nvram` | 0x26f8 / 0x3a20 / 0x4840 | NVRAM record LID 12 / 13 / 18 (see below), conversion per family, error paths per below. |
| `gsensor_write_nvram` / `gyroscope_write_nvram` / `alsps_write_nvram` | 0x2890 / 0x3ba0 / 0x4950 | Same records, reverse conversion; see the write error-path quirk below. |
| `gsensor_set_cali` / `gyroscope_set_cali` | 0x2534 / 0x388c | Convert, print `[WD]`, log(3) **before** the fd check; fd < 0 → `"%s: invalid file handle: %d\n"`, return -22; ioctl(SET_CALI); error → `"%s: set_cali err: %d\n"`; return the ioctl result. |
| `gsensor_get_cali` / `gyroscope_get_cali` | 0x2404 / 0x3770 | fd < 0 check **first** → -22; ioctl(GET_CALI); error → `"%s: get_cali err: %d\n"`, return it; success → convert, print `[RD]`, log(3). |
| `alsps_set_cali` | 0x4738 | `v = rec[1]` copied before the fd check; fd < 0 → -22; ioctl(0x40048411, &v); error print; return the ioctl result. |
| `alsps_get_cali` | 0x46b0 | fd < 0 → -22; ioctl(0x80048410, &v); error → return it; `rec[1] = v`. |
| `alsps_set_threshold` | 0x45d4 | `thr[2] = {rec[2], rec[3]}` before the checks; if `rec[2]==0 || rec[3]==0` → puts + log(3) `"threshold won't set"`, return 0 **without any ioctl** (even for a bad fd); fd < 0 → -22; ioctl(0x40048412, thr); error → `"%s: set err: %d %d (%s)\n"` with (name, fd, ret, strerror(errno)). |

Read path detail (all three `read_nvram`, addresses above): `F_ID fid =
NVM_GetFileDesc(LID, &recSize, &recNum, true)`; fd < 0 → print `"%s: nvram open =
%d\n"` + log(6), return fd (no close). `__read_chk(fd, buf12, recSize*recNum,
12)` into a pre-zeroed 12-byte buffer; read < 0 → zero the caller record
(gsensor/gyroscope: 3 words; alsps: **four** words rec[0..3]), print `"%s:
nvram read = %d(%s)\n"` + log(6), `NVM_CloseFileDesc`, return 0. Success →
convert, print, log(3), close, return 0.

Write path detail (all three `write_nvram`): `NVM_GetFileDesc(LID, &recSize,
&recNum, false)`; fd < 0 → print + return fd (no close/FileOp/sync). Convert
into a 12-byte buffer, print, log(3), `write(fd, buf, recSize*recNum)`.
write < 0 → print `"%s: nvram write = %d(%s)\n"` + log(6), then:

- gsensor/gyroscope: **fall through** to `NVM_CloseFileDesc` +
  `FileOp_BackupToBinRegion_All()` + `sync()`, return `(r^1)&0xff`.
- alsps (stock quirk, blob 0x49dc-0x4a22): return the write() result
  immediately — no close, no FileOp, no sync.

write >= 0 → close + FileOp + sync, return `(r^1)&0xff` (all three).

Conversions:

- gsensor read: `out[i] = (float)raw[i] * 9.80665f * 2^-16f` (two float
  multiplies; constants at blob 0x2868/0x286c). Write: `buf[i] = lroundf((rec[i]
  * 65536.0f) / 9.80665f)`. set_cali: `ints[i] = lroundf(rec[i] * 1000.0f)`.
  get_cali: `out[i] = (float)ints[i] / 1000.0f`.
- gyroscope read: `out[i] = (float)(raw[i] / 1000)` — **integer** division
  first. Write: `buf[i] = lroundf(rec[i] * 1000.0f)`. set_cali:
  `ints[i] = lroundf(rec[i])` (no scale). get_cali: `out[i] = (float)ints[i]`.
- alsps: no conversion. Read: print `"nvram read: %d, %d, %d \n"` (space before
  the newline); `rec[1]=buf[0], rec[2]=buf[1], rec[3]=buf[2]`, and `rec[0]` is
  **not** written on success. Write: `buf[0..2] = rec[1..3]`, print `"nvram
  write: %d, %d, %d \n"`.
- The `[RN]`/`[WN]` print is `"%9.4f %9.4f %9.4f => %5d %5d %5d\n"` with the
  float side first (converted on read, input on write) then the int side
  (raw/converted); `[WD]`/`[RD]` the same layout.

### Ioctl numbers (verified against the kernel header)

| call | number | kernel definition |
|---|---|---|
| gsensor SET_CALI | 0x400c8506 | `GSENSOR_IOCTL_SET_CALI` = `_IOW(0x85, 0x06, struct SENSOR_DATA)` — `drivers/misc/mediatek/hwmon/include/sensors_io.h:36` |
| gsensor GET_CALI | 0x400c8507 | `GSENSOR_IOCTL_GET_CALI` = `_IOW(0x85, 0x07, struct SENSOR_DATA)` — `sensors_io.h:37` (yes, _IOW, not _IOR) |
| gyroscope SET_CALI | 0x400c8604 | `GYROSCOPE_IOCTL_SET_CALI` — `sensors_io.h:283` |
| gyroscope GET_CALI | 0x400c8605 | `GYROSCOPE_IOCTL_GET_CALI` — `sensors_io.h:284` |
| alsps GET_CALI | 0x80048410 | `ALSPS_IOCTL_GET_CALI` = `_IOR(0x84, 0x10, int)` — `sensors_io.h:245` |
| alsps SET_CALI | 0x40048411 | `ALSPS_IOCTL_SET_CALI` = `_IOW(0x84, 0x11, int)` — `sensors_io.h:246` |
| alsps SET_PS_THRESHOLD | 0x40048412 | `ALSPS_SET_PS_THRESHOLD` = `_IOW(0x84, 0x12, int)` — `sensors_io.h:247` (the macro says `int` but the blob passes `int[2]` = 8 bytes) |

`struct SENSOR_DATA { int x, y, z; }` — `sensors_io.h:22-27`.

### The device side on this phone

- `/dev/gsensor` exists: `CONFIG_CUSTOM_KERNEL_ACCELEROMETER=y`,
  `CONFIG_MTK_MIR3DA=y` (arch/arm64/configs/ct07_go_defconfig:225-226). The
  mir3da handler `mir3da_misc_ioctl` (drivers/misc/mediatek/accelerometer/
  mir3da_cust.c:608) returns -ENODEV when no client probed (:619-622), checks
  `access_ok` per `_IOC_DIR` (:629-640), SET_CALI copies 12 bytes from user and
  writes the calibration to the chip (:741-769), GET_CALI reads the chip
  calibration and copies 12 bytes to user (:775-797), default -EINVAL
  (:804-805).
- `/dev/gyroscope` and `/dev/als_ps` do **not** exist:
  `CONFIG_CUSTOM_KERNEL_GYROSCOPE` / `CONFIG_CUSTOM_KERNEL_ALSPS` are not set
  (ct07_go_defconfig:227,229). Their opens fail ENOENT; the NVRAM-only entry
  points still work.

### Logging

Every message goes to **both** printf (stdout) and `__android_log_print` with
the same format string, tag `"HWMLIB"`; errors at priority 6 (ANDROID_LOG_ERROR),
the `[RN]`/`[WN]`/`[WD]`/`[RD]` and `"nvram read/write:"` /
`"threshold won't set"` messages at priority 3 (ANDROID_LOG_DEBUG). The
open/close error formats have no trailing newline.

### NVRAM records

LID 12 → `/data/nvram/APCFG/APRDCL/HWMON_ACC`, 13 → `HWMON_GYRO`, 18 →
`HWMON_PS`, each 12 bytes × 1 record (generated `records.c`). The record file
on disk is the 12 data bytes plus the 0xAA marker and checksum byte (same
layout as every other APRDCL record).

### Not reproduced: the calibration mathematics

The blob exports ~50 further symbols — `do_calibration`,
`do_gsensor_calibration`, `do_gyroscope_calibration`, `checkAccelerometerData`,
`checkGyroscopeData`, `calculateStandardCalibration`, the
`calculate_psensor_*`/`get_psensor_*` family, `getGravityStandard`,
`get/clear_*_calibration`, `*_calibration`, `gsensor_init/read/poll_data/
self_test/selftest/enable_selftest/rst_cali/reset_nvram/update_nvram`,
`gyroscope_init/read/rst_cali`, `alsps_read/rst_cali`, `set_psensor_threshold`,
`libhwm_current_ms`, `libhwm_wait_delay` and fourteen 64-bit compiler helpers.
None is reproduced:

- No caller anywhere in the tree: the only `NEEDED` reference to `libhwm.so` in
  the stock system tree is `bin/nvram_daemon`, which imports exactly 13 symbols
  (gsensor_open/close/read_nvram/set_cali, gyroscope_open/close/read_nvram/
  set_cali, alsps_open/close/read_nvram/set_cali/set_threshold); a whole-tree
  string scan finds no other reference to any libhwm entry point, and nothing
  dlopens the library.
- The device nodes two of the three families need do not exist on this kernel,
  so most of those entry points could only fail here anyway.
- The record contents are undocumented; inventing calibration mathematics
  would be guessing.

If a future component needs one of them, the blob address and a phone with
that driver built are what would settle its behaviour.

### Unknown

- The meaning of each word of the three 12-byte records (which axis or
  reference each int holds) — only the paths that pass them around are known.
- Whether the mir3da chip probes on the owner's phone (the ioctl handler
  returns -ENODEV if not, mir3da_cust.c:619-622); the emulation answers the
  probed success path.
- The gyroscope/ALSPS ioctl numbers are verified against `sensors_io.h` only;
  no driver for them is built in this kernel, so they could not be exercised
  against a live handler.

---

## lib/libnvramagentclient.so

Stock file: `/system/lib/libnvramagentclient.so`, 30 KiB, 32-bit ARM C++,
ET_DYN, stripped except `.dynsym`. Everything below cites an address in that
file. `measured` means the blob was loaded under `run32` by
`tests/run_agent.sh` and driven through its exported API / vtable (see
`tests/t_agent_client.cpp`).

The replacement is `src/libnvramagentclient/INvRAMAgent.cpp` and
`NvRAMAgentClient.cpp`, built as module `libnvramagentclient` in `Android.mk`
(32-bit, linking our `libnvram` and Android 11 `libbinder`/`libutils`).

### The interface

The interface class `INvRAMAgent` and the client `NvRAMAgentClient` are in the
global C++ namespace (not `android::`), with the C++ ABI the factory
libraries were compiled against.

| item | value | evidence |
|---|---|---|
| descriptor / service name | `"NvRAMAgent"` | string 0x50bd; `String16` constructed at 0x2594 into `INvRAMAgent::descriptor` (0x8008); `getInterfaceDescriptor()` 0x2720 returns its address |
| Bp writer token | `writeInterfaceToken(getInterfaceDescriptor())` | 0x2758-0x2774, 0x280e-0x2818, 0x294a-0x294a, 0x28a6-0x28b0 |
| needed libraries | liblog, libcutils, libutils, libbinder, libnvram, libc++, libdl, libc, libm | `.dynamic` |
| imports from libnvram | `NVM_GetFileDesc`, `NVM_CloseFileDesc` (used only by the boot-mode fallback in `readFile`) | `.rel.plt` |

#### Exported C++ API (mangled names)

The stock dynamic symbol table's exported functions/objects and their
addresses (all `GLOBAL` unless marked WEAK):

```
_ZN11INvRAMAgent10descriptorE                         0x8008  String16 "NvRAMAgent" (4-byte object)
_ZN11INvRAMAgent11asInterfaceERKN7android2spINS0_7IBinderEEE  0x2a3c
_ZNK11INvRAMAgent22getInterfaceDescriptorEv            0x2720
_ZN11INvRAMAgentC1Ev                                   0x2b11
_ZN11INvRAMAgentC2Ev                                   0x2a21
_ZN11INvRAMAgentD0Ev                                   0x2c5d
_ZN11INvRAMAgentD1Ev                                   0x2c49
_ZN11INvRAMAgentD2Ev                                   0x2bad
_ZTv0_n12_N11INvRAMAgentD0Ev / D1Ev                    (virtual-base destructor thunks)
_ZTV11INvRAMAgent  0x7c78   _ZTT11INvRAMAgent 0x7ce0
_ZTV12BpNvRAMAgent 0x7b40   _ZTT12BpNvRAMAgent 0x7b10
_ZTVN7android11BpInterfaceI11INvRAMAgentEE 0x78f0 (WEAK)
_ZTVN7android7IBinder14DeathRecipientE 0x7768 (WEAK)
_ZN16NvRAMAgentClientC1Ev / C2Ev                      0x2c7d
_ZN16NvRAMAgentClientD1Ev / D2Ev                      0x2c9d
_ZN16NvRAMAgentClient6createEv                        0x2cbd
_ZN16NvRAMAgentClient8readFileEiRi                    0x2f49
_ZN16NvRAMAgentClient9writeFileEiiPc                  0x3199
_ZN16NvRAMAgentClient11writeFileExEiiiPc              0x3209
_ZN16NvRAMAgentClient14readFileByNameEPcRi             0x3281
_ZN16NvRAMAgentClient15writeFileByNameEPciS0_         0x32ed
_ZN16NvRAMAgentClient14getFileDesSizeEiRiS0_          0x335d
_ZN16NvRAMAgentClient20getNvRAMAgentServiceEv          0x2db1
_ZN16NvRAMAgentClient6sMutexE                         0x800c (pthread_mutex_t)
_ZN16NvRAMAgentClient18sNvRAMAgentServiceE            0x8010 (sp<INvRAMAgent>)
_ZN16NvRAMAgentClient14sDeathNotifierE                0x8004 (sp<DeathNotifier>)
_ZN16NvRAMAgentClient13DeathNotifierC1Ev/C2Ev         0x2d79
_ZN16NvRAMAgentClient13DeathNotifierD1Ev/D2Ev/D0Ev    0x34f9/0x350c/0x350d
_ZN16NvRAMAgentClient13DeathNotifier10binderDiedERKN7android2wpINS1_7IBinderEEE  0x29cd
_ZTVN16NvRAMAgentClient13DeathNotifierE 0x7bd8
_ZTTN16NvRAMAgentClient13DeathNotifierE 0x7bc8
_ZN7android2spI11INvRAMAgentED1Ev/D2Ev, ... (weak sp<> helpers)
```

The replacement exports all of these except two weak base-class vtable
symbols, `_ZTVN7android7IBinder14DeathRecipientE` and
`_ZTTN7android7IBinder14DeathRecipientE`; clang 11 with the Android 11 headers
does not emit them because `IBinder::DeathRecipient` has no key function, and
nothing in the system tree references them. The replacement also exports
inline helper symbols from the Android 11 headers, which are harmless weak
definitions.

#### `INvRAMAgent` and `BpNvRAMAgent`

`INvRAMAgent : public android::IInterface` declares, in this order:

```
virtual char* readFile(int file_lid, int* size) = 0;
virtual int   writeFile(int file_lid, int size, char* buf) = 0;
virtual char* readFileByName(char* filename, int* size) = 0;
virtual int   writeFileByName(char* filename, int size, char* buf) = 0;
virtual int   getFileDesSize(int file_lid, int* size, int* rec_num) = 0;
virtual int   writeFileEx(int file_lid, int rec_no, int size, char* buf) = 0;
```

`INvRAMAgent::asInterface(sp<IBinder> const&)` (0x2a3c) calls
`obj->queryLocalInterface(descriptor)`, and if NULL constructs a
`BpNvRAMAgent(obj)`. `BpNvRAMAgent : public BpInterface<INvRAMAgent>` is the
proxy. Its vtable symbol `_ZTV12BpNvRAMAgent` is at 0x7b40; the address point
stored in the object is 0x7b4c. Slot layout (the layout the factory libraries
and binder rely on):

| slot from 0x7b4c | value | target / behaviour |
|---|---|---|
| +0x00 | 0x35a9 | destructor D1 (`0x35a8`) |
| +0x04 | 0x35c5 | destructor D0 (`0x35c4`) |
| +0x08 | 0x272d | `onAsBinder()` (`0x272c`: returns `mRemote`) |
| +0x0c | 0x2721 | `getInterfaceDescriptor()` (`0x2720`) |
| +0x10 | 0x2925 | `readFile` (`0x2924`) — transaction code 1 |
| +0x14 | 0x2889 | `writeFile` (`0x2888`) — transaction code 2 |
| +0x18 | 0x2719 | `readFileByName` (`0x2718`: `return 0`; no transaction!) |
| +0x1c | 0x271d | `writeFileByName` (`0x271c`: `return 1`; no transaction!) |
| +0x20 | 0x27f1 | `getFileDesSize` (`0x27f0`) — transaction code 5 |
| +0x24 | 0x274d | `writeFileEx` (`0x274c`) — transaction code 6 |

The words before 0x7b4c are the Itanium vtable header (0x7b40: offset/offset
data 0x14, 0, 0).

The two name methods are **stubs in the stock proxy**: they never construct a
`Parcel` and never call `transact`. The server implements transactions 3 and 4
(`spec/nvram_agent_binder.md`), but a stock proxy caller gets `NULL`/0 from
`readFileByName` and `1` from `writeFileByName` without touching the service.
(This corrects the earlier round's comment that those wrappers were a live
generic read/write channel through binder.)

Parcel layout of the four transactions the stock proxy does send:

| code | request after `writeInterfaceToken` | reply read | evidence |
|---|---|---|---|
| 1 | `int32 lid` | `int32 status`; if >= 0 `int32 size`, then `malloc(size)` and `read(buf, size)` for size > 0; returns the buffer (NULL on status < 0, logs `Read Error,file_lid = %d`) | 0x2924 |
| 2 | `int32 lid`, `int32 size`, `size` bytes | `int32 status`; if >= 0 `int32 ret` and returns it; else logs `writeFile Error,file_lid = %d` and returns 0 | 0x2888 |
| 5 | `int32 lid` | `int32 status`; if >= 0 `int32 size`, `int32 rec_num`, returns 1; else logs `getFileDesSize Error,file_lid = %d` returns 0 | 0x27f0 |
| 6 | `int32 lid`, `int32 rec_no`, `int32 size`, `size` bytes | `int32 status`; if >= 0 `int32 ret` and returns it; else logs `writeFile Error,file_lid = %d` returns 0 | 0x274c |

A reply error is indicated only by the first `int32` being negative (the
stock server writes `-1`). The proxy ignores the return of `IBinder::transact`.

#### `NvRAMAgentClient`

`NvRAMAgentClient` is a non-polymorphic, empty (1-byte) class; `create()`
0x2cbd logs `NvRAMAgentClient::create()` and returns `new
NvRAMAgentClient()` (constructor 0x2c7d logs
`NvRAMAgentClient::NvRAMAgentClient()`; destructor 0x2c9d logs the mirror
line). The methods use the file-static globals, not object state.

`getNvRAMAgentService()` (0x2db1) returns a reference to the static
`sp<INvRAMAgent>`:

1. lock `sMutex`;
2. if `sNvRAMAgentService` is non-NULL, unlock and return it;
3. `defaultServiceManager()->getService(String16("NvRAMAgent"))` (one
   `getService`, no wait/retry). NULL logs
   `NvRAMAgentService not published.`;
4. non-NULL: if `sDeathNotifier` is NULL create a
   `DeathNotifier`; `binder->linkToDeath(sDeathNotifier)`;
   `sNvRAMAgentService = INvRAMAgent::asInterface(binder)`; log
   `getNvRAMAgentService success`;
5. unlock and return `sNvRAMAgentService`.

`DeathNotifier::binderDied(wp<IBinder> const&)` (0x29cd) locks `sMutex`,
clears `sNvRAMAgentService` if set, logs `NvRAMAgent server died!`, unlocks.

Method behaviour:

* `readFile(int file_lid, int& size)` (0x2f49): logs
  `NvRAMAgentClient::readFile():%d, size = %d`. Reads
  `/sys/class/BOOT/BOOT/boot/boot_mode` into a 4-byte buffer initialized to
  `"0"`, `sscanf("%d")` into the mode (0x2f70-0x3022). On open failure,
  zero-byte read or negative mode it logs `get_boot_mode failed:%s` and
  returns NULL. If `mode == 0` or `mode == 7` it calls
  `getNvRAMAgentService()->readFile(file_lid, &size)`, logs
  `readFile:buf = %x, size = %d` and returns that buffer (if the service is
  NULL it sets `size = 0`, logs `getNvRAMAgentService failed`, returns NULL).
  For any other mode it bypasses binder: `NVM_GetFileDesc(file_lid,
  &rec_size, &rec_num, true)`, `size = rec_size * rec_num`, `malloc`, `read`
  from the returned fd, `NVM_CloseFileDesc`, returning the buffer (logs
  `open file Error!`, `Malloc Error!`, `read File error!`,
  `Close file error!` on failure).
* `writeFile(int file_lid, int size, char* buf)` (0x3199),
  `writeFileEx(int file_lid, int rec_no, int size, char* buf)` (0x3209) and
  `getFileDesSize(int file_lid, int& size, int& rec_num)` (0x335d): always go
  through `getNvRAMAgentService()`, with no boot-mode check; NULL service logs
  `getNvRAMAgentService failed` and returns 0. Otherwise they forward to the
  corresponding `INvRAMAgent` virtual method and return its result.
* `readFileByName(char* filename, int& size)` (0x3281) and
  `writeFileByName(char* filename, int size, char* buf)` (0x32ed): also always
  through the service (NULL: `size = 0`/return 0), then call the proxy's
  stubbed methods, so the stock answers are always NULL and 1 when the service
  exists, and no transaction is sent.
* The proxy and wrapper methods have no caller-UID/permission check; the
  client simply runs in the calling process.

#### Who links it

Scanning the phone system tree (`the phone system tree`):
`lib/libfeatureio.so` and `lib/libfeatureiodrv.so` have `DT_NEEDED
libnvramagentclient.so`, but no undefined symbol in those ELFs references
`NvRAMAgentClient`/`INvRAMAgent` (nor is any `libnvramagentclient` symbol
imported elsewhere). No `.apk`/`.jar` entry and no other ELF contains the
string `NvRAMAgent`. The factory library dependency is therefore dead in this
image, but the C++ ABI is kept as found.

### Safety departure

The replacement keeps `readFile`/`readFileByName` answers as the stock client
does, and keeps the stock name-write proxy stub for non-identity names
(`writeFileByName` returns 1 without writing). It refuses identity writes
before sending them: `BpNvRAMAgent::writeFile`/`writeFileEx` check the LID
(1, 53, 59), `BpNvRAMAgent::writeFileByName` and the `NvRAMAgentClient::
writeFile`/`writeFileEx`/`writeFileByName` wrappers check the identity
LIDs/names, log `refusing write to identity record lid=<n>` or `... name=<s>`,
and return 0. The identity list and its evidence are in
`spec/nvram_agent_binder.md`; the server enforces the same rule for direct
binder callers. `tests/run_agent.sh` measures the difference: the stock client
sends code 2 and code 6 for LID 1/53 and returns 16/16 and 1 for the three
calls; the replacement sends no transaction, logs three refusals, and returns
0/0/0.

### Compared, and not compared

`tests/run_agent.sh` loads both libraries with `dlopen` and uses `dlsym` on
the exported symbols. In `proxy` mode a local `BBinder` records the code and
every parcel field the stock/replacement `BpNvRAMAgent` writes and returns a
canned reply; the outputs are identical. In `wrappers` mode the exported
`sNvRAMAgentService` slot is set to that proxy, so `create()` and every public
`NvRAMAgentClient` method run against the same fake service, including a
boot-mode-1 `readFile` that takes the direct libnvram path; outputs and files
are identical. `identity` mode checks the refusal above.

Not compared: a real remote binder transaction, `ServiceManager` lookup by
the client, `linkToDeath` across processes, and the stock `defaultServiceManager`
failure path (no `/dev/binder` or servicemanager on the host). The harness
answers the two libbinder start-up ioctls and links the same `Parcel` code.
The earlier round assumed the camera libraries depend on the wrapper methods;
in this image they only carry the DT_NEEDED entry, but the symbols and vtable
layout are preserved from the blob.

---

## bin/nvram_agent_binder

Stock file: `/system/bin/nvram_agent_binder`, 30 KiB, 32-bit ARM, ET_DYN
(entry 0x2700), stripped except `.dynsym`. Everything below cites an address
in that file; `measured` means the blob was loaded under `run32` by
`tests/run_agent.sh` and its `onTransact` was called directly with an
`android::Parcel` (see `tests/t_agent_server.cpp`).

The replacement is `src/nvram_agent_binder/NvRAMAgent.cpp` and `main.cpp`,
built as module `nvram_agent_binder` in `Android.mk`. It links our `libnvram`
and the Android 11 `libbinder`/`libutils`.

### The service

| item | value | evidence |
|---|---|---|
| init service | `service NvRAMAgent /system/bin/nvram_agent_binder`, class main, user system, group system, not oneshot | `the device tree/rootdir/init.mt6735.rc:1086` |
| binder service name | `"NvRAMAgent"` | string 0x54b5, passed to `IServiceManager::addService` at 0x36dc; the same `String16` object is the interface descriptor |
| interface descriptor | `"NvRAMAgent"` (not an `android.service...` name) | `String16` constructed from 0x54b5 in the init array at 0x26cc; the local `getInterfaceDescriptor` at 0x2838 returns that object; `measured`: Bp and server both accept `writeInterfaceToken("NvRAMAgent")` |
| needed libraries | libutils, libcutils, libbinder, libnvram, libc++, libdl, libc, libm | `.dynamic` |
| imports from the NVRAM stack | `NVM_GetFileDesc`, `NVM_CloseFileDesc`, `NVM_GetLIDByName` | `.rel.plt` |

Start-up, `main` at 0x2680 and the registration helper at 0x36dc:

1. `defaultServiceManager()` (0x36e2).
2. `new NvRAMAgent` (0x36e8 allocates 0x18 bytes; constructor 0x3684 logs
   `NvRAMAgent created`), wrapped in an `sp<IBinder>` through its `BBinder`
   subobject at +4.
3. `addService(String16("NvRAMAgent"), service, false)` (0x371c). A non-zero
   result logs `Haman, serviceManager not ready` and calls `exit(1)` (0x3744);
   success logs `Haman, serviceManager work well` (0x3762).
4. `ProcessState::self()->startThreadPool()` (0x268a), log
   `NvRAMAgent Service is now ready` (0x26b0), then
   `IPCThreadState::self()->joinThreadPool(true)` (0x26ba).

There is no property wait at start-up; `service.nvram_init` is waited for
inside three transaction methods (below).

### The server class and its vtable

`NvRAMAgent` is a `BnInterface<INvRAMAgent>` (object size 0x18: primary
`INvRAMAgent`/`IInterface` vptr at +0, `BBinder` subobject at +4, virtual
`RefBase` at +0x10). The primary vtable address point is 0x7924 in
`.data.rel.ro` (constructor 0x3684 stores it; 0x7960 and 0x79c0 are the
`BBinder` and `RefBase` subobject vtables):

| slot (from 0x7924) | value | function |
|---|---|---|
| +0x00 | 0x3641 | destructor D1 (`0x3640`) |
| +0x04 | 0x365d | destructor D0 (`0x365c`) |
| +0x08 | 0x2845 | `onAsBinder()` (`0x2844`: returns `this + 4`) |
| +0x0c | 0x2839 | `getInterfaceDescriptor()` (`0x2838`) |
| +0x10 | 0x2c3d | `readFile(int lid, int *size)` (`0x2c3c`) |
| +0x14 | 0x2f85 | `writeFile(int lid, int size, char *buf)` (`0x2f84`) |
| +0x18 | 0x2db9 | `readFileByName(char *name, int *size)` (`0x2db8`) |
| +0x1c | 0x32c9 | `writeFileByName(char *name, int size, char *buf)` (`0x32c8`) |
| +0x20 | 0x2ef9 | `getFileDesSize(int lid, int *size, int *num)` (`0x2ef8`) |
| +0x24 | 0x3109 | `writeFileEx(int lid, int rec_no, int size, char *buf)` (`0x3108`) |
| +0x28 | 0x33e1 | `queryLocalInterface` (`0x33e0`) |
| +0x2c | 0x2851 | `onTransact` (`0x2850`) |

All addresses have the Thumb bit set in the table. The replacement uses the
same C++ class hierarchy and the compiler emits the same slot order
(`agent_sd_*.out` exercises every transaction through it).

### Transactions

`onTransact` (0x2850) switches on `code - 1` with a Thumb `tbh` table at
0x286c (6 halfword entries) and rejects codes outside 1..6 by calling
`BBinder::onTransact` (0x2b98); measured for code 99: transact returns -74
(`UNKNOWN_TRANSACTION`) and the reply parcel is empty. Every case begins with
`data.enforceInterface(descriptor)` and ignores its return value (0x28a4,
0x28fe, 0x2906, ...), as the stock code does: a wrong or missing token is not
rejected.

Out reply convention for all six: an `int32_t` status is written first. On a
normal failure (NULL result / size mismatch / method returned <= 0) the server
writes only `-1` and returns 0 from `onTransact`. On success it writes `0`
followed by the payload below. The status in the reply is the method result,
not `onTransact`'s return.

| code | name | request parcel (after the interface token) | reply (after status 0) | evidence |
|---|---|---|---|---|
| 1 | `readFile` | `int32 lid` | `int32 size`, `size` bytes | jump table 0x286c -> 0x2878; reads at 0x28ac |
| 2 | `writeFile` | `int32 lid`, `int32 size`, `size` bytes (`size == -1` is the sentinel: reply `-1`, no read/write) | `int32 ret` (bytes/record size) | jump 0x297c; special check 0x29a8 |
| 3 | `readFileByName` | `String16 filename` (`readString16Inplace`, converted with `strndup16to8`) | `int32 size`, `size` bytes | jump 0x28f6; 0x2906, 0x2930 |
| 4 | `writeFileByName` | `String16 filename`, `int32 size`, `size` bytes (`-1` sentinel) | `int32 ret` (1) | jump 0x2a7c; 0x2a8c, 0x2ac8, 0x2ad4 |
| 5 | `getFileDesSize` | `int32 lid` | `int32 rec_size`, `int32 rec_num` | jump 0x2b2e; 0x2b4e |
| 6 | `writeFileEx` | `int32 lid`, `int32 rec_no`, `int32 size`, `size` bytes (`-1` sentinel) | `int32 ret` (bytes) | jump 0x29ea; 0x2a0a, 0x2a1a, 0x2a24 |

Strings on the wire are standard binder `String16` (`Parcel::writeString16` /
`readString16Inplace`). The stock Bp client never sends codes 3 and 4 (its
two vtable slots are stubs, see `spec/libnvramagentclient.md`); the server
still implements them and the differential test drives them directly.

#### What each method does with libnvram

| method | waits for `service.nvram_init == "Ready"` (10 x 500 ms, then proceeds anyway) | libnvram calls | other calls |
|---|---|---|---|
| `readFile` 0x2c3c | yes, 0x2c62 | `NVM_GetFileDesc(lid, &rec_size, &rec_num, true)` 0x2c96; `NVM_CloseFileDesc` 0x2d00/0x2d2e/0x2d5a | `malloc(rec_size * rec_num)` 0x2ce8, `read` of the returned `F_ID.iFileDesc` 0x2d22; returns the buffer or NULL; on read short or close false frees it and logs an error |
| `readFileByName` 0x2db8 | no | `NVM_GetLIDByName(name)` 0x2dca; then `NVM_GetFileDesc(..., true)` 0x2dec and the same read/close path | logs `Get LID by name fail! %s` and returns NULL for an unknown name |
| `writeFile` 0x2f84 | yes, 0x2fbc | `NVM_GetFileDesc(lid, &rec_size, &rec_num, false)` 0x2fe0; `NVM_CloseFileDesc` | requires `size == rec_size`, then `write(fd, buf, size)` `rec_num` times (the same buffer repeated for each record, 0x3056 loop); returns `size` on success (`0` if `rec_num == 0`), 0 on a mismatch or close failure, the failing `write` return on a short write |
| `writeFileEx` 0x3108 | yes, 0x3146 | `NVM_GetFileDesc(lid, ..., false)` 0x3170; `NVM_CloseFileDesc` | requires `size == rec_size`; `lseek(fd, rec_no * rec_size, SEEK_SET)` 0x31fa; one `write(fd, buf, size)` 0x3222; returns `size` on success |
| `writeFileByName` 0x32c8 | no | `NVM_GetLIDByName(name)` 0x32e2; `NVM_GetFileDesc(lid, ..., false)` 0x3300; `NVM_CloseFileDesc` | requires `size == rec_size`, loops `rec_num` writes; returns 1 on success, 0 on any failure |
| `getFileDesSize` 0x2ef8 | no | `NVM_GetFileDesc(lid, &rec_size, &rec_num, true)` 0x2f14; `NVM_CloseFileDesc` | copies `rec_size` and `rec_num` to the two out pointers before closing; returns 1 on success, 0 on failure; no allocation |

`size == 0` or a NULL buffer returns 0 before opening anything (writeFile 0x2f9c,
writeFileEx 0x3124, writeFileByName 0x32d4). `rec_no` is not range
checked in `writeFileEx`, so the blob lseeks to `rec_no * rec_size` and writes
there; the replacement does the same (the behaviour was compared).

#### Permission checks

There is no UID/capability check in the server. `onTransact` ignores the
return from `enforceInterface` and uses only `NVM_GetLIDByName` / the LID
argument to select what to touch. The service runs as `user system, group
system` (`init.mt6735.rc:1086`), so any process that can reach the service
manager can read or write any of the 74 table records, including the
identity records, through a direct binder transaction. Name-based access is
limited only by `NVM_GetLIDByName`'s `strstr` match against the record paths
(and an empty name matches LID 0 `FILE_VER` due to that substring match); a
numeric LID reaches any record.

### Safety departure: identity writes are refused

The replacement keeps reads identical to the blob but refuses every write
whose target is an identity record, logs it, and answers status `-1` (the same
reply shape the stock server uses for a failed write). The refusal happens
before `NVM_GetFileDesc(..., false)` so no file is opened or modified. The
check is by resolved LID and, for the name API, by name before the lookup.

Identity LIDs and evidence:

| LID | record | why | evidence |
|---|---|---|---|
| 1 | `/data/nvram/APCFG/APRDEB/BT_Addr` | Bluetooth BD address | record table entry `g_akCFG_File[1]` (`the generated records table`); `libbluetooth_mtk.so` imports `NVM_GetFileDesc` and has `bt_read_nvram` / `WriteBDAddrToNvram` / `NVRAM BD address` strings; `device-ct07/bluetooth/btaddr_mtk.c:6` says the record's first 6 bytes are `ap_nvram_btradio_struct`, the factory BD address |
| 53 | `/data/nvram/APCFG/APRDEB/WIFI` | Wi-Fi configuration record carrying the station MAC address | record table entry `g_akCFG_File_Custom[4]` (LID 49+4 = 53); the 512-byte record is the MTK Wi-Fi NVRAM blob (`stWifiCfgDefault` 512 bytes in `records.c`) and is in `aBackupToBinRegion` as the WIFI record. The field offset is not verified without a phone; the whole record is refused |
| 59 | `/data/nvram/APCFG/APRDEB/PRODUCT_INFO` | product/serial identity data in the separate `/proinfo` partition | record table entry `g_akCFG_File_Custom[10]` (LID 49+10 = 59); `g_new_nvram_lid = {59,0,0x100000}` maps it to `/dev/block/mmcblk0p1` (`fstab.mt6735:27`), and the existing replacement already refuses a write handle to this special LID as identity/barcode data (`src/libnvram/nvram_core.c:438`) |

The names `"IMEI"` and `"Barcode"` in `aRecordCallerList` (`records.c:3260`)
are **not** entries of `g_akCFG_File`/`g_akCFG_File_Custom`, so
`NVM_GetLIDByName` cannot resolve them and no LID maps to them: the agent has
no path to an IMEI or barcode record. They are listed for completeness; the
name check also refuses those substrings so a malformed lookup is logged as an
identity refusal rather than as a generic "LID not found". Whether another
agent-facing LID holds a serial number beyond LID 59 is **unknown**; what
would settle it is a description of the phone's `/proinfo` content or a
factory dump. `PRODUCT_INFO` itself cannot be written through the stock
library here anyway (special-LID write handles are refused).

Refusal log line (tag `NVRAM`, measured in `agent_si_repl.log`
and `agent_ci_repl.log`):

```
refusing write to identity record lid=<lid>
refusing write to identity record name=<name>
```

`tests/run_agent.sh` measures both halves: stock writes LIDs 1 and 53 and
`BT_Addr` successfully and changes the files; the replacement returns `-1`,
logs 7 refusals in the identity script (LID 1, 53, 59 by transaction, plus
`BT_Addr` and `PRODUCT_INFO` by name), leaves `BT_Addr` and `WIFI`
byte-identical, and still accepts a control write to AUXADC. `writeFileByName`
for `PRODUCT_INFO` in the stock blob also returns `-1` because the
replacement libnvram refuses write handles to special LIDs; the safety test
still checks the replacement's identity log for both that name and LID 59.

### Compared, and not compared

`tests/run_agent.sh` loads the stock binary with `dlopen` and calls its
constructor (0x3684) and `onTransact` (0x2850) directly with `android::Parcel`
data, side by side with `libagent_server_repl.so` built from the replacement
source. It compares 25 transactions (readFile for LIDs 1/2/53/7/999,
getFileDesSize for 2/7/999, writeFile and writeFileEx success/mismatch/-1/bad
rec, readFileByName, writeFileByName, unknown code) byte for byte in their
reply fields and hashes, and compares every file left in the sandbox tree; 28
checks pass.

Not compared: the real `/dev/binder` ioctl transport, `ServiceManager`
registration (`addService`/`getService`), `linkToDeath`, the server's thread
pool, and `main`'s start-up log. The host has no binder driver or
servicemanager; the harness answers the start-up `BINDER_VERSION` /
`BINDER_SET_MAX_THREADS` ioctls and drives the handler layer directly. The
stock binary is executed, not merely read; its `main` is not executed.
Unknown: whether Java code on the phone talks to the service. A scan of the
system tree found no ELF undefined reference or `NvRAMAgent` string outside
`bin/nvram_agent_binder`, `lib/libnvramagentclient.so`,
`lib/libfeatureio.so` and `lib/libfeatureiodrv.so`, and no hit in any
`.apk`/`.jar` entry.
