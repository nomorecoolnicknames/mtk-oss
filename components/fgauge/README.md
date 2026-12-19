# fgauge

Open replacement for MediaTek's userspace fuel-gauge daemon pair
(`fuelgauged` and `lib/libfgauge.so`) on MT6735/MT6737 phones with the 3.18
kernel.

On a kernel built without `CONFIG_MTK_HAFG_20`, the `NETLINK_FGD` socket the
library needs does not exist: `socket(AF_NETLINK, SOCK_DGRAM, 26)` fails with
`EPROTONOSUPPORT`, the stock library logs the error and blocks, and the
kernel's own software gauge already publishes battery capacity. The component
therefore ships a `fuelgauged` that logs why it has nothing to do and exits 0.
`lib/libfgauge.so` is not reimplemented; the recommended change is to delete
both blobs and the init service with `patches/0001-drop-fuelgauged.patch`.
If the service stays, mark it `oneshot` in the device init script: init restarts
an exited service every 5 s otherwise.

- `SPEC.md` — merged specification, kernel evidence, deliberate differences
  and mental model of the emulated kernel.
- `CONFIG.md` — every per-phone `fgauge.conf` key (type, default, meaning and
  how to find its value on a phone) and the `MTKOSS_fgauge_STOCK_LIB` build
  variable.
- `fuelgauged.c` — the no-op replacement daemon.
- `Android.mk` — builds `fuelgauged` against `$(MTKOSS_PLATFORM_DIR)` and
  links the static `libmtkoss_config` library; modules are installed only
  when the device lists `fgauge` in `MTKOSS_COMPONENTS`.
- `component.mk` — declares the `fuelgauged` package, the stock
  `bin/fuelgauged` it replaces, and its (empty) component requirements.
- `tests/` — differential test: `run.sh <outdir>` builds everything, checks
  the emulated kernel's answers against the kernel ABI, runs the stock library
  (through the same dlopen/setup call the stock daemon makes), the stock daemon
  and the replacement, and exits non-zero on any difference. It also runs the
  replacement with no configuration file to check the platform defaults.

Kernel ABI values and platform defaults are in
`platform/mt6735-k3.18/fgauge_kernel.h`; the reference phone's run-time values
(`fgauge.conf`) and test fixture are in `devices/ctyon-ct07/fgauge/`. The
stock library's exported symbol table is extracted from the phone's own
`system/lib/libfgauge.so` by `tools/fgauge-extract.py` at build/test time; a
device names that file in `BoardConfig.mk` as `MTKOSS_fgauge_STOCK_LIB` (tests
fall back to `$MTKOSS_SYSROOT`), and no vendor data is stored here.

## Enable

Add `fgauge` to the device's `MTKOSS_COMPONENTS`; the modules and
configuration are handled by the CAF-style build:

```make
# device.mk
MTKOSS_PLATFORM   := mt6737t
MTKOSS_COMPONENTS += fgauge
MTKOSS_CONFIG     := $(LOCAL_PATH)/mtkoss   # or use MTKOSS_DEVICE
include hardware/mtk-oss/mtk-oss.mk

# BoardConfig.mk
MTKOSS_fgauge_STOCK_LIB := path/to/extracted/system/lib/libfgauge.so
```

`mtk-oss.mk` adds `MTKOSS_fgauge_PACKAGES` (`fuelgauged`) to
`PRODUCT_PACKAGES`, copies `mtkoss/fgauge/*.conf` to
`/vendor/etc/mtkoss/fgauge.conf`, and puts the stock `bin/fuelgauged` in
`MTKOSS_REPLACED_FILES`. A missing configuration file or key gives the
platform defaults from `platform/mt6735-k3.18/fgauge_kernel.h`; a phone lists
only keys that differ (see `CONFIG.md`). If the stock init service and blobs
are kept, the replacement daemon prevents it from blocking on the absent
kernel socket. To remove the pair instead, apply
`patches/0001-drop-fuelgauged.patch` to the device tree and remove `fgauge`
from `MTKOSS_COMPONENTS`. `lib/libfgauge.so` has no open replacement and is
deleted by that patch.

## Test

```sh
export MTKOSS_TREE=/path/to/android11-tree
export MTKOSS_OUT=/path/to/out
export MTKOSS_SYSROOT=/path/to/phone-root
export MTKOSS_PLATFORM=mt6737t
source tools/emu/env.sh
components/fgauge/tests/run.sh /tmp/fgauge-test
```

`tests/run.sh <outdir>` writes all builds, fixtures and traces under
`<outdir>` and exits non-zero on any failure. The test builds the replacement
with `-DMTKOSS_CONFIG_DIR=<outdir>/config` after installing
`devices/${MTKOSS_DEVICE}/fgauge/*.conf` there, and builds a second copy
pointed at an empty directory to test the platform defaults with no
configuration file. The emulated kernel models `/dev/kmsg` writable and
`NETLINK_FGD` unregistered, and the test checks those answers against the
kernel source (`net/netlink/af_netlink.c:614-638`, `drivers/char/mem.c:842`,
`kernel/printk/printk.c:659-706`,
`drivers/power/mediatek/battery_meter_fg_20.c:3078,3105,3205-3206`).

## Known differences and unknowns

- The replacement does not load `libfgauge.so`, open `/dev/kmsg`, create a
  netlink socket or wait for the kernel; it logs one line through logcat and
  exits 0. The stock pair fails `socket()` with `EPROTONOSUPPORT` and blocks.
  This is deliberate (`SPEC.md`, "Deliberate differences").
- `libfgauge.so` is not replaced; it is meant to be deleted with the daemon.
- A phone whose kernel sets `CONFIG_MTK_HAFG_20=y` has a live netlink interface
  and must not use this no-op replacement; set `has_netlink_fgd = true` (and
  `has_daemon_attrs = true`) in its `fgauge.conf` and the replacement logs an
  error and exits non-zero (`SPEC.md` §3 and the device README for how to check
  that phone).
- The platform default for `kmsg_writable` is `false` (the kernel creates
  `/dev/kmsg` 0644 root:root); the reference phone sets `kmsg_writable = true`
  because its init script chmods the node. The difference is shown by the
  no-configuration test and documented in `CONFIG.md`.
- No real phone was attached; equivalence is proven in the emulated kernel
  only. The exact stock algorithm and profile payload are not needed and not
  observable on a kernel without HAFG_20.
