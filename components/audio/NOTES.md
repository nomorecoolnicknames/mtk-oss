# State of the audio replacement

What is open in this component, what is not, and what to do if a phone
misbehaves with it.  The evidence behind each claim is in `SPEC.md`; the
parameter sets this phone's kernel accepts, and the ones the stock HAL asks
for, are in `NOTES-playback.md`.

**Nothing here has been run on a phone by this stream.**  The tests prove that
the replacement agrees with the stock module where the stock module can be
measured under emulation — every PCM device, rate, frame format, period and
period count, every mixer write and every CCCI packet — and that every answer
the emulated kernel gives matches the kernel source of the reference phone.
They cannot prove that a speaker makes a sound.

## Per blob

| stock file | state | notes |
|---|---|---|
| `lib/hw/audio.primary.mt6737t.so` | **replaced** | The whole `audio_hw_device`: output and input streams, the voice link, patches, the XML-driven mixer sequences, the volume tables and the speech port. Playback (speaker, earpiece, wired headset), capture (built-in mic, wired headset mic) and the call audio path are implemented and compared against the blob. |
| the same module, FM audio | **partly** | Playback on `FM_MRGTX_Playback` (14) and capture on `FM_I2S_Capture` (22) are opened with the stock parameters; the FM chip itself (`/dev/fm`, the `Audio_PGA*_Setting` controls, RSSI/seek) is not driven, so an FM app that expects the HAL to bring the chip up will not hear anything (`SPEC.md` section 9). |
| the same module, BT SCO audio | **not implemented** | Playback is refused with `-EINVAL`, which is what the stock module does on this phone when no SCO path is up; the BT DAI capture link does open with the stock parameters. The SCO transport belongs to the Bluetooth stack, not to this HAL. |
| `lib/hw/audio.primary.mt6737t.so`, offload/compress | **not implemented** | No `compress` node is opened, so a compressed-offload track falls back to PCM. |
| `lib/libaudiocustparam.so`, `libaudiocomponentengine.so`, `libspeech_enh_lib.so`, `libblisrc.so`, `libbessound_hd_mtk.so`, `libbessurround_mtk.so`, `libcvsd_mtk.so`, `libmsbc_mtk.so`, `libtinyxml.so`, `libaed.so`, `libtinycompress.so`, `libaudioutils.so` | **keep closed, not needed** | The replacement imports none of them; `SPEC.md` section 8 lists what each one was for and why nothing is lost. The acoustic echo canceller / noise suppressor (`libspeech_enh_lib.so`) is the one real loss: without it a call's uplink is narrower than the stock HAL's, because its parameters only exist in NVRAM records this tree cannot reproduce. |
| `lib/libtinyalsa.so` | **keep closed** | No open replacement in this tree; the HAL uses it for every PCM operation, exactly as the stock module does. |
| `lib/libcustom_nvram.so` | **keep closed, read at build time** | The speech record identifiers and the volume ranges come out of it with `tools/audio-extract.py`; nothing of it is linked or shipped. |
| `lib/libnvram.so` | **keep closed, used through `dlopen`** | The speech parameter blocks are read through `NVM_GetFileDesc`/`NVM_CloseFileDesc` by the `nvram` component; without it the messages are not sent and that is logged. |

## Build

```sh
MTKOSS_COMPONENTS += audio          # in the device configuration
```

`components/audio/component.mk` installs `audio.primary.$(TARGET_BOARD_PLATFORM)`
into `/system/lib/hw/`, lists the stock module under `MTKOSS_audio_REPLACES` and
requires the `nvram` component.  `BoardConfig.mk` names the stock
`libcustom_nvram.so` for the build-time extraction
(`MTKOSS_audio_NVRAM_LIB`, see `README.md`).  Per-phone values come from
`/vendor/etc/mtkoss/audio.conf`; the keys and their defaults are in
`CONFIG.md`, and the reference phone's file is
`devices/ctyon-ct07/audio/audio.conf`.

## Tests

```sh
export MTKOSS_TREE=/path/to/android-11-tree MTKOSS_OUT=/path/to/tree/out \
       MTKOSS_SYSROOT=/path/to/phone-root MTKOSS_PLATFORM=mt6737t \
       MTKOSS_KERNEL_SRC=/path/to/phone-kernel
source tools/emu/env.sh
components/audio/tests/run.sh /tmp/audio-test
```

No phone and no network.  The suite builds the replacement, the emulated kernel
and the harness, generates the mixer table, the PCM link table and the fake
`/proc`/`/sys` tree from the phone's kernel source, then runs the stock module
and the replacement over every scenario and compares the results line by line:
the calls the HAL makes, the mixer controls it writes, the PCM opens, writes
and reads with their exact parameters and payloads, and the speech packets it
decides to send.  It exits non-zero on any difference that is not listed with a
budget and a reason in `known_diff()`.

The suite refuses to run on a host whose PID counter is past 65535: 32-bit
bionic keeps a thread id in the 16-bit owner field of `pthread_mutex_t` and
every guest would abort at its first lock, stock and replacement alike
(`docs/TESTING.md`).  Run it on a freshly booted host: two full runs passed
while this branch was written, and the third could not start because the counter
had gone past the limit in between.

Three scenarios are skipped for a reason that belongs to the blob, not to the
replacement: the stock module's capture provider reads PCM from its own thread,
so the number of identical reads in `play_bt` and `mic_gain` varies between two
runs of the blob itself.

## Risks on the first boot

- **No sound at all** is the failure this component has had twice, and both
  times the cause was a PCM parameter set the kernel refuses.  The first
  `pcm_open` failure prints `pcm_open(card 0, device N) failed: cannot set hw
  params: Invalid argument` from the `audio` tag and `open_output_stream`
  returns `No such device`; check that line first, then `NOTES-playback.md`.
- Capture is now opened at a fixed 48 kHz stereo and converted in the HAL.  If
  the ADC path really runs at another rate on some unit, a recording would
  sound slow or fast rather than fail; the parameter set is the stock one, so
  this is only a risk if the stock HAL was wrong too.
- The linear rate converter (`src/resample.c`) is not libblisrc: FM playback at
  44.1 kHz and any capture at a rate other than 48 kHz go through it.  It is
  plain interpolation, so there is no anti-alias filtering on the way down.
- Calls depend on the modem: the speech port is opened at device open, and if
  the modem never becomes ready the call still works locally but the far end
  hears nothing.  Logcat shows `ccci: modem state N, call control will be best
  effort`, and `ccci: the modem port failed, signalling is off until the next
  call` after the port answers `ENODEV` or `ETXTBSY` (modem crashed).
- The call uplink is narrowed: no AEC/NR/AGC (`libspeech_enh_lib.so` is not
  reproduced), so a call in a noisy room is worse than with the stock HAL.
- Nothing here writes identity data (IMEI/MAC/serial), dials, sends messages or
  reaches emergency numbers: the HAL opens PCM devices, mixer controls, the
  speech port and its own configuration file.

## Going back to the blob

Remove `audio` from `MTKOSS_COMPONENTS` (and from `MTKOSS_BUILD_COMPONENTS`) and
drop the stock module from `MTKOSS_audio_REPLACES`; the vendor makefile then
installs `proprietary/system/lib/hw/audio.primary.$(TARGET_BOARD_PLATFORM).so`
again.  On a running phone the swap is the file itself plus a restart of
`audioserver` (`adb shell stop audioserver; adb shell start audioserver`), which
reloads the module; a reboot also does.  The two modules are drop-in: same HAL
name, same module API version (1), same device nodes.  Removing the `nvram`
component as well is only needed if `audio` goes; it has no effect on the stock
module.
