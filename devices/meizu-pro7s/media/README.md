# Meizu Pro 7s media configuration

Platform headers: `platform/mt6757-k4.4/media_m4u.h`, `media_bwc.h`,
`media_defaults.h` (kernel citations in each header).

Status: **partly ported**. The platform headers are done and the component
source compiles for MT6757 (the M4U port constant export is behind
`MEDIA_M4U_EXPORT_PORT_CONSTANTS`, which the MT6757 header does not define
because the Pro 7s stock `libm4u.so` exports no `M4U_PORT_*` dynamic
symbols). The vendor/lib search path is added to the extractor, run.sh and
Android.mk.

Missing before this component can be enabled on the Pro 7s:

1. **BWC profile table extraction.** The Pro 7s stock `libbwc.so` has 18
   `BWCPT_*` profiles (the MT6735 library has 16; the Pro 7s adds
   `BWCPT_VIDEO_PLAYBACK_HIGH_FPS` and
   `BWCPT_VIDEO_PLAYBACK_HIGH_RESOLUTION`). Its static initializer makes 36
   `BWCProfile` constructor calls (the MT6735 library makes 32), the
   constructor mangles with `const char*`
   (`_ZN10BWCProfileC1EiPKciS1_` vs `_ZN10BWCProfileC1EiPciS0_`), and the
   `profileSetting` array is 288 bytes (vs 256). `tools/media-extract.py`
   accepts both constructor symbol names but its init-function emulation
   does not yet reproduce the Pro 7s call pattern.

2. **Differential test.** `components/media/tests/run.sh` has not been run
   against the Pro 7s stock blobs.

3. **EMI scenario names.** The Pro 7s stock library uses `CON_SCE_NORMAL`,
   `CON_SCE_VP`, `CON_SCE_VR` where the MT6735 library uses `CON_SCE_NORMAL`,
   `CON_SCE_VPWFD`, `CON_SCE_VSS`.

Key kernel ABI differences (all cited in the platform headers):

- M4U port enum: 71 ports (MT6757) vs 48 (MT6735); ioctl numbers unchanged.
- SMI_BWC_SCEN enum: 18 scenarios vs 14; values shift from VR_SLOW on.
- DDR type strings: `LPDDR3_1866`/`LPDDR4_2667` vs `LPDDR3_1600`/`LPDDR2_1066`.
- MMDVFS_SCEN_COUNT: 24 vs 20.
- BWC_MONITOR constants (`0x7e9000`, `0xdd7c00`): same on both platforms.
