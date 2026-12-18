# stubs

Stub replacements for the three MediaTek libraries that other binaries in the
image still import but that cannot do useful work without closed services:

- `lib/libaed.so` — Android Exception Dump (12 imported symbols);
- `lib/libmrdump.so` — MRDUMP panic-dump client (2 imported symbols, only
  libaed imports them);
- `lib/libperfservicenative.so` — PerfService binder client (9 imported
  symbols in the image; the stub exports 10, including the unimported
  `PerfServiceNative_userReg`).

They return the values the stock getters return for a missing dump/AED
backend, answer "no dump", return successful no-op statuses, and never speak
to binder, write a crash dump, or touch a kernel node. `REMOVED.md` is the
evidence list of stock daemons (and their init lines, properties, devices and
sockets) that a port can drop because they do nothing on this image.

- `SPEC.md` — merged specification of the three libraries, kernel evidence,
  deliberate differences, emulated-kernel answers and unknowns.
- `CONFIG.md` — the `stubs.conf` keys, defaults and the build/test-time symbol
  extractor.
- `libaed/aed.c`, `libmrdump/mrdump.c`, `perfservicenative/perfservicenative.c`
  — the replacements.
- `Android.mk`, `component.mk` — the three 32-bit vendor shared libraries and
  their `PACKAGES`/`REPLACES` metadata.
- `tests/` — differential tests: `run.sh <outdir>` builds everything, checks
  the emulated kernel's answers, compares stock and stub behaviour, verifies
  the imported symbol sets and the dead-daemon claims, and exits non-zero on
  any difference.
- `REMOVED.md` — what refers to each stock daemon that can be dropped.

Kernel ABI values and platform defaults are in
`platform/mt6735-k3.18/stubs_kernel.h`; the reference phone's run-time values
(`stubs.conf`) and test fixtures are in `devices/ctyon-ct07/stubs/`. The
imported-symbol table exists only in the phone's own binaries and is generated
at test time by `tools/stubs-extract.py` from `$MTKOSS_SYSROOT`; no vendor
table or stock-run trace is committed.

## Enable

Add `stubs` to the device's `MTKOSS_COMPONENTS`; the build installs the three
libraries from `component.mk` and marks the stock `lib/libaed.so`,
`lib/libmrdump.so` and `lib/libperfservicenative.so` as replaced:

```make
# device.mk
MTKOSS_PLATFORM   := mt6737t
MTKOSS_COMPONENTS += stubs
MTKOSS_CONFIG     := $(LOCAL_PATH)/mtkoss   # or use MTKOSS_DEVICE
include hardware/mtk-oss/mtk-oss.mk
```

`component.mk` supplies `MTKOSS_stubs_PACKAGES` (`libaed libmrdump
libperfservicenative`) and `MTKOSS_stubs_REPLACES`
(`lib/libaed.so lib/libmrdump.so lib/libperfservicenative.so`); it has no
component dependency. A phone needs no `BoardConfig.mk` variable for the
symbol extractor; point `MTKOSS_SYSROOT` at its system tree for the tests.
Run-time keys (`aee_mode`, `aee_customer_built`) are in `stubs.conf` with the
platform defaults in `stubs_kernel.h`; the reference phone needs no override.
To drop the dead daemons in `REMOVED.md`, apply the init/proprietary-file
removals described there; they are not built by this component.

## Test

```sh
export MTKOSS_TREE=/path/to/android11-tree
export MTKOSS_OUT=/path/to/out
export MTKOSS_SYSROOT=/path/to/phone-root
export MTKOSS_PLATFORM=mt6737t
source tools/emu/env.sh
components/stubs/tests/run.sh /tmp/stubs-test
```

`tests/run.sh <outdir>` writes every build, fixture and trace under `<outdir>`
and exits non-zero on any difference. It builds the emulator, probes and a
no-configuration `libaed.so`, renders the device fixtures from the platform
header, extracts the imported symbols from the stock system tree, checks the
emulator answers against the kernel ABI, runs the stock and stub libaed (same
SYM/CALL/RET lines and getter values), checks the `libmrdump`/PerfService
symbol sets and return values, checks `getPackName` through `strlen`, verifies
that `stubs.conf` overrides the defaults, and proves the five dead daemons in
`REMOVED.md` make no kernel write or ioctl.

## Known differences and unknowns

- `libaed` writes no crash report or debuggerd dump, logs one line per ignored
  report call to stderr instead of Android logging, and reads its two getter
  values from `stubs.conf` with the stock-measured defaults; see `SPEC.md` §6.
- `libmrdump` opens no sysfs attribute or expdb partition and reports no dump;
  `libperfservicenative` speaks no binder and returns a static empty string
  from `getPackName` so `libgas`'s `String16(char const*)` cannot fault.
- The stock `libmrdump` crashes in the emulator and the stock
  `libperfservicenative` aborts without binder, so only their symbol sets are
  compared; their on-phone return values and the `getPackName` arguments are
  unknown (`SPEC.md` §4, §8).
- `aee_get_mode` is 4 with `persist.mtk.aee.mode` unset on the reference
  phone; the property and the mapping of other values are unknown.
- The dead daemons are not replaced; `REMOVED.md` lists their init lines,
  properties, devices and sockets, and what stays running without them.
