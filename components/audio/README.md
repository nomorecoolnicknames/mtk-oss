# audio

Open replacement for the closed MediaTek audio HAL
`audio.primary.<platform>.so` (Android 11 userspace, MT6735/MT6737 with a 3.18
or 4.9 kernel):

- `src/audio_hal.c` - the `audio_hw_device` object and its API;
- `src/audio_config.c` - run-time configuration loaded from
  `/vendor/etc/mtkoss/audio.conf`;
- `src/routes.c` - `audio_device.xml` parsing, mixer reset and device routes;
- `src/streams.c` - PCM output and capture streams, routing, standby and the
  call voice link;
- `src/volume.c` - analog PGA gain tables and master, voice and capture volume
  curves;
- `src/speech.c` - the CCCI modem speech port, call control messages and
  NVRAM speech parameter blocks.

`SPEC.md` has the interface, structures, kernel evidence, deliberate
differences and open questions.  Kernel ABI values and the platform defaults
for configuration live in `platform/<platform>/audio*.h`; values that can
differ between phones are read at run time from `/vendor/etc/mtkoss/audio.conf`
(`CONFIG.md` lists every key, its default and how to find it on a phone).  The
reference phone's overrides are in `devices/ctyon-ct07/audio/audio.conf`.
Stock-only tables (the per-slot volume ranges, the microphone gains and
the speech record LIDs/sizes) are generated at build or test time from the phone's
`system/lib/libcustom_nvram.so` (named in BoardConfig.mk as
`MTKOSS_audio_NVRAM_LIB`) by `tools/audio-extract.py`.  No vendor bytes or
stock logs are stored in the repository.

## Enable

Add `audio` to the device's `MTKOSS_COMPONENTS` (for example in
`devices/<vendor>-<device>/parts.mk`):

    MTKOSS_COMPONENTS += audio

`components/audio/component.mk` then adds the module to the image, marks the
stock `lib/hw/audio.primary.$(MTKOSS_PLATFORM).so` as replaced and requires
the `nvram` component (the speech parameter records are read through
`libnvram`, resolved with `dlopen`).  The module name is
`audio.primary.$(TARGET_BOARD_PLATFORM)` so `hw_get_module("audio.primary")`
loads it and the stock module can be dropped from the proprietary files list.

In `BoardConfig.mk` name the phone's stock custom NVRAM library for the
build-time table extraction:

    MTKOSS_audio_NVRAM_LIB := $(MTKOSS_SYSROOT)/system/lib/libcustom_nvram.so

(If it is unset the build falls back to
`$(MTKOSS_SYSROOT)/system/lib/libcustom_nvram.so`.  The generated header is
never committed; see `CONFIG.md`.)

The module follows the target userspace architecture (it has no 32-bit-only
code).  Its only non-AOSP linked library is the stock `libtinyalsa.so`, which
has no open replacement in this tree; `libnvram` is required from the `nvram`
component.  Per-phone values are installed by `mtk-oss.mk` from
`$(MTKOSS_CONFIG)/audio/*.conf`; the reference device is
`devices/ctyon-ct07/audio/audio.conf`.

## Test

    export MTKOSS_TREE=/path/to/android11-tree
    export MTKOSS_OUT=/path/to/out
    export MTKOSS_SYSROOT=/path/to/phone-root
    export MTKOSS_PLATFORM=mt6737t
    source tools/emu/env.sh
    components/audio/tests/run.sh /tmp/audio-test

`tests/run.sh <outdir>` builds the replacement, the emulated kernel shim and
the test driver, generates the stock tables and the fake `/proc`/`/sys` tree
from the phone's kernel source, runs the stock module and the replacement over
all scenarios (or the scenarios named after `<outdir>`), and exits non-zero on
any undeclared or worsened difference.  The replacement is compiled with
`-DMTKOSS_CONFIG_DIR=$OUT/config`, and `tests/build.sh` installs
`devices/${MTKOSS_DEVICE}/audio/*.conf` there.  A final test hides that file
and runs representative scenarios with no configuration at all to check the
platform defaults against the reference phone's behaviour.  The suite also
checks the emulated kernel's answers against the kernel source (CCCI version
node, PCM numbering, mixer controls compiled in by the device defconfig) and
runs the modem acknowledgement modes (healthy, late, silent, reset).  Options
and environment: `tests/run.sh /tmp/audio-test -l` lists the scenarios.  The
test reads the phone's kernel source path, defconfig, fstab, header patch and
test-world fixture from `devices/<device>/audio/fixtures/`; edit those for
another host/phone.  Nothing is written into the repository; logs and diffs
stay under `<outdir>`.

## What differs or is unknown

Deliberate differences (A11 patch routing, bounded 100 ms ack wait, write/read
error recovery and path teardown, accepting an 8 kHz mono call stream, the
linear rate converter where the stock HAL uses libblisrc, stopping speech
writes when the modem is in EXCEPTION, per-device client counting, stream
start/stop members, refusing to guess presentation position after playback,
and unimplemented FM chip control, BT SCO transport, offload, voice wake-up,
factory test and speech enhancement) are listed with reasons in `SPEC.md`
section 11.  Open
items with bounded test budgets are in `tests/run.sh` `known_diff`: the modem
downlink gain messages on every in-call volume step, `BGSoundOff` for a stream
open before a call, capture control re-application, deferred second-stream PCM
open, headphone DC-offset write race and the stock send-queue stalls.

Unknowns, each with what would settle it, are in `SPEC.md` section 10: how the
stock `ChooseTargetSampleRate()` maps a client rate the link cannot take, the
source of the wired-headset voice gain, the uplink gain on a non-default NVRAM
microphone table, how long a real modem takes to acknowledge, real NVRAM
partition geometry and whether a BT SCO HAL exists on this Android 11 tree.  The
stock HAL has not been run on a real phone here; all comparisons are in
emulation.

`NOTES-playback.md` records the PCM parameters this phone's kernel accepts for
playback, capture, the FM links and the BT SCO links, the stock values they were
checked against, the emulated kernel's per-link limits (which
`tests/gen_pcm_limits.py` reads out of the kernel source at build time, frame
formats included), and which of the phone's own complaints come from this HAL
and which do not.
