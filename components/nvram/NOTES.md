# NOTES — nvram: the open NVRAM stack

State of each closed file this component deals with, what is proven and how,
and what would still settle the open questions.  No phone is attached: nothing
here says "works on the phone".

## State of each blob

| Blob | State | Why |
|---|---|---|
| `lib/libcustom_nvram.so` | **replaced** | `src/libcustom_nvram/`; the record table and default bytes are generated at build time from the phone's own stock library (`tools/nvram-extract-defaults.py`, named in `BoardConfig.mk` as `MTKOSS_nvram_STOCK_LIB`), so no vendor bytes live in this repository. |
| `lib/libnvram.so` | **replaced** | `src/libnvram/`; differential tests in `tests/run_diff.sh`, `run_matrix.sh`, `run_faults.sh`, `run_misc.sh`. |
| `lib/libnvram_platform.so` | **replaced** | `src/libnvram_platform/`; platform values come from `platform/mt6735-k3.18/` and the run-time config. |
| `lib/libnvram_sec.so` | **replaced** | `src/libnvram_sec/`. |
| `lib/libnvram_daemon_callback.so` | **replaced** | `src/libnvram_daemon_callback/`. |
| `bin/nvram_daemon` | **replaced** | `src/nvram_daemon/`; `tests/run_daemon.sh` runs the stock daemon and the replacement over the same emulated kernel. |
| `lib/libnvramagentclient.so` | **replaced** | `src/libnvramagentclient/`; `tests/run_agent.sh`. |
| `bin/nvram_agent_binder` | **replaced** | `src/nvram_agent_binder/`; same test. Real binder IPC on a phone is untested (unknown, SPEC.md). |
| `lib/libhwm.so` | **replaced** | `src/libhwm/hwm.c` implements the 19 entry points the daemon imports; `tests/run_hwm.sh` compares the stock blob and the replacement function by function (returns, output buffers, ioctl numbers and argument bytes, log lines, record files) in three fault modes. The ~50 remaining exports (calibration mathematics) have no caller anywhere in the tree — see SPEC.md "libhwm". |
| `lib/libfile_op.so` | **still closed** | No open replacement yet.  The whole-tree scan narrows the live surface to one function: only `nvram_daemon` (→ `FileOp_RecoveryData`, called at every boot), `libhwm` (→ `FileOp_BackupToBinRegion_All`, but only from `*_write_nvram`, which nothing in the tree calls) and `ppl_agent` (→ `FileOp_BackupToBinRegionForDM`, but nothing starts ppl_agent) `NEED` it, and nothing dlopens it.  The live clean-boot branch restores identity-bearing records (`BT_Addr`, `WIFI`) from a raw-partition layout never compared with a real partition, so it is not safe to reimplement yet, and refusing it would drop the factory-restore capability.  Round oss-misc2 item 5 added: on a normal boot the call is only a flag read (the daemon calls `NVM_Init` itself first; `change_md_nvram_attr` is a `bx lr` no-op), so the daemon *can* skip it there - but a flag-check-only replacement is not enough to delete the file, because open libhwm and closed ppl_agent still `NEED` it.  The three-step deletion path is in SPEC.md "libfile_op" ("Round oss-misc2 item 5").  `Android.mk` installs it as a prebuilt from the phone's own files (`MTKOSS_nvram_STOCK_DIR`). |

## What is proven, and how

Proven by execution, in `tests/`, on a host without a phone:

1. **The replacement matches the stock binaries on the same inputs.**
   `tests/run.sh <outdir>` builds everything, then runs each step
   (`diff`, `defaults`, `matrix`, `faults`, `loss2`, `misc`, `exports`,
   `restore`, `daemon`, `agent`, `hwm`): the stock binary and the replacement
   run under `run32` against the same emulated kernel and the same seeded
   file tree, and the returned data, the files written, the ioctl numbers and
   argument bytes, and the log traffic are compared.  Any difference exits
   non-zero.
2. **The emulated kernel answers what the real kernel would answer.**
   Every answer of `tests/sandbox.c` is checked against kernel source lines in
   SPEC.md "Test world audit"; every answer of `tests/hwm_sandbox.c` in
   `AUDIT.md`.  `tests/run.sh` re-asserts the citations after the runs.
3. **The deliberate differences are deliberate and tested.**  Where the
   replacement intentionally does not match the stock binary (SPEC.md
   "Deliberate differences": records are never reset on a mismatch, writes are
   atomic, restore/conversion paths refuse, the agent refuses identity
   writes), the dedicated steps (`faults`, `loss2`, `restore`, `agent`)
   assert the documented behaviour instead of equality.

## How to build

