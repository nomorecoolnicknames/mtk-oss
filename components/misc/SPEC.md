# SPEC — misc: the checks behind each delete verdict

A file earns a place in `MTKOSS_misc_REPLACES` (removed from the image) only
if **nothing else in the image references it**.  Four checks, all static, all
re-runnable by `tests/run.sh` against a copy of the phone's system tree
(`$MTKOSS_SYSROOT/system`) and, optionally, the device's rc files
(`$MTKOSS_RC_DIR`):

1. **No `NEEDED` entry.**  `readelf -d` on every ELF file in the tree; no
   file other than the candidate itself may list `NEEDED [<basename>]`.  This
   is the load-time reference: without it the dynamic linker never maps the
   library.
2. **No dlopen string.**  For libraries: `grep -rl <basename>` over the tree;
   no file outside the delete list may contain the name (a dlopen caller
   would have to carry the string; references *between* two deleted files,
   like `libradio.so` <-> `libradioservice.so`, disappear with both).
   Executables are exec'd, not dlopen'd, so for them this check is
   meaningless (a three-letter name matches half the tree) and the rc scan
   below covers the automatic start paths.  Known false positives are named
   in NOTES.md (an *import* of `libc2kutils` by `librpc` says nothing about
   who loads `librpc`; the Android 9 `libfs_mgr.so` string
   `/system/bin/resize_ext4` belongs to a library that ships on A11 only
   under a name nothing loads).
3. **No rc service that starts.**  If `$MTKOSS_RC_DIR` is set, no `*.rc` file
   may auto-start the name: a `service` block with a boot class
   (`early_hal`/`hal`/`core`/`main`/`late_start`/`charger`) and no `disabled`,
   a `start <name>` trigger, or a `ctl.start`.  A block with no class line
   falls into class `default`, which AOSP 11 init never `class_start`s, so it
   is inert (the `bwrite` block is exactly this) — the check reports it as
   inert, not as a failure.  A started service whose binary is missing makes
   init log one exec failure (oneshot) or restart-loop (plain service) — see
   `components/stubs/REMOVED.md` "How a service starts".
4. **No framework user.**  For the libraries, no jar/apk dex string and no
   AOSP 11 framework reference (checked by hand for `libradio`/`libradioservice`:
   AOSP 11 `RadioManager` binds the broadcastradio HAL, the FMRadio app opens
   `/dev/fm` directly; for `libterservice`: no dex string for
   `com.mediatek.telephony.TerService` anywhere).

Files that fail check 3 or have a live check-1 user are **conditional**
deletes: NOTES.md documents the precondition (an rc block dropped, another
component enabled) and they stay out of `REPLACES` until it holds.

## What would falsify a verdict

- A `NEEDED` entry or dlopen string appearing in any file that ships on
  Android 11 → the file moves out of `REPLACES` (tests/run.sh fails).
- An rc block starting a deleted binary → init logs exec failures (or loops);
  the rc block must be dropped in the same change.
- For the still-closed files: a caller appearing for an entry point listed as
  unused (e.g. something importing `*_write_nvram`, which would make
  libhwm's `FileOp_BackupToBinRegion_All` call live).
