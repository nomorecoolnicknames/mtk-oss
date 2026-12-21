# Porting mtk-oss to a new platform and phone

Written from the Meizu Pro 7s port (MT6757, kernel 4.4), the second platform
after the CT07 (MT6737T, kernel 3.18). Everything below is what that port
actually needed; where a step is still open it says so.

The goal: adding a phone means adding a `platform/<family>-k<kernel>`
directory and a `devices/<vendor>-<device>` directory, not forking a
component. Components keep one source; per-kernel ABI values live in the
platform headers, per-phone values in run-time config files.

## 1. Find your ground truth

Before writing any header, decide which kernel source is *stock*. On the
Pro 7s three kernel trees were available and they disagree:

* `pro7s-kernel-4.4-base` — the pristine source drop. Cite this.
* `los20/kernel/meizu/pro7s` — a shared working tree other streams modify
  (its git branches are other people's in-flight work). **Not evidence.**
* the decompiled stock boot DTB (`stock-boot-dtb.dts` next to the partition
  dump) — what the phone actually booted. Ground truth for DTS values.

A driver present in a working tree but absent from the pristine drop is not
stock; a node the stock HAL writes to but no released driver registers
(`sub-backlight` on the Pro 7s) can still be real — check the stock kernel
*binary* for the string before concluding anything. Mark binary-only
evidence as such in the header comment.

Also survey bitness early: the Pro 7s ships 32-bit and 64-bit blobs. The
test harness runs 32-bit code only, so per component record whether the
stock counterpart is testable (see `devices/meizu-pro7s/README.md`).

## 2. Add the platform family

`platform/platforms.mk`: list the family in `MTKOSS_FAMILIES` and map the
`TARGET_BOARD_PLATFORM` values to it:

```make
MTKOSS_FAMILIES := mt6735 mt6757
MTKOSS_FAMILY_mt6757 := mt6757 mt6757cd
```

The kernel line is selected separately: the device's `BoardConfig.mk` sets
`MTKOSS_KERNEL_VERSION := 4.4`, and the top-level `Android.mk` builds from
`platform/$(MTKOSS_FAMILY)-k$(MTKOSS_KERNEL_VERSION)` (default 3.18). No
Android.mk change is needed for a new kernel line — only the directory must
exist, otherwise the build warns and builds nothing.

## 3. Create `platform/<family>-k<kernel>/`

Start with a `README.md` stating the kernel version, the citation tree, and
a per-header status table. Then add headers **component by component, as
each component is ported** — a component whose header is missing is simply
left out of the device's `MTKOSS_BUILD_COMPONENTS`, so the rest of the tree
still builds.

Rules for the headers:

* Same file names as the first platform (`platform/mt6735-k3.18/`), so
  components compile unchanged. If a component's behaviour genuinely
  differs on the new kernel (not only numbers), put the difference behind a
  platform capability define or a config key, and write it into the
  component's SPEC.md with evidence — never copy the component.
* Every value cites `file:line` in the citation tree chosen in step 1.
* Where the kernel layout moved (the Pro 7s has `eccci` instead of `ccci`,
  `m4u/2.0`, `connectivity/{common,fmradio,gps,wlan}`), say so in the
  header comment; the *names* of the macros stay the platform's own.

The Pro 7s ReMeizu open-hal tree's `*_abi.h` headers are a useful second
opinion on ioctl numbers and struct layouts, but confirm every value
against the kernel source before citing it.

## 4. Create `devices/<vendor>-<device>/`

Per-phone values the components read at run time. `mtk-oss.mk` installs
`devices/$MTKOSS_DEVICE/<component>/*.conf` to `/vendor/etc/mtkoss/` when
`MTKOSS_DEVICE` (or `MTKOSS_CONFIG`) is set; a missing file means platform
defaults. Each component documents its keys in its own `CONFIG.md`.

The device directory also carries the **test fixtures**:
`devices/<device>/<component>/fixtures/` overrides the component's default
fixtures when it exists (see the component's `tests/run.sh`). For lights
this meant: the phone-as-it-boots node set (grounded in the stock DTB, not
in wishful thinking), an EACCES world, an everything world, extra light ids
the stock module accepts (`extra-ids`), extra `set_light` cases
(`extra-states`), and the list of nodes the backlights fixture must see
written (`expect-writes`).

## 5. Make the tests run against the new sysroot

`tests/run.sh` selects the world with three variables:

```
MTKOSS_PLATFORM=mt6757                 # stock blob name suffix
MTKOSS_DEVICE=meizu-pro7s              # devices/ directory (conf + fixtures)
MTKOSS_SYSROOT=<stock dump>            # system/ with the stock blobs
```

Stock blobs are searched in `system/lib/hw` then `system/vendor/lib/hw`
(the Pro 7s keeps its HALs under `system/vendor/`). The toolchain is the
committed `tools/emu/armcc` + `tools/emu/run32`; for a sysroot whose tree
has no built crt objects, point `MTKOSS_CRT_DIR` at any directory with the
four bionic crt objects (`crtbegin_so.o`, `crtend_so.o`,
`crtbegin_dynamic.o`, `crtend_android.o`) — they are toolchain crt, not
libc code. `source tools/emu/env.sh` exports all of it.

If a component's `build.sh` hardcodes `-I$REPO/platform/mt6735-k3.18`,
generalize it the way `components/gps/tests/build.sh` and
`components/media/tests/build.sh` already do: honour `MTKOSS_PLATFORM_DIR`
if set, else derive `platform/<family>-k${MTKOSS_KERNEL_VERSION:-3.18}`
from `platform/platforms.mk`. (As of the Pro 7s port, eleven build scripts
still hardcode the mt6735 path; each is generalized when its component is
ported — see the status table in `platform/mt6757-k4.4/README.md`.)

**Run the first platform's tests before every commit.** The CT07 results
must stay byte-identical; the way to prove it is to stash your change, run,
unstash, run, and `cmp` the traces — a passing stock-vs-new diff alone does
not prove your harness edits did not move both sides together.

## 6. Port a component whose stock module behaves differently

The lights port is the template. The Pro 7s `lights.mt6757.so` differs from
the CT07 blob in five observable ways (per-write log lines, no blink
preamble, no Allen logs, reversed push order in `update_battery_led`, a
rewritten notification handler, plus a new `backlight1` id). All five went
behind **config keys with CT07 defaults** in the one `lights.c`; the Pro 7s
values live in `devices/meizu-pro7s/lights/lights.conf`. The method that
found them:

1. Run the stock blob under the component harness with a fixture that has
   every node writable, and diff its trace against the first platform's
   blob on the same calls.
2. Read the disassembly only to explain a diff, not to translate it.
3. Probe the edge cases the state table does not reach with a scratch
   harness (one raw `set_light` call), especially: error paths with nodes
   missing, and interactions between two decode rules (on the Pro 7s: the
   notification on/off mask is evaluated over the whole colour, independent
   of which bit wins the value chain).
4. Write the behaviour into the component's SPEC.md with blob addresses and
   trace evidence, then implement it as readable C behind a config key.
5. Ground the fixtures in what the kernel actually registers (step 1), and
   audit every emulated answer against the kernel source in the component's
   AUDIT.md.

Two Pro 7s specifics worth remembering:

* The stock module may not store state you expect it to store (the mx-led
  notification handler does not save the notification state where a later
  battery call could see it). Probe with a directed two-call scratch
  harness; the standard replay order cannot see it.
* Log line termination (`\n` or not) is observable in the trace and must be
  replicated exactly.

## 7. Definition of done for a ported component

* Platform headers exist with kernel citations; device conf + fixtures
  exist.
* `tests/run.sh` passes against the new sysroot (stock vs replacement
  identical on every fixture) **and** the first platform's run is
  byte-identical to before your change.
* SPEC.md documents the behavioural differences with evidence; AUDIT.md
  checks the emulated kernel's answers against the kernel source; NOTES.md
  states what was compared, what was only read in disassembly, and what is
  unknown.
* 64-bit-only stock counterparts are listed as not testable, with the
  bitness evidence, instead of being silently skipped.

## Appendix A. What differed on the Meizu M5c (mt6735-k4.9), and where it went

Numbers (ioctl values, node names, LID counts, partition indices) went into the
platform headers and the device conf.  Behavior differences went behind model
macros or config keys:

- **gsensor calibration semantics.**  The 3.18 mir3da driver answers GET_CALI
  with a fixed pattern; the 4.9 mc3410-new driver accumulates SET_CALI into its
  software calibration and returns the accumulated value, and returns
  `-ENOIOCTLCMD` (reported as ENOTTY) for unknown ioctls where mir3da returned
  EINVAL.  Model: `NVRAM_GSENSOR_MODEL_MC3410` in
  `platform/mt6735-k4.9/nvram_kernel.h`, cited to `mc3410.c:2914-2916,2943-2945,
  3101-3104` and `fs/ioctl.c:44-45`; the test sandbox selects the model with
  `#if`.
- **Sensor node set.**  The M5c builds mc3410 (gsensor) and stk3x1x (als_ps)
  and no gyroscope; the CT07 builds mir3da only.  The node list is a config key
  (`sensor_nodes` in `nvram.conf`, default from the platform header), and every
  test that assumed "only gsensor exists" now derives its expectation from the
  effective list.
- **Modeled superset, honestly labeled.**  No driver in the 4.9 tree answers
  MEMGETINFO/MEMERASE for the NVRAM partitions, so the test world keeps the
  3.18 emulation to keep the differential comparison valid, and the audit
  prints NOTE lines instead of PASSes for those answers, with what would
  settle them on the phone.

## Appendix B. Pitfalls from the M5c port

- **Host PID counter above 65535.**  32-bit bionic aborts at the first mutex
  lock when the host tid does not fit in `pthread_mutex_t`'s 16-bit owner
  field, so on a long-lived host every guest dies identically and a broken run
  looks like a pass.  `tests/run.sh` of the affected components checks
  `/proc/sys/kernel/ns_last_pid` and exits 2 with an explanation;
  `tools/emu/pidwrap.c` spins the counter to its wrap and then execs the suite
  (see docs/TESTING.md).  After any run, grep the results for the abort text to
  prove the run actually happened.
- **Test helpers that parse platform headers must be tested on both platforms.**
  A sed extracting a macro value used a bare `+` in a basic regex (matches a
  literal plus), so extraction silently returned empty and fallbacks applied.
  The CT07 was masked because its fallbacks equaled its real values; the M5c
  got wrong values.  Verify extracted values on every platform, not just the
  one you are looking at.
- **Stock dependency chains add noise opens.**  The stock `libnvram.so` NEEDs
  `libfs_mgr.so`/`libc++.so`, which pull in BoringSSL (reads `/proc/cpuinfo` at
  init) and libcutils klog (opens `/dev/kmsg` on first use).  The replacement
  NEEDs neither.  Filter such opens in the differential comparison with a
  comment naming the mechanism; do not silently drop arbitrary paths.
- **Do not replicate stock blob bugs.**  The stock `NVM_UpdateFileVerNo` writes
  a new record's version at the legacy `lid * 4` offset once the version file
  has been converted to the record form, corrupting an unrelated record
  (reproduced on both phones' blobs; evidence in `components/nvram/SPEC.md`).
  The replacement appends a properly formed record, and the differential test
  derives its probe values from the device's own tables so the corrupted-record
  comparison never fires.  Document the departure in the component's SPEC.md.
- **Corrupted ELFs in a sysroot.**  One stock binary (`bin/meta_tst` on the M5c
  tree) has unparseable program headers; pyelftools cannot read its NEEDED
  entries.  Fall back to a raw string scan for the library and symbol names and
  say so in the output, rather than skipping the file.
- **Derive probe values from device data.**  Hardcoded LIDs, partition indices
  and record addresses are CT07 values in disguise.  Compute them from the
  device's LID count, partition table and test-world geometry so the same test
  is meaningful on a phone with different numbers.
