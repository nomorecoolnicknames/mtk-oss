# Testing

Each component has `tests/run.sh <outdir>`. The tests run the stock binaries and the replacements
under `qemu-arm` against an emulated kernel and compare what they do. They need:

    MTKOSS_TREE=<Android 11 tree>       # bionic crt objects, built once (see tools/emu/env.sh)
    MTKOSS_SYSROOT=<copy of phone root>  # system/ with the stock binaries
    MTKOSS_PLATFORM=mt6737t
    MTKOSS_KERNEL_SRC=<phone kernel>     # audio, fm, gps check the emulated kernel against it
    source tools/emu/env.sh
    components/<component>/tests/run.sh /tmp/out-<component>

For the CT07 the kernel is github.com/nomorecoolnicknames/android_kernel_ctyon_ct07, branch
`ct07-go-arm64`.

## One host limit worth knowing before you read a failure

The stock binaries are 32-bit Android programs.  32-bit bionic keeps a thread id
in the 16-bit owner field of `pthread_mutex_t` and aborts at the first mutex
lock when the tid does not fit:

    Limited by the size of pthread_mutex_t, 32 bit bionic libc only accepts pid <= 65535

That is a property of the *host's* PID counter, not of the binaries: after a
host has created 65535 processes, every guest dies on start, stock and
replacement alike, and the comparison has nothing to compare.  `tests/run.sh`
checks `/proc/sys/kernel/ns_last_pid` first and exits with status 2 and that
explanation instead of a screenful of abort-text differences.  Reboot the host,
or run the suite early in its life; a PID namespace would also do it but needs
`CAP_SYS_ADMIN`.  On a host that cannot be rebooted, `tools/emu/pidwrap.c`
advances the PID counter with a vfork loop until it wraps at `pid_max` and then
execs the command, so the command and everything it spawns get low PIDs:

    cc -O2 -o /tmp/pidwrap tools/emu/pidwrap.c
    /tmp/pidwrap -j 4 -- components/nvram/tests/run.sh /tmp/out-nvram

The wrap takes a few minutes on an idle host (the counter must climb from its
current value to `pid_max`); when the counter is already below 20000 pidwrap
execs immediately.  A suite consumes on the order of 10k IDs, so plan one suite
per wrap window (wrap to 65535), and afterwards check the run actually happened:
`grep -rl 'bionic libc only accepts' <outdir>/results/` must be empty.

The counter can also cross the limit *during* a run — a full audio suite creates
a few hundred processes, and a shared host creates them too.  The check at the
start cannot see that coming, so the symptom is a run whose later scenarios
report differences made of `Limited by the size of pthread_mutex_t` lines (and
whose `ack mode` checks fail).  Treat such a run as empty rather than as a
failure and start again on a fresh host; `grep -l 'bionic libc only accepts'
<outdir>/build/*.steps` says which guests were affected.

## Testing on a busy machine

The differential tests run the stock blobs and the replacements under `qemu-arm`
on the build host.  A loaded host makes wall-clock-dependent harnesses fail even
when both sides behave the same.  This file records, per failing test, what was
timing-dependent and how it is handled.

To reproduce the load used for the checks below, run the test with four busy
loops in the background (kill them afterwards):

    for i in 1 2 3 4; do (while :; do :; done) & done
    components/<component>/tests/run.sh <outdir>

### audio: `standby_write`

The scenario starts a writer thread, then calls `standby()` from the main
thread and again after a write.  Previously `tests/halcheck.c` slept 20 ms
before the first `standby()`, and the number of writes that landed before or
after the teardown depended on scheduling.  In the stock HAL,
`AudioALSAStreamOut::write()` retries while `standby()` holds the stream lock
(the blob log prints `write, free CPU, mLockCount 1, tryCount N`; SPEC.md
section 5), so the same run can place the writer's identical buffers on either
side of the `PCM stop`/`close`/`open` point.

Handled in the harness, not by loosening the comparison:

- `tests/halcheck.c` waits on a condition variable until the writer has
  actually completed a write instead of sleeping 20 ms, lets the writer finish
  its fixed 200 writes, then performs one explicit write before the second
  standby so the second teardown is not racing a reopen.
- `tests/run.sh` `check_standby_write()` still requires every side to deliver
  exactly 200 writer buffers (`0x5a`, hash `7a7a7315`) and 7 main buffers
  (`0x00`, hash `5eebdc65`).  Those identical writer lines are removed from the
  ordered PCM comparison (their position relative to standby is the scheduler's
  choice, as above); the remaining PCM transitions and the mixer trace stay
  ordered.  Consecutive identical main writes within one active segment are
  collapsed as in the capture scenarios.
- The only remaining difference is the documented close-without-standby
  departure (SPEC.md deliberate difference 3 and section 5): the stock HAL
  leaves the output path and PCM on until `standby`, while the replacement
  tears them down on `close_output_stream`.  `known_diff()` carries the changed
  line budgets (4 mixer lines, 2 PCM lines) and the reason.

The scenario passed 5 runs in a row under the four-loop load, and the full
audio suite passed on a quiet machine.

### audio: call time limit in `check_ack_modes`

`sc_ack_play` measures the time `setMode(IN_CALL)` + stream open/close +
`setMode(NORMAL)` takes.  The 10 s limit (and the 30 s hard timeout around the
run) is a harness bound; on a loaded host qemu slows guest CPU work in wall
time, so a healthy call reached 12 s without any behavioural change.

Handled by measured scaling:

- `halcheck --calibrate` runs a fixed CPU-bound loop and reports
  `wall_us * 100 / process_cpu_us` (`CAL_FACTOR`, minimum 100%).
