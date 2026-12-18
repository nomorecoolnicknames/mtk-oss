# Architecture

The layout follows the CAF model: one implementation per hardware block, shared by every phone of
a platform; phones differ only in configuration files and a few build flags.

## 1. Component (`components/<name>`)

The behaviour: protocols, state machines, file formats, the order of operations. It knows nothing
about a particular phone and is built once per platform. Each component has:

- `Android.mk`: its modules, named after `TARGET_BOARD_PLATFORM` where the stock name is;
- `component.mk`: the packages it installs, the stock files it replaces, the components it needs;
- `SPEC.md`, `README.md` and `tests/run.sh` (differential tests against the stock binary).

## 2. Platform (`platform/<family>-k<kernel>`)

The kernel ABI of one SoC family on one vendor kernel line: device node names, ioctl numbers,
structure layouts, sysfs attributes and what they print, and the defaults every phone of the family
shares. Each value cites the kernel source line it comes from. `platform/platforms.mk` maps
`TARGET_BOARD_PLATFORM` to a family; the build adds the selected directory to the include path as
`MTKOSS_PLATFORM_DIR`. Example: `platform/mt6735-k3.18` serves MT6735, MT6735M, MT6737, MT6737M
and MT6737T.

## 3. Device (`devices/<vendor>-<device>`)

What one phone changes, as run-time configuration: `<component>/<name>.conf` files installed to
`/vendor/etc/mtkoss/` and read with `common/config` (`key = value`). A key that is not set gives
the platform default, so a phone only lists what differs. Data that exists only inside the phone's
own stock binaries (NVRAM defaults, calibration tables) is extracted at build time by the scripts
in `tools/`, from a path the device gives in `BoardConfig.mk`; it is never committed.

A device tree can keep its configuration in its own repository (`MTKOSS_CONFIG`); `devices/` holds
the phones the tests run against.

## Using it in a device tree

    # BoardConfig.mk
    MTKOSS_KERNEL_VERSION := 3.18      # optional; 3.18 is the default
    MTKOSS_BUILD_COMPONENTS := lights sensors nvram ccci connectivity
    MTKOSS_SYSROOT := device/<vendor>/<phone>/mtkoss-sysroot   # system/ -> the stock blobs

    # device.mk
    MTKOSS_PLATFORM   := mt6737t
    MTKOSS_COMPONENTS := lights sensors nvram ccci connectivity
    MTKOSS_CONFIG     := $(LOCAL_PATH)/mtkoss
    include hardware/mtk-oss/mtk-oss.mk

`mtk-oss.mk` adds the packages, copies the configuration, checks dependencies between components
and sets `MTKOSS_REPLACED_FILES`, the stock files the vendor makefile should leave out. Components
not listed stay stock, so a port can switch them over one at a time.

`MTKOSS_BUILD_COMPONENTS` should repeat `MTKOSS_COMPONENTS`. Without it every component defines its
modules, and those that share a name with a stock prebuilt in the vendor tree (`mtk-ril`, for
example) collide. `MTKOSS_SYSROOT` is where the build-time extractors find the stock binaries that
hold data no source has: NVRAM defaults, chip-id tables and the like. A symlink to the vendor
tree's `proprietary/` directory is enough.

The extractors need only `python3` and its standard library; the decoder and ELF reader are in
`tools/`. When an extractor fails the build stops with its error.

## Adding another platform

Add the SoC to `platform/platforms.mk`, create `platform/<family>-k<kernel>/` with the kernel ABI
of that family (citing its kernel source), and run each component's tests against that phone's
stock binaries (`tools/emu`). Components should not need changes; when one does, the difference
belongs in the platform headers, not in `#ifdef`s on the SoC name.
