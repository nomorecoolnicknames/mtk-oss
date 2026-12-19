# Why the open composer stopped putting frames on the panel

This is the investigation of the stall on the CT07 (Android 11, HWC 1.x module
behind `android.hardware.graphics.composer@2.1-service`, 240x320 SPI panel fed
from mtkfb).  It ends with the one missing kernel call and where it is now
made.  Every claim cites the stock binary (vaddr in
`hwcomposer.mt6737t.so`) or the kernel source of this phone; guesses are marked
**guess**.

**Nothing in this document was measured on a phone.**  The evidence is the two
strace captures and the two `dumpsys SurfaceFlinger` dumps taken on the phone
(`hwc-open/`, `hwc-stock/`), the stock module's disassembly, the kernel source
and the emulated kernel in `tests/tap/tap.c`.

## 1. What the phone shows

| | open module | stock module |
|---|---|---|
| panel | keeps the last boot-animation frame for ever | works, 2 missed frames |
| `hwc-open/sf.txt` | `Total missed frame count: 7285`, `HWC missed frame count: 7285`, `1 unfired fences`, `Vsync: Disable` | normal |
| `hwc-open/hwc.trace` | 25 s, 5 binder ioctls, **no ioctl on any other descriptor at all** | 25 s, 286 ioctls on fd 7 alone |
| logcat | `setTransactionState timed out waiting for previous animation frame` | none |

`dumpsys SurfaceFlinger` on the open module (same file) still shows one
composition: `Last requested HWC1 state` -> `Layer 0 Composition: Overlay`, and
`HWC1 dump` -> `slot 0: on index 0`, `vsync off, count 0`.  So the composer
composed at least one frame and then nothing called it again.  The composer's
own descriptor table (`hwc-open/fds.txt`) shows `/dev/mtk_disp_mgr` at fd 5 and
five `anon_inode:sync_fence` descriptors: a handful of present fences were
created and never signalled.

## 2. The per-frame sequence

The stock module (`hwc-stock/hwc.trace`, fd 7 = `/dev/mtk_disp_mgr`):

```
fd 7  _IOW('O',0xd8,0x0c)   GET_PRESENT_FENCE          one per frame
fd 7  _IOW('O',0xcc,0x24)   PREPARE_INPUT_BUFFER       one per overlay input
ppoll(fence fd, 1 s)        the layer's acquire fence  (SyncFence::wait)
fd 7  _IOW('O',0xce,0x42c)  SET_INPUT_BUFFER
fd 7  _IOW('O',0xcb,0x24)   TRIGGER_SESSION  (present_fence_idx in the config)
fd 7  _IOW('O',0xd0,0x48)   GET_SESSION_INFO   } the vsync thread, every
fd 7  _IOW('O',0xd5,0x18)   WAIT_FOR_VSYNC    } frame period
```

Disassembly of the stock's helpers (`hwcomposer.mt6737t.so`):

- `DispDevice::prepareOverlayPresentFence` (0x1a38c) issues
  `_IOW('O',0xd8,0x0c)` and returns the fd and index in its prepare record;
- `DispDevice::triggerOverlaySession` (0x1a6e0) zeroes a 36-byte
  `disp_session_config`, fills `device_id` (+4), `session_id` (+12) and
  `present_fence_idx` (+20) and issues `_IOW('O',0xcb,0x24)` (constant at
  0x1a73c);  `dc_type`, `need_merge` and `tigger_mode` stay 0;
- the set path runs on its own thread (`HWCDispatcher::PhyPostHandler::process`,
  0x1669c) and passes that same `present_fence_idx` to
  `OverlayEngine::trigger()` (0x16824-0x16888).

Before its first frame the stock module also sends one more ioctl that the open
module never sent, `_IOW('O',0xd1,0x24)` (`DISP_IOCTL_SET_SESSION_MODE`); it is
inside `prepare()` and is the subject of section 5.  Otherwise the per-frame
vocabulary is the same.  The difference in the traces is that after the first
frame nothing calls `prepare`/`set` again: the 25 s open trace contains no
`mtk_disp_mgr` ioctl because SurfaceFlinger stopped asking for frames, not
because the composer refused them.

## 3. Why SurfaceFlinger stops

SurfaceFlinger skips a frame when the previous one's present fence has not
signalled (`previousFramePending()`, `SurfaceFlinger.cpp:1826-1836`), and with
backpressure on (the default) it does not compose at all:

