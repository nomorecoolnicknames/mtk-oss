# nvram

Open-source replacement for the MediaTek NVRAM stack: `libcustom_nvram`,
`libnvram`, `libnvram_platform`, `libnvram_sec`, `libnvram_daemon_callback`,
`nvram_daemon`, `libnvramagentclient` and `nvram_agent_binder`.  `nvram_daemon`
links the stock `libfile_op.so` and `libhwm.so`; neither has an open
replacement yet (their interfaces are described in `SPEC.md`).

## Enable

Add `nvram` to the device's `MTKOSS_COMPONENTS` in `device.mk`; `mtk-oss.mk`
then installs the modules listed in `component.mk` and replaces the stock
files under `system/`.  Build the component for any MT6735/MT6737 platform:
the kernel/framework ABI comes from `$(MTKOSS_PLATFORM_DIR)` (for the mt6735
family, `platform/mt6735-k3.18/nvram_kernel.h` and `nvram_platform.h`).

Per-phone values are read at run time from
`/vendor/etc/mtkoss/nvram.conf` (copied from
`devices/<vendor>-<device>/nvram/nvram.conf` when `MTKOSS_CONFIG` is set), with
the platform defaults documented in `CONFIG.md`.

The record table and default bytes are not in the repository: the build
generates them from the phone's own `system/lib/libcustom_nvram.so` with
`tools/nvram-extract-defaults.py`.  Name that file in `BoardConfig.mk`:

    MTKOSS_nvram_STOCK_LIB := $(LOCAL_PATH)/proprietary/system/lib/libcustom_nvram.so

If the device tree does not already declare `libfile_op` and `libhwm`, set
`NVRAM_LOCAL_PREBUILTS := true` to build them as prebuilts from
`proprietary/lib/`.

## Test

    export MTKOSS_TREE=... MTKOSS_OUT=... MTKOSS_SYSROOT=... MTKOSS_PLATFORM=mt6737t
    source tools/emu/env.sh
    components/nvram/tests/run.sh /tmp/nvram-test

`tests/run.sh <outdir>` builds the replacement and the test drivers with
`-DMTKOSS_CONFIG_DIR=<outdir>/config` and installs
`devices/${MTKOSS_DEVICE}/nvram/*.conf` there, runs the stock binaries and the
replacement over the same emulated kernel, exits non-zero on any difference,
and audits the emulated kernel's answers against the kernel lines cited in the
platform headers.  One test (`run_defaults.sh`) runs with no configuration file
at all and checks the platform defaults against the stock library.  The output
directory holds logs and diffs only; nothing is written into the repository.
A faster output filesystem makes the tests noticeably quicker.

## What is known to differ or is unknown

Deliberate differences (data safety and identity protection) are listed in
`SPEC.md` under "Deliberate differences": existing records are never reset on a
version/checksum/size mismatch, writes are atomic, restore/conversion paths
refuse, and the binder agent refuses writes to identity records.  Unknowns
with what would settle each are in the per-binary sections of `SPEC.md`: the
raw nvram backup-area layout and backup counters, the extent of
`aCheckExistList`, real binder IPC on a phone, the Wi-Fi MAC field offset, and
whether any Java app uses `NvRAMAgent`.
