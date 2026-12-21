# SPDX-License-Identifier: Apache-2.0
# components/drvb — open replacement for lib/libmtk_drvb.so

`libmtk_drvb.so` is the closed MediaTek "DRVB" driver-binding check
library of the MT6735/MT6737 Android 6 firmware: an obfuscated
challenge/response check that the stock framework (statically linked
into `ccci_mdinit` and friends) runs at boot, and that 28 stock files
link through `DT_NEEDED`.  After `components/mmclean`'s OMX drop, 21 of
those users still ship on Android 11, so the library cannot be deleted;
this component replaces it with an open implementation that has the
same 42 exported symbols and the same observable behaviour.

* `SPEC.md` — the decoded algorithm, with stock addresses and kernel
  file:line evidence for every claim, and the list of unknowns.
* `src/libmtk_drvb.c` — the replacement, written from the spec.
* `tests/run.sh` — the differential test: stock blob vs open
  replacement on the same synthetic inputs under `run32`, comparing
  return values, frame bytes, emulated file/property traffic and log
  lines, plus an independent Python model of the algorithm as a second
  assertion layer.  Exits non-zero on any difference.
* `AUDIT.md` — every answer the emulated kernel gives, checked against
  the kernel source.
* `NOTES.md` — verdict, build, test, risks, rollback.

## Layout

```
component.mk          MTKOSS_drvb_PACKAGES / MTKOSS_drvb_REPLACES
Android.mk            module libmtk_drvb (shared library)
src/libmtk_drvb.c     the replacement
tests/run.sh          build + differential test entry point
tests/probe.c         one-call-per-process probe (dlopen + dlsym)
tests/seq.c           multi-call sequencing test (cache/marker state)
tests/drvb_shim.c     LD_PRELOAD emulated kernel (devinfo, dbg4, property)
tests/drvb_spy.c      LD_PRELOAD spy used to capture a real frame
tests/compare.py     case matrix, model assertions, comparison
```

## Building and testing (host, no phone)

```
export MTKOSS_SYSROOT=<root containing the phone system/>   # phone system tree
export RUN32=<tools/emu run32>
export ARMCC=<tools/emu armcc>
tests/run.sh /tmp/drvb-test      # builds and runs the whole comparison
```

`tests/run.sh` needs the stock blob at
`$MTKOSS_SYSROOT/system/lib/libmtk_drvb.so` and exits non-zero on any
difference.  See `NOTES.md` for what is compared, what is only read in
the disassembly, and what is unknown.

## Android 11 build

List `drvb` in `MTKOSS_COMPONENTS` (see `docs/ARCHITECTURE.md`); the
device then installs the open `libmtk_drvb` instead of the stock
`lib/libmtk_drvb.so`.  The module links only `liblog` and `libcutils`.