```c
if (framePending && mPropagateBackpressure) {
    if ((hwcFrameMissed && !gpuFrameMissed) || mPropagateBackpressureClientComposition) {
        signalLayerUpdate();
        return;                       /* SurfaceFlinger.cpp:1954-1959 */
    }
}
```

That is the composer going idle, and it is also why the missed-frame counter
grows once per vsync (`mHwcFrameMissedCount`, `:1928-1932`, `mHadDeviceComposition`
is true: the open module's frame was one overlay layer and no client target).
`mAnimTransactionPending` is only cleared in `commitTransaction()`
(`SurfaceFlinger.cpp:3064-3069`), which never runs, hence the
`setTransactionState timed out waiting for previous animation frame` warning at
`:3450-3457`.

The present fence SurfaceFlinger waits on is the HWC1 `retireFenceFd`
(`previousFrameFence()` returns `mPreviousPresentFences[..]`,
`SurfaceFlinger.cpp:1818-1824`), i.e. exactly the fd the module returned from
`set()`.  In the open module that fd comes from `DISP_IOCTL_GET_PRESENT_FENCE`
(`hwc.c`, `hwc_set`).

## 4. What the kernel does with that fence, and what it needs first

`DISP_IOCTL_GET_PRESENT_FENCE` creates a fence on the *present timeline* of the
session (`_ioctl_prepare_present_fence()`, `mtk_disp_mgr.c:597-655`, index
`++fence_idx`).  Nothing in the trigger path signals it directly; it is advanced
by a kernel thread at the panel's vertical sync:

```c
/* primary_display.c:4779 _present_fence_release_worker_thread() */
ret = dpmgr_wait_event(pgc->dpmgr_handle, DISP_PATH_EVENT_IF_VSYNC);   /* :4790 */
...
/* if session not created, do not release present fence */
if (pgc->session_id == 0) {                                            /* :4800 */
        continue;                                                      /* :4804 */
}
layer_info = _get_sync_info(pgc->session_id, disp_sync_get_present_timeline_id());
...
fence_increment = gPresentFenceIndex - layer_info->timeline->value;     /* :4816 */
if (fence_increment > 0)
        timeline_inc(layer_info->timeline, fence_increment);            /* :4818 */
```

The same event reaches a waiting client: `DISP_IOCTL_WAIT_FOR_VSYNC` also waits
on `DISP_PATH_EVENT_IF_VSYNC` (`primary_display.c:5519-5558`), and the stock
trace shows that thread returning every 16 ms (90 waits in 25 s, `hwc.trace`
pid 365), so the interface vsync is real on this phone and the worker is not
starved.  The kernel's own log agrees: `logcat.txt:20432` shows
`126/present_fence_w` burning 0.1% CPU, i.e. the thread is running and
returning.

`gPresentFenceIndex` is the index the *trigger* carried
(`primary_display_update_present_fence()`, `primary_display.c:6192-6196`, called
from `_ioctl_trigger_session()` at `mtk_disp_mgr.c:527-531`).  So the present
fence a composer returns signals only if `pgc->session_id` is not zero.

`pgc->session_id` has exactly two assignments in this kernel, both at the end of
a mode switch:

- `primary_display.c:7188` in `primary_display_switch_mode()`
  (`:7071-7197`), reached from `set_session_mode()` (`mtk_disp_mgr.c:1916-1926`),
  reached only from `DISP_IOCTL_SET_SESSION_MODE` (`mtk_disp_mgr.c:1929-1939`);
- `primary_display.c:7268`, the unlocked variant of the same function.

Nothing else in the display driver sets it: not `_ioctl_create_session()`
(`mtk_disp_mgr.c:380-446`, which only fills the session table), not the trigger,
not suspend/resume.  It is a `kzalloc`ed field, so it is 0 until a composer
sends `SET_SESSION_MODE` (**read**, `grep pgc->session_id` over
`mtk6735/videox/*.c`: lines 358, 4800, 7188, 7268).

The layer release fences do *not* depend on it: the frame-done callback releases
them with the compile-time session constant `primary_session_id`
(`primary_display.c:104`, `:4512-4545`).  That is why the failure looks the way
it does - buffers are handed back, the boot animation keeps drawing, and the
only fence that stays unsignalled is the retire fence.

## 5. The difference, and the fix

The stock module sets the session mode on its first `prepare`, and the open
module never did:

```
HWCMediator::prepare (0x1575d)
   ... if (DispDevice::<0xca0> == 0)                     0x159c8-0x159d8
           HWCDispatcher::setSessionMode(0, false)       0x159e2, also 0x15ec8
       -> OverlayEngine::setOverlaySessionMode(DISP_MODE)  0x177d6
       -> DispDevice::setOverlaySessionMode (0x1a258):
             memset(config, 0, 36);
             config.device_id = display;                  0x1a29e  (+4)
             config.session_id = <session>;               0x1a2a0  (+12)
             config.mode = mode;                          0x1a2a4  (+8)
             ioctl(fd, _IOW('O',0xd1,0x24), &config);     0x1a2a6, constant 0x1a2e8
```

With one session (`disp_get_session_number() == 1`) the kernel resolves that
request to `DISP_SESSION_DIRECT_LINK_MODE` (`select_session_mode()`,
`mtk_disp_mgr.c:1856-1914`; the OVL_TIME_SHARING branch at `:1889-1895` only
forces decouple when a second session exists, and `:62` of
`videox/mt6735/disp_drv_platform.h` defines `OVL_TIME_SHARING`), the mode is
already direct link (`primary_display.c:5152-5155`), so the switch itself is a
no-op - but `primary_display_switch_mode()` still stores the session id at
`:7188`, which is all the present-fence worker was missing.

`hwc.c` now sends `DISP_IOCTL_SET_SESSION_MODE` for the primary session when it
opens `/dev/mtk_disp_mgr`, and logs a failure instead of failing the open (the
stock module ignores its own failure there too, and a phone with no composer
shows nothing at all).  Nothing else in the frame path changes: the blank,
unblank, prepare and set paths are the ones that were already there, and the
driver keeps the session id across suspend and resume (nothing but the two
assignments above writes the field), so screen off/on needs no repeat.

Consequences worth knowing:

- the frames themselves were already going to the overlay; the panel symptom is
  a consequence of SurfaceFlinger stopping, not of a broken OVL program;
- `ct07_memout_usable()` (`primary_display.c:8273-8278`) needs direct-link mode,
  so the SPI pusher's continuous capture (`mtkfb.c`) now attaches again;
- if another client ever holds a second display session, the kernel turns this
  request into `DISP_SESSION_DECOUPLE_MODE` (`mtk_disp_mgr.c:1889-1895`).  The
  composer cannot see the resulting mode (`GET_SESSION_MODE` is not implemented,
  `mtk_disp_mgr.c:2032-2100` returns -1).  In decouple mode the trigger still
  runs and the present fence still signals, so the display does not freeze;
  frames go through the kernel's decouple buffers and the SPI pusher falls back
  to its one-capture-per-trigger path (`mtkfb.c`, `ct07_spicap_trigger_once`)
  - i.e. the stock module's behaviour.  **guess**: never measured on a phone.

## 6. How this is now tested

`tests/tap/tap.c` models the two kernel facts that produced the stall:

- `SET_SESSION_MODE` stores `pgc->session_id`; it starts at 0
  (`primary_display.c:7188`);
- `TRIGGER_SESSION` only records `gPresentFenceIndex`
  (`mtk_disp_mgr.c:527-531`, `primary_display.c:6194`), and the present timeline
  is advanced at a vertical sync, and only when `pgc->session_id != 0`
  (`primary_display.c:4790-4822`).

The harness scenario `stall` then behaves like SurfaceFlinger: before each frame
it checks the previous retire fence with a zero timeout and, if it has not
signalled, skips the frame and counts it as missed
(`SurfaceFlinger.cpp:1826-1836`, `1954-1959`).  The scenario passes only when
every frame in the run is presented; without the `SET_SESSION_MODE` call in
`hwc.c` the run stalls at the second frame, which is the phone's behaviour.

Two runs make that a test of the call rather than of the harness: `stall`
(the composer as it is, eight frames, panel off and on in the middle, all eight
presented) and `stall-nomode` (the same loop with the tap refusing
`DISP_IOCTL_SET_SESSION_MODE` through `HWC_TAP_FAIL`, one frame presented and
seven skipped).  `tests/findings.py` check 10 requires both, and
`tests/audit.py` checks the emulated answers against the kernel lines above:
a trigger does not signal the fence, a vsync without the session id does not
either, and a vsync after `SET_SESSION_MODE` does.
