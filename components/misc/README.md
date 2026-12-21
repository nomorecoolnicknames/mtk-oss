# misc

Not a daemon replacement: this component **deletes** the closed MediaTek
files that nothing on Android 11 loads or calls, and records the verdict for
every other file of the oss-misc stream that no other component owns.  The
deletions are the `MTKOSS_misc_REPLACES` list in `component.mk`; mtk-oss.mk
hands that list to the vendor makefile, which leaves those blobs out of the
image.  Nothing is installed — `mtkoss_misc` is an empty phony package.

- `NOTES.md` — the verdict for every blob of the stream (replaced / delete /
  replaced by AOSP / partly / still closed) with the evidence, including the
  conditional deletes and their preconditions, which are deliberately *not*
  in `REPLACES`.
- `SPEC.md` — the checks behind each delete verdict (no `NEEDED` entry, no
  dlopen string, no rc service, no framework user), how to re-run them, and
  the decoded behavior of `bin/sn`.
- `rc/init.mtkoss.sn.rc` — the no-binary replacement for `bin/sn`: the init
  write of the phone's own serial (`${ro.serialno}`) to the USB gadget's
  iSerial attribute.  Installed as `init.mtkoss.sn.rc` when the component is
  enabled.
- `tests/run.sh` — re-runs the reference scans against a system tree and
  exits non-zero if a deleted file is still referenced, or if a documented
  precondition stops holding.
- `tests/run_sn.sh` — runs the stock `bin/sn` under `run32` against the
  emulated kernel (`tests/sn_sandbox.c`) in eight scenarios and checks the
  operation log against SPEC.md; also re-checks the static facts the sn
  verdict rests on.  `AUDIT.md` checks the emulated kernel's answers against
  the kernel source.
- `Android.mk`, `component.mk` — the phony package, the rc fragment and the
  delete list.

## Enable

Add `misc` to the device's `MTKOSS_COMPONENTS` in `device.mk`.  The vendor
makefile must filter `MTKOSS_REPLACED_FILES` out of its blob copy list (see
the top of `mtk-oss.mk`); the reference device does this in
`ct07-vendor.mk`.

## Test

    export MTKOSS_SYSROOT=...            # a copy of the phone's root, with system/
    export MTKOSS_RC_DIR=...             # optional: directory with the device's *.rc files
    components/misc/tests/run.sh

The scans are static (readelf/strings/grep); no 32-bit program is run, so the
test works on any host.
