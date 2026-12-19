# CCCI modem-control replacement

Open-source replacements for the MediaTek CCCI modem-control pieces: modem
start/stop (`muxreport`, `md_ctrl`), the modem monitor (`ccci_mdinit`), the
modem file-system proxy (`ccci_fsd`), the GSM 07.10 multiplexer
(`gsm0710muxd`), and the helper library (`libccci_util`).  `SPEC.md` records
the contract and the evidence; `platform/mt6735-k3.18/ccci*.h` holds the
kernel ABI and framework names; `devices/ctyon-ct07/ccci/` holds one phone's
`ccci.conf` and README.  Per-phone values are read at run time with
`mtkoss_config_load("ccci")`; `CONFIG.md` documents every key.

## How to enable

Add `ccci` to `MTKOSS_COMPONENTS` in the device configuration, for example:

```make
MTKOSS_COMPONENTS += ccci
```

The component requires the `nvram` component (`MTKOSS_ccci_REQUIRES := nvram`)
because `ccci_mdinit` links `libnvram`; list `nvram` too.  The `nvram`
component is the open replacement for that library.  `ccci_mdinit` also links
the stock libraries `libaed` and `libhardware_legacy`, which have no open
replacement in this tree.

`components/ccci/component.mk` tells `mtk-oss.mk` which modules are installed
and which stock files they replace:

```make
MTKOSS_ccci_PACKAGES  := ccci_fsd ccci_mdinit muxreport md_ctrl gsm0710muxd libccci_util
MTKOSS_ccci_REPLACES  := bin/ccci_fsd bin/ccci_mdinit bin/muxreport bin/md_ctrl bin/gsm0710muxd lib/libccci_util.so
```

The modules install as the stock paths (`/system/bin/ccci_fsd`,
`ccci_mdinit`, `muxreport`, `md_ctrl`, `gsm0710muxd`, and
`/system/lib/libccci_util.so`); the existing init rc files start them
unchanged.  `ccci_fsd`, `ccci_mdinit` and `gsm0710muxd` link the static
`libmtkoss_config`; `ccci_mdinit` and `libccci_util` stay 32-bit because the
stock 32-bit daemons and libraries they bind to are 32-bit only on the target
userspace.  The other three executables build for the platform's default
ABI.

The device ships `/vendor/etc/mtkoss/ccci.conf`.  On the reference phone
`devices/ctyon-ct07/ccci/ccci.conf` overrides only `nvram_sbp_path`; all other
keys use the platform defaults.  See `CONFIG.md` for the full key list, their
types, defaults, meanings and how to find each value.

The stock `muxreport` binary carries the port-name table, which is vendor
data and is never committed.  In `BoardConfig.mk` the device names that file:

```make
MTKOSS_ccci_MUXREPORT := /path/to/stock/system/bin/muxreport
```

At build time `tools/ccci-port-table.py` reads that file and generates the
header under the build intermediates directory.  (For the emulation tests,
`MTKOSS_SYSROOT/system/bin/muxreport` is used when the variable is unset.)

## How to test

Set up the emulation environment as described in `tools/emu/README.md`, then:

```sh
export MTKOSS_TREE=/path/to/android-11-tree \
       MTKOSS_OUT=/path/to/tree/out \
       MTKOSS_SYSROOT=/path/to/phone-root \
       MTKOSS_PLATFORM=mt6737t
source tools/emu/env.sh
components/ccci/tests/run.sh /tmp/ccci-tests
```

The runner builds all six modules and their test shims, installs the device's
`devices/${MTKOSS_DEVICE}/ccci/*.conf` into a test configuration directory and
compiles its path in with `-DMTKOSS_CONFIG_DIR`, runs each stock binary against
its replacement on the same scripted input, compares every observable result,
and checks the emulated kernel's answers against the ABI.  A final suite runs
the configuration-consuming daemons with no `ccci.conf` at all and checks
that the platform defaults reproduce the reference phone's behaviour and that
the documented `nvram_sbp_path` difference is the only one.  It exits non-zero
on any difference.

## Known differences and unknowns

The deliberate differences (safety and data-integrity choices) are listed in
`SPEC.md` under "Deliberate differences".  The main open items are the
undecoded 2 s `check_to_restart_md` timer and SBP record interpretation in
`ccci_mdinit`, the undocumented find-record/disk-info/OTP reply layouts in
`ccci_fsd`, the real-modem framing compatibility and advanced mode in
`gsm0710muxd`, and the pmsg log backend in `libccci_util`.  Nothing here has
been run on a real phone yet; the tests prove equivalence in emulation only.

`NOTES.md` is the state of each blob and how to go back to the stock one,
`NOTES-mdboot.md` is the investigation of the modem that asserted with an
earlier build of this component, and `AUDIT-mdboot.md` is the audit of the
emulated-kernel answers those runs depend on.
