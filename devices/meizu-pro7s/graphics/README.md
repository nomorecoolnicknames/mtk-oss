# Meizu Pro 7s graphics configuration

Platform headers: `platform/mt6757-k4.4/graphics_ion.h`, `graphics_ged.h`,
`graphics_fb.h`, `graphics_defaults.h`, `graphics_memtrack.h` (kernel
citations in each header).

Status: **partly ported**. The platform headers are done. Missing before
this component can be enabled on the Pro 7s:

1. **gralloc half-plane registers.** The MT6757 display engine has
   different register layouts than the MT6735; the gralloc source needs
   the MT6757 values cited from the kernel.

2. **Component source changes.** The gralloc, libged, libion_mtk,
   memtrack, gralloc_extra, ui_ext and gpu_aux sources have not been
   checked against the MT6757 kernel ABI.

3. **Differential test.** `components/graphics/tests/run.sh` has not been
   run against the Pro 7s stock blobs.

Key kernel ABI differences (all cited in the platform headers):

- ION: same ioctls and struct layouts; MT6757 adds heap types 12
  (MULTIMEDIA_FOR_CAMERA), 13 (MULTIMEDIA_SEC), 14 (MULTIMEDIA_MAP_MVA)
  at `mtk_ion.h:22-24`.
- GED: same device path (/proc/ged), magic and struct; MT6757 adds
  `GED_BRIDGE_COMMAND_EVENT_NOTIFY` (id 9) at `ged_bridge.h:58`.
- Mali: Pro 7s uses r12p1 (`CONFIG_MTK_GPU_VERSION="mali midgard r12p1"`
  in `tk6757_66_n1_defconfig`) vs CT07 r7p0; device name "mali",
  `/dev/mali0`, debugfs paths and gpu_memory format unchanged.
- Panel: Pro 7s main panel is 1080x1920 (LCM name "d53g_fhd_dsi_cmd_sec
  rm67162_hvga_vdo_m1791" in the stock boot DTB) vs CT07 240x320.