List `nvram` in the device's `MTKOSS_COMPONENTS`; `mtk-oss.mk` installs the
modules in `component.mk`.  Name the phone's stock `libcustom_nvram.so` in
`BoardConfig.mk` as `MTKOSS_nvram_STOCK_LIB` (the record table is generated
from it) and, until libfile_op is replaced, the directory with the stock
`libfile_op.so` as `MTKOSS_nvram_STOCK_DIR`.

## How to run the tests

    export MTKOSS_TREE=... MTKOSS_SYSROOT=... MTKOSS_PLATFORM=mt6737t
    source tools/emu/env.sh
    components/nvram/tests/run.sh /tmp/nvram-test

## Risks on the first boot

- **A corrupt record is kept, not reset.**  The stock library resets a record
  on a version/checksum/size mismatch; the replacement reports it and keeps
  the bytes (calibration data loss is worse than a reported mismatch).  A
  genuinely damaged record therefore stays damaged until someone fixes it by
  hand.
- **Restore and conversion paths refuse.**  A phone that expects the daemon to
  restore records from the bin region, or to migrate them across a table
  version change, will not get that from the open stack; the layout has not
  been verified against a phone partition.
- **The agent refuses identity writes.**  Anything that legitimately writes
  `BT_Addr`, `WIFI`, `PRODUCT_INFO`, IMEI or barcode records through
  `NvRAMAgent` now gets a refusal and a log line.
- **libhwm exports only the 19 entry points with callers.**  Anything outside
  the tree that links libhwm and calls the calibration-mathematics symbols
  would not link against the open library; no such caller exists in this
  tree (SPEC.md "libhwm").
- **libfile_op is still the stock blob**, with its unknowns (SPEC.md
  "libfile_op").

## Second platform: Meizu M5c (mt6735-k4.9)

The same suite runs against the M5c stock blobs (Nougat) with
`MTKOSS_PLATFORM=mt6737m MTKOSS_DEVICE=meizu-m5c
MTKOSS_SYSROOT=<m5c system tree>`; `tools/emu/env.sh` resolves the platform
header directory to `platform/mt6735-k4.9` from `platform/platforms.mk`.
Result at commit time: **149 PASS, 0 FAIL, 1 SKIP** (agent: the M5c ships no
`nvram_agent_binder`), plus two NOTE lines in the audit for
MEMGETINFO/MEMERASE, which no driver in the 4.9 tree answers for the NVRAM
partitions — the test world keeps the 3.18 emulation so the comparison stays
valid, and what the stock blob does on the phone without those ioctls is
unknown (AUDIT.md "k4.9 platform").  The CT07 result is unchanged: 180 PASS,
0 FAIL, audit messages byte-identical.

What the M5c changed, and where it lives:

- **Record table**: 76 LIDs against the CT07's 74, extracted from the M5c
  stock `libcustom_nvram.so` like the CT07's; the M5c blob also exports
  `WIFI_ConvertFunc`, implemented in `src/libcustom_nvram/` (it preserves the
  existing MAC across a format conversion).
- **gsensor driver**: mc3410-new instead of mir3da — different calibration
  semantics and ENOTTY instead of EINVAL for unknown ioctls.  Model macro
  `NVRAM_GSENSOR_MODEL_MC3410` in the k4.9 header; `tests/hwm_sandbox.c`
  selects on it.  Sensor nodes: gsensor + als_ps, no gyroscope — the k4.9
  platform default `NVRAM_DEFAULT_SENSOR_NODES` in
  `platform/mt6735-k4.9/nvram_platform.h:118` (the M5c conf sets no
  override).
- **Partition geometry**: the M5c test-world sizes are placeholders (nvram
  16M, misc 512K, proinfo 1M, nvdata 64M); the journal record addresses in
  the audit follow them, which the k4.9 audit branch says in its message.
  Real sizes would be settled from `/proc/partitions` on the phone.
- **Stock blob bug not replicated**: the stock `NVM_UpdateFileVerNo` legacy
  add path corrupts an unrelated record (SPEC.md "Deliberate differences"
  item 9); the differential test derives its probe LIDs from the device's
  LID count so the comparison never fires it.

Host caveat for both platforms: 32-bit bionic aborts when the host PID
counter is above 65535, which makes every guest die identically and a broken
run look like a pass.  `tests/run.sh` refuses to start there (exit 2); run
the suite under `tools/emu/pidwrap.c` (docs/TESTING.md) and afterwards check
that no result file contains the abort text.

## How to go back to the blobs

Remove `nvram` from `MTKOSS_COMPONENTS` (or keep the stock files in the
image); the stock binaries in the vendor tree are never modified by this
component.  The test output directory holds logs and diffs only; nothing from
a stock run is committed.
