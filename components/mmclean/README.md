# mmclean: verdicts for the closed multimedia leftovers

This component decides what happens to the closed MediaTek multimedia files
that the open image does not replace with code: the OMX stack, the software
video decoders, the JPEG pipes, the picture-quality and display helpers, the
mobile-TV leftovers and the Widevine L3 libraries.  For most of them the
answer is *delete* — nothing in the Android 11 image loads them once the
device tree stops advertising them — and this component carries the proof.

What it contains:

- `src/matv_cust.c` + `Android.mk` — the one module it builds: an open,
  empty `libmatv_cust.so`.  The stock library's 43 exports have no importer
  anywhere in the tree and the kernel has no MATV driver, so the stub only
  keeps the `DT_NEEDED` entry of the closed `libcamdrv.so` resolving.
- `SPEC.md` — the loading chains with the evidence behind every claim
  (AOSP file:line, kernel file:line, device-tree file:line, blob symbol or
  string), the software-decoder proof for the `*_sa.ca7*` libraries, the
  AOSP Codec2 coverage table and the formats that would be lost.
- `REMOVED.md` — the exact device-tree changes that drop each group, and
  what must stay.
- `NOTES.md` — the verdict for every blob of the stream, what was compared,
  what was only read, the unknowns, the risks on the first boot and how to
  go back to the stock files.
- `AUDIT.md` — every check in `tests/run.sh` mapped to the source line it
  verifies.  These tests emulate no kernel; each kernel claim is checked
  directly against the kernel source.
- `tests/run.sh` — rebuilds the loader graph of the stock system tree
  (`DT_NEEDED` edges, `dlopen` string edges, `mtk_omx_core.cfg` edges, init
  rc service roots), applies the removals `REMOVED.md` describes and checks
  every verdict in `tests/expected.tsv` against the computed graph, plus the
  static claims (OMX chain, software decoders, C2 coverage, MATV absence,
  Widevine loader, dead daemons, open hwc/gralloc independence) and an
  executed differential load test of the stub under `qemu-arm`
  (`dlopen("libcamdrv.so")` fails without `libmatv_cust.so`, loads with the
  open stub in its place).  Exits non-zero on any failed check.

## Enable

```make
# device.mk
MTKOSS_COMPONENTS += mmclean
# optional, each gate needs the REMOVED.md changes of its section:
MTKOSS_MMCLEAN_DROP_OMX     := 1   # OMX stack + what only it loads
MTKOSS_MMCLEAN_DROP_DAEMONS := 1   # bin/matv, bin/mmp
MTKOSS_MMCLEAN_DROP_WVDRM   := 1   # Widevine L3 (nothing loads it on A11)
MTKOSS_MMCLEAN_DROP_GUIEXT  := 1   # needs DROP_OMX and the open hwc
include hardware/mtk-oss/mtk-oss.mk
```

`component.mk` then marks the files of each enabled group in
`MTKOSS_REPLACED_FILES` so the vendor makefile leaves them out.  The gates
are deliberately separate: dropping the OMX stack changes what formats the
phone plays (SPEC.md section 4), and dropping Widevine is the owner's call.

## Test

```sh
components/mmclean/tests/run.sh /tmp/mmclean-test
# override the trees for another phone:
#   MMCLEAN_SYSROOT=... MMCLEAN_A11=... MMCLEAN_KERNEL=... \
#   MMCLEAN_DEVICE=... MMCLEAN_MTKOSS=... components/mmclean/tests/run.sh <outdir>
```

The defaults are the CT07 machine paths.  The test reads the stock tree,
the Android 11 source, the kernel source and the device tree; it writes
nothing outside `<outdir>` and commits nothing from the stock runs.