- `check_ack_modes()` measures that factor immediately before each modem mode
  and scales both the hard timeout and the 10 s call limit by it.  On a quiet
  machine the factor is about 100%, so the 10 s behavioural limit is unchanged;
  the measurement discounts only the host's slowdown, not the replacement's
  own waits.

### connectivity: `launcher_patch_6735` and the launcher cases

Two wall-clock dependencies were in the emulated driver and the harness:

- `fakewcn.c` modelled `wmt_ctrl_patch_search()` with a 2 s wall-clock loop
  around `usleep(5 ms)`.  Under load the stock launcher could miss that window,
  the ioctl returned `-1`, the power-on thread retried, and the order of
  `SET_LAUNCHER_KILL` / `LPBK_POWER_CTRL` changed.  The model now waits on a
  condition variable for the launcher's `write("ok")` (or failure answer): the
  answer depends on the request sequence only.  `poll()` now returns `EINTR`
  when a signal interrupts its wait, as the real driver does, so `SIGTERM`
  cleanup is prompt.
- `tests/run.sh` killed launcher cases after a fixed `IDLE` (1.5-2.5 s).  It
  now waits for the trace's completion events: both the main thread's
  `create pwr on thread ok` and the background thread's `LPBK_POWER_CTRL`
  result, or `retry counter:19` for the missing-folder cases, before sending
  `SIGTERM`.  `WAIT_TIMEOUT=120` is only a fallback for a broken run;
  `GRACE=30` only bounds the `SIGKILL` fallback after `SIGTERM`.
- With `FWCN_NOSLEEP=1` (set only for launcher cases), `fakewcn.c` makes the
  launcher's real retry sleeps (300 ms chip-id/open reopen, 1 s power-on retry;
  SPEC.md sections 10, 11, 14) return immediately.  The number and order of
  retries is then decided by the scenario answers, not by elapsed time; the
  missing-folder cases still run all 20 retries and `RETRIES=2` normalisation
  keeps the compared trace bounded.

`launcher_patch_6735` passed 20 repeated runs and the full connectivity suite
passed 3 runs in a row under the load; the targeted 5-run repetition and the
full suite also passed on a quiet machine.

### nvram: `daemon` / `fresh`

`run_daemon.sh` runs the stock daemon and the replacement over the same
sandbox tree and checks that the stock process exited 0 and that both produced
the same NVRAM outcome lines.  The daemon calls `sync()` before exiting.
`sandbox.c` already made `sleep()`, `fsync()` and `fdatasync()` no-ops because
the emulated filesystem has no power-loss model, but not `sync()`: on a busy
host the host-wide flush can block for minutes, hit the 120 s harness timeout,
and leave the stock side with a non-zero status and an incomplete log.

`sandbox.c` now makes `sync()` a no-op as well, matching the existing
`fsync`/`fdatasync` treatment: the phone's eMMC flush is not being tested by
these tree comparisons.  `run_daemon.sh` passed 5 runs in a row under the load
(fresh, populated and nofstab: 15 checks each run), and the full nvram suite
passed on a quiet machine.

### Commands run

    MTKOSS_TREE=... MTKOSS_SYSROOT=... MTKOSS_PLATFORM=mt6737t source tools/emu/env.sh
    components/connectivity/tests/run.sh <outdir>
    CASE=launcher_patch_6735 REPEAT=20 components/connectivity/tests/run.sh <outdir>
    components/audio/tests/run.sh <outdir> standby_write
    components/nvram/tests/run.sh <outdir>
    bash components/nvram/tests/run_daemon.sh

`audio/tests/run.sh` also passed the `check_ack_modes` cases with the
calibration-scaled limit under load (`CALL_MS` well under the scaled bound, and
the 10 s bound unchanged at a quiet factor of about 100%).

## hwc: the present fence timeline

`hwc/tests` models one piece of kernel state that the component cannot do
without: the display session that owns the primary path and the timeline its
present fence is drawn from.  The tap (`components/hwc/tests/tap/tap.c`) keeps
`pgc->session_id` and the present fence index, and releases a present fence
only when a panel vsync arrives while a session is set - the rule in
`primary_display.c:4799-4822`, fed by `mtk_disp_mgr.c:527-531`.

The ticks come from the harness, not from the clock: it calls
`hwctap_vsync_tick()` after each frame it submits, so a run produces the same
fence sequence on an idle and on a loaded host.  The only wall-clock delay in
the suite is the 300 ms `closewait` case.

Two cases in `run.sh` depend on that model.

- `stall` composes one frame per tick across eight ticks, with a panel off/on
  in the middle, and asserts `frames=8 presented=8 missed=0` plus no fence
  left unsignalled at close.
- `stall-nomode` runs the same loop with the tap refusing
  `DISP_IOCTL_SET_SESSION_MODE` (`HWC_TAP_FAIL=SET_SESSION_MODE`) and asserts
  `presented=1 missed=7`: with no session the first retire fence is never
  signalled, SurfaceFlinger's `previousFramePending` check skips every later
  frame, and the panel keeps the first one.  This is the phone's symptom
  (`components/hwc/NOTES-stall.md`), and it is why `stall` tests the
  session-mode call rather than the harness.

To watch `stall` fail before the fix, remove the `disp_set_session_mode()`
call from `disp_open_display()` in `components/hwc/hwc.c`, build the module
into a scratch directory with the same flags `tests/build.sh` uses, and run
the harness on it:

    hwc_harness <scratch>/hwcomposer_nofix.so stall

It prints `present_loop: frames=8 presented=1 missed=7`.  With the call the
same binary prints `presented=8 missed=0`, and the tap log shows the session
id it was given.
