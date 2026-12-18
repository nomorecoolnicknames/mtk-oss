# Ctyon CT07 CCCI device values

This directory holds only the Ctyon CT07 additions to the CCCI component:
`ccci.conf` lists the values that differ from the platform defaults in
`platform/mt6735-k3.18/ccci_defaults.h`.  The kernel ABI and framework names
are in `platform/mt6735-k3.18/ccci*.h`; every run-time key and its default is
documented in `components/ccci/CONFIG.md`.  There is no device `.h` included
by the CCCI code.

How to find the values on another phone:

- **Logical channels (`mux_channels`)**: `gsm0710muxd` creates one pty per
  DLC.  Copy the channel table from the phone's stock `gsm0710muxd` or from
  the `/dev/radio` names rild opens.  On this phone they are
  `pttycmd*`/`atci*` with the DLCs in `ccci.conf`'s platform default.
- **Partition map (`fsd_partitions`, `fsd_md_suffixes`,
  `fsd_startup_dirs`)**: read the phone's `fstab*` and `init*.rc`.  The
  drive letters `Z:`, `X:` and `Y:` are mounted at `/data/nvram/md`,
  `/protect_f/md` and `/protect_s/md`; the suffix table has one entry per MD
  index (empty for MD1, `2`, `3`).  Check the actual NVRAM directory names.
- **NVRAM records (`nvram_md_type_lid`, `nvram_sbp_path`)**: the modem type
  and SBP records are NVRAM LIDs.  On this phone LID 19 is `MD_Type` (four
  bytes) and the SBP record is looked up by the path
  `/data/nvram/APCFG/APRDCL/MD_SBP`.  On another phone reproduce the table
  from its NVRAM layout or `libnvram` tooling; do not copy values from
  another device.
- **Modem enable**: `ro.mtk_enable_md1=1` on this phone (`device.mk`);
  `muxreport` follows the property at run time.
- **Port name table**: the full table embedded in the stock `muxreport` is
  not committed.  `BoardConfig.mk` names the stock binary as
  `MTKOSS_ccci_MUXREPORT`; `tools/ccci-port-table.py` regenerates the header
  at build time.
