# connectivity

Open replacements for the MediaTek connectivity userspace on MT6735/MT6737:

- `wmt_loader` replaces the stock `bin/wmt_loader`: probes the combo chip,
  passes its id to `/dev/wmtdetect`, aliases SOC revision ids to the module
  family and sets `service.wcn.driver.ready`.
- `6620_launcher` replaces the stock `bin/6620_launcher`: configures
  `/dev/stpwmt`, sets the HIF mode and coredump policy, powers the chip on when
  needed, and answers the driver's `srh_patch` command from the firmware
  folder.
- `libbt-vendor.so` replaces the stock `libbt-vendor.so` and folds in the role
  of `libbluetooth_mtk.so`: reads the chip id and NVRAM record, runs the stock
  HCI vendor command script through the generic AOSP Bluetooth HAL, and leaves
  the transport in the HAL.

`SPEC.md` has the full contract and the evidence; `bt/` contains the Bluetooth
core and transport.  Kernel ABI and platform values (nodes, ioctls, property
names, AIDs, chip aliases and patch prefixes) are in
`platform/<family>-k<kernel>/connectivity*.h` (mt6735-k3.18, mt6735-k4.9).  Per-phone configuration is read at
run time from `/vendor/etc/mtkoss/connectivity.conf`; `CONFIG.md` documents
every key, its platform default and the `BoardConfig.mk` variables that name
the stock binaries whose tables are extracted at build time by
`tools/connectivity-extract.py`.  No stock table bytes are committed.

## Enable

The device's component list enables it, and `component.mk` adds the packages,
the stock files it replaces and its dependency on the `nvram` component:

```make
MTKOSS_COMPONENTS := nvram connectivity
include hardware/mtk-oss/mtk-oss.mk
```

`libmtkoss_config` is linked into the launcher; `libbt-vendor` links the
`libnvram` module from the `nvram` component (there is no remaining stock-only
library dependency: `libbluetooth_mtk.so` is folded into `libbt-vendor.so`).

The device's `BoardConfig.mk` names its own copies of the two stock binaries
whose tables cannot be committed:

```make
MTKOSS_connectivity_WMT_LOADER := $(LOCAL_PATH)/proprietary/system/bin/wmt_loader
MTKOSS_connectivity_BT_LIB := $(LOCAL_PATH)/proprietary/system/lib/libbluetooth_mtk.so
```

The device's `connectivity.conf` is copied to `/vendor/etc/mtkoss/` by
`mtk-oss.mk`; missing keys use the platform defaults.  The component installs
`/system/bin/wmt_loader`, `/system/bin/6620_launcher` and
`/system/lib/libbt-vendor.so`, matching the stock paths; no init changes are
required.  `MTKOSS_REPLACED_FILES` lists the stock `bin/wmt_loader`,
`bin/6620_launcher`, `lib/libbt-vendor.so` and `lib/libbluetooth_mtk.so`.

## Test

```sh
export MTKOSS_TREE=/path/to/los18
export MTKOSS_OUT=/path/to/out
export MTKOSS_SYSROOT=/path/to/phone-root
export MTKOSS_PLATFORM=mt6737t
source tools/emu/env.sh
components/connectivity/tests/run.sh /tmp/connectivity-out
```

`tests/run.sh <outdir>` builds everything, compiles the configuration path to
`<outdir>/config` with `-DMTKOSS_CONFIG_DIR`, copies the device's `.conf`
files there, runs the stock binaries and the replacements over the same
scenarios under the `fakewcn` shim, compares every device/property/log/wire
trace, and checks the emulated kernel's answers against the kernel source.  It
exits non-zero on any difference; logs and traces are written under `<outdir>`,
never into the repository.  `CASE=<name>` runs one case (`config_no_file` runs
the launcher with no configuration file and checks the platform defaults match
the reference phone) and `REPEAT=<n>` repeats the racy launcher cases.

## Known differences and unknowns

Deliberate differences with reasons are listed in `SPEC.md` section 36: the
Bluetooth command wait is bounded, the replacement never writes NVRAM or
invents a placeholder BD address, the launcher validates patch sequence and
count before handing them to the kernel, and the loader passes 0 instead of
the stock uninitialised word to `EXT_CHIP_PWR_OFF`.

Known gaps and unknowns: the launcher's combo-chip and UART flows are not
implemented (not used on this platform), `libbluetooth_mtk_pure.so`,
`libfmcust.so`, the GPS engine, `stp_dump3` and Wi-Fi are not replaced (see
`SPEC.md` section 38); real controller statuses/timing, NVRAM permissions,
SELinux rules and the firmware version word still need a booted phone to
confirm.
