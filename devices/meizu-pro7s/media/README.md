# Meizu Pro 7s media configuration

Platform headers: `platform/mt6757-k4.4/media_m4u.h`, `media_bwc.h`,
`media_defaults.h` (kernel citations in each header); test expected data in
`platform/mt6757-k4.4/media-answers.expected`, `media-answers.trace.pats`
and `media-ddr-types`.

Status: **ported**. The component compiles for MT6757 without forking (the
stock ABI differences sit behind capability macros in the platform
headers), the 18-profile BWC table is extracted from the Pro 7s stock
`libbwc.so` by `tools/media-extract.py`, and
`components/media/tests/run.sh` passes against the Pro 7s stock blobs
(every driver scenario: stdout, exit status and the full emulated kernel
trace identical between stock and replacement). `media.conf` carries only
comments: every key equals the platform default.

Stock ABI differences found by the differential run, all behind capability
macros (evidence in `components/media/SPEC.md` part 7):

- `BWC::emi_bw_ctrl_set` takes a caller buffer (4 args) and
  `BWC::emi_ddr_type_string_get(char*, int)` exists;
- `BWC::_Profile_Add`/`_Profile_Remove` and the seven `BWC::*_Set`
  wrappers return 0 (stack-canary epilogue) where the MT6735 library
  returns the log/helper result;
- the MMDVFS vararg protocol uses argument types 0-10 with terminator 11
  (MT6735: 0-7, terminator 8) and the library exports the seven MMDVFS v2
  helpers;
- `libm4u.so` adds `m4u_cache_flush_by_range` and exports no `M4U_PORT_*`
  objects (the driver prints the platform header enum values instead);
- the stock libraries call the fortified `__read_chk`/`__write_chk`, which
  the phone's libc implements with an internal tail call that bypasses
  LD_PRELOAD — the test emulator interposes the chk variants.

Key kernel ABI differences (all cited in the platform headers):

- M4U port enum: 71 ports (MT6757) vs 48 (MT6735); ioctl numbers unchanged.
- SMI_BWC_SCEN enum: 18 scenarios vs 14; values shift from VR_SLOW on.
- DDR type strings: `LPDDR3_1866`/`LPDDR4_2667` vs `LPDDR3_1600`/`LPDDR2_1066`.
- MMDVFS_SCEN_COUNT: 24 vs 20; MTK_MMDVFS_CMD is 40 bytes vs 28 and the
  ioctl number encodes the larger struct (0x40284f58 vs 0x401c4f58).
- The MMDVFS driver is the v2 model (mmdvfs_mgr_v2.c, MMDVFS_O1 build):
  LOW_LOW voltage step, GET/CONFIG/STEP_SET command types, concurrency
  check on SET. The test emulator models it with the simplifications
  listed in `components/media/SPEC.md` part 7.
- BWC_MONITOR constants (`0x7e9000`, `0xdd7c00`): same on both platforms.
