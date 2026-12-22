# media

Open replacements for the closed MediaTek media libraries `libm4u.so` and
`libbwc.so` on MT6735/MT6737 phones with the 3.18 or the 4.9 kernel
(CT07, Meizu M5c) and on MT6757 phones with the 4.4 kernel (Meizu Pro 7s):

- `src/m4u.cpp` + `src/m4u.h` — `libm4u.so`: the `MTKM4UDrv` C++ class, the
  exported `M4U_PORT_*` constants and the `/proc/m4u` ioctl wrapper;
- `src/bwc.cpp` — `libbwc.so`: the bandwidth-control C++ API, the SMI/EMI
  sysfs writes, the stock profile tables and the `mmdvfs_query`/`mmdvfs_set`
  parser.

One source builds for all of them: the stock ABI differences are behind
capability macros in the platform headers (`platform/*/media_*.h`). SPEC.md part 8
covers the 4.9 kernel, where the stock `libbwc.so` speaks an older ABI; part 7 lists them with the stock
addresses and audits the MT6757 MMDVFS v2 kernel model of the test emulator.
The differential test passes against the stock blobs of all three phones, for the
64-bit libraries too where the phone has them (M5c, Pro 7s; SPEC.md part 9).

`SPEC.md` has the merged description of both blobs: interfaces, structures,
kernel evidence, deliberate differences, emulated kernel answers and open
questions. Kernel ABI values live in `media_m4u.h` and `media_bwc.h` of the
platform directory; platform defaults are in `media_defaults.h`. Run-time values
are read from `/vendor/etc/mtkoss/media.conf` (`CONFIG.md` lists every key,
its default and how to find it on a phone); the reference phone's values are
in `devices/ctyon-ct07/media/`. The `libbwc.so` profile tables exist only
inside the stock binary and are generated at build or test time by
`tools/media-extract.py` from the file named in `BoardConfig.mk` as
`MTKOSS_media_STOCK_BWC_LIB` (or `$MTKOSS_SYSROOT` in tests). No vendor
table, blob or stock trace is stored in this repository.

The Binder service classes exported by the stock `libbwc.so` (`BWCService`,
`BnBWCService`, `BpBWCService`, `IBWCService`, `BWCClient`, `BWManager`) are
**not implemented**. No media blob in the reference tree imports them; the
replacement covers the C++ API used by the camera, video and composer code.
The partial `libdpframework` replacement from the same stream is not ported.

## Enable

Add `media` to the device's `MTKOSS_COMPONENTS`:

```make
MTKOSS_PLATFORM   := mt6737t
MTKOSS_COMPONENTS += media
include hardware/mtk-oss/mtk-oss.mk
```

`component.mk` supplies `MTKOSS_media_PACKAGES` (`libm4u libbwc`) and
`MTKOSS_media_REPLACES` (both libraries in `lib/` and `lib64/`); it requires no
other component. The modules are built for every architecture of the device. They
are installed in `/vendor` when the device builds against a VNDK
(`BOARD_VNDK_VERSION`), else in `/system`. `libm4u` links `liblog` and `libcutils`; `libbwc` links `liblog` and
the static `libmtkoss_config`. Neither `libm4u` nor `libbwc` exists as a module
in the Android 11 tree (checked `Android.mk` and `Android.bp`), so no
conditional module guard is needed.

In `BoardConfig.mk` name the phone's stock bandwidth-control library for the
build-time table extraction (if unset, `MTKOSS_SYSROOT/system/lib/libbwc.so`
is used). It is always the 32-bit file, also for the 64-bit build; both hold the
same tables:

```make
MTKOSS_media_STOCK_BWC_LIB := $(LOCAL_PATH)/proprietary/system/lib/libbwc.so
```

Put per-phone overrides in `$(MTKOSS_CONFIG)/media/media.conf` (see
`CONFIG.md`; the reference phone uses the platform defaults, so its file only
has comments). Modules are skipped quietly when no stock `libbwc.so` path is
named and `MTKOSS_SYSROOT` is unset.

## Test

```sh
export MTKOSS_TREE=/path/to/android11-tree
export MTKOSS_OUT=/path/to/out
export MTKOSS_SYSROOT=/path/to/phone-root
export MTKOSS_PLATFORM=mt6737t
source tools/emu/env.sh
components/media/tests/run.sh /tmp/media-test
```

When the phone has 64-bit stock libraries the whole suite runs a second time for
them, in `<outdir>/arm64`; this needs the AArch64 crt objects (`tools/emu/armcc64`).

`tests/run.sh <outdir>` builds everything first (the extracted profile table,
the replacements with and without configuration, the emulated kernel shim, the
test drivers and the ABI probe), checks the emulator's answers against the
kernel ABI, runs the stock `libm4u.so`/`libbwc.so` and the replacements on the
same inputs over the emulated `/proc/m4u`, `/dev/MTK_SMI`, sysfs and property
world, and exits non-zero on any difference in return values, output or syscall
trace. The replacement is compiled with `-DMTKOSS_CONFIG_DIR=<test dir>`, and
`tests/build.sh` installs `devices/${MTKOSS_DEVICE}/media/*.conf` there. A
no-configuration build is checked against the stock normal run, and an override
configuration checks that both keys take effect. Logs and traces stay under
`<outdir>`.

## Known differences and unknowns

- No deliberate behaviour differences in the implemented C++ API: the tested
  calls, returns, ioctls and sysfs traffic match the stock binaries.
- The stock `libbwc.so` Binder service classes are not implemented; whether
  any non-linked runtime lookup uses that service is unknown (no blob in the
  reference tree imports the classes).
- Everything is tested in emulation. On a real phone the MMDVFS answers depend
  on whether `is_vcorefs_can_work()` is true (DRAM frequency-hopping register
  bit) and the DDR type string depends on the DRAM strap; both are unknown
  until read on a booted phone. The tests exercise both real DDR strings and
  several non-kernel strings. Property values (`mtk.m4u.mau.enable`) are
  test-world controls.
- The emulator returns a synthetic MVA for `ALLOC_MVA`; the replacement never
  invents one and always uses the kernel's returned value. Hardware register
  programming (`CONFIG_PORT`, `CONFIG_PORT_ARRAY`, monitor, power) is not
  modelled; only ioctl arguments and returns are compared. Failure injections
  (`EMU_*`) are test-only and their errno values are not claims about hardware.
- The 64-bit stock libraries differ in three details without a caller
  (SPEC.md part 9). The reference phone has not been
  booted with the replacements; wrong MVA/cache/SMI state could affect camera,
  video or display, so deploy one library at a time keeping the other stock.
