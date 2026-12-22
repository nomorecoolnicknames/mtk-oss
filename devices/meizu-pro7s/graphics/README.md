# Meizu Pro 7s graphics configuration

Platform headers: `platform/mt6757-k4.4/graphics_ion.h`, `graphics_ged.h`,
`graphics_fb.h`, `graphics_defaults.h`, `graphics_memtrack.h`,
`graphics_ui_ext.h`, `graphics_gpu_aux.h`, plus the marker file
`graphics-no-memtrack-hal` (kernel citations in each header).

Status: **partly ported**. `components/graphics/tests/run.sh` runs against
the Pro 7s stock blobs. Passing differential tests: ION (emulator contract
and libion_mtk api), libged, libui_ext, libgpu_aux. memtrack: the Pro 7s
stock image has no memtrack HAL module at all; the test proves the absence
instead of comparing. Not matching yet: **gralloc** — the Pro 7s stock
`gralloc.mt6757.so` is a newer generation than the CT07 one (ashmem
shared-attribute region per handle, secure HWC heap allocations, different
handle layout and allocation size rules), so every gralloc scenario still
differs. Evidence and what would settle it:
`components/graphics/NOTES.md` ("gralloc on the Pro 7s"). The component is
not enabled for the Pro 7s until gralloc matches.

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
