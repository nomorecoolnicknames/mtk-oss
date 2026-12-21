# CCCI configuration

Run-time configuration is read with `mtkoss_config_load("ccci")`, which opens
`/vendor/etc/mtkoss/ccci.conf` (`$MTKOSS_CONFIG/ccci/ccci.conf` in the device
tree).  A missing file or key gives the default below.  The defaults live in
`platform/mt6735-k3.18/ccci_defaults.h`; a phone lists in its `ccci.conf` only
the keys whose value differs from the default.

## Keys

| Key | Type | Default | Meaning | How to find it on a phone |
|---|---|---|---|---|
| `mux_channels` | list of `dlci=path` words, in pty creation order | `1=/dev/radio/pttycmd4 2=/dev/radio/pttynoti 3=/dev/radio/pttycmd1 4=/dev/radio/pttycmd2 5=/dev/radio/pttycmd3 26=/dev/radio/atci1 6=/dev/radio/ptty2cmd4 7=/dev/radio/ptty2noti 8=/dev/radio/ptty2cmd1 9=/dev/radio/ptty2cmd2 10=/dev/radio/ptty2cmd3 27=/dev/radio/atci2` | Logical channels `gsm0710muxd` creates: DLC number and `/dev/radio` symlink for each pty. | Copy the channel table from the phone's stock `gsm0710muxd` binary or from rild's `/dev/radio` strings; the DLC numbers must match what rild opens. |
| `fsd_partitions` | list of `drive=root` words | `Z:=/data/nvram/md X:=/protect_f/md Y:=/protect_s/md W:=/system/etc/firmware V:=/data/nvram/md_cmn` | DOS drive letters the modem uses as seen by `ccci_fsd`, and the partition root each maps to.  `W:` is the DSP firmware directory and `V:` the common NVRAM tree (SPEC.md §3). | Read the phone's `fstab*` and `init*.rc`: `Z:` is normally the `/data/nvram` tree, `X:` `/protect_f` and `Y:` `/protect_s`.  The five letters and their roots are in the stock binary's tables (`.data:0x18280`), so `strings`/disassembly confirms them on any MT6735 phone. |
| `fsd_md_suffixes` | list of words, `-` means empty | `- 2 3` | Suffix appended to the partition roots that name a modem tree (a root ending in `/md`) for MD index 0, 1, 2 (for example `/data/nvram/md` and `/data/nvram/md2`).  The firmware and common roots take none, as in the stock tables. | Check the phone's NVRAM directory names and init scripts; the stock binary has three modem slots. |
| `fsd_dsp_fallback` | path, empty disables | `/custom/etc/firmware` | Second directory tried for a DSP image the `W:` root does not have (SPEC.md §4.3). | Take it from the stock daemon's `DSP image %s not exist, try CIP path %s` string (rodata `0x12f1c`). |
| `fsd_startup_dirs` | list of paths | `/data/nvram /data/nvram/md_cmn` | Directories created (mode 0770) by `ccci_fsd` at start-up. | Check `/data/nvram` on the phone's data partition and the stock daemon's `mkdir` calls. |
| `nvram_md_type_lid` | int, `-1` disables | `19` | NVRAM record id read for the four-byte MD type (`NVM_GetFileDesc`) and sent with `CCCI_IOC_RELOAD_MD_TYPE`. | Read the phone's NVRAM record table, or use `libnvram` tooling; on this family `MD_Type` is `/data/nvram/APCFG/APRDCL/MD_Type`. |
| `nvram_sbp_path` | string, empty disables | empty | Path passed to `NVM_GetLIDByName` for the modem SBP record.  Empty means the replacement logs `md_sbp_lid:-1` and skips the lookup; the kernel still supplies its configured SBP default. | Take the path from the phone's stock `ccci_mdinit` strings and NVRAM table, normally `/data/nvram/APCFG/APRDCL/MD_SBP`. |

`devices/ctyon-ct07/ccci/ccci.conf` sets `nvram_sbp_path`; every other key on
the reference phone uses the platform default above.

## Build-time stock binary

The CCCI port-name table exists only inside the phone's stock `muxreport`
binary (`v4l2`/legacy port rows are not committed).  At build time
`tools/ccci-port-table.py` extracts it from the file the device names in
`BoardConfig.mk`:

```make
MTKOSS_ccci_MUXREPORT := /path/to/stock/system/bin/muxreport
```

The generated header is written under the build intermediates directory and
never committed.  For the emulation tests, `MTKOSS_SYSROOT` supplies the same
stock binary when `MTKOSS_ccci_MUXREPORT` is not set.

## What is not a run-time key

Kernel device nodes, ioctl numbers, structure layouts, sysfs attributes and
the MediaTek framework property/service names are shared by the MT6735 family
and live in `platform/mt6735-k3.18/ccci*.h`.  The existence and enable state
of individual modems is read at run time from `ro.mtk_enable_md1`,
`ro.mtk_enable_md2` and `ro.mtk_enable_md5` (or from `ccci_mdinit`'s modem
index argument), not compiled in.

One open-extension property is read by `ccci_mdinit` in addition: 
`persist.mtkoss.mdlog` (`CCCI_PROP_MDLOG_ENABLE` in `ccci_framework.h`),
which gates every `emdlogger1` start/stop.  Only the value `1` enables modem
logging; unset or any other value is off, the default.  It is read once at
start-up, so set it before the daemon starts.  See SPEC.md "Modem logging
gate".
