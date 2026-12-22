# NOTES: playback and capture parameters on the CT07 kernel

Why the open `audio.primary.mt6737t.so` had no playback, and what it has to ask
the kernel for instead.  Evidence is marked as in `SPEC.md`:

- **[blob addr]** — read out of the closed module
  (`/system/lib/hw/audio.primary.mt6737t.so` of the stock Android 6 image),
  virtual address in the ELF;
- **[blob log]** — a line the stock module itself printed under `tests/`
  (the recorder captures `__android_log_print`);
- **[phone log]** — a line from a logcat capture of the *phone* running the
  stock module; quoted verbatim, the capture itself is not stored here;
- **[kern file:line]** — the phone's 3.18 kernel source, `ct07_go_defconfig`
  (`CONFIG_MT_SND_SOC_V3=y`, `arch/arm64/configs/ct07_go_defconfig:358`), so
  `sound/soc/mediatek/mt_soc_audio_v3/`;
- **[guess]** — a guess, with what would settle it.

## 1. The failure

`audioserver` loads the module, `init_check` passes, the mixer opens and the
routes are configurable, but the first output stream does not exist:

```
E audio   : pcm_open(card 0, device 8) failed: cannot set hw params: Invalid argument
W DeviceHAL: Error from HAL Device in function open_output_stream: No such device
I AudioHwDevice: openOutputStream(), HAL returned sampleRate 48000, Format 0x1, channelMask 0x3, status -19
W APM_AudioPolicyManager: Cannot open output stream for devices type:0x2,@: on hw module primary
```

**[phone log]**, image with the open module.  AudioPolicyManager then has no
primary output at all ("Default device type:0x2,@: is unreachable"), which is
the no-sound symptom; the same phone with the stock module plays on speaker,
earpiece and headset.

`cannot set hw params` is `libtinyalsa`'s message for a failed
`SNDRV_PCM_IOCTL_HW_PARAMS` (`external/tinyalsa/pcm.c:948-950`), i.e. the
kernel refused the parameter set with `EINVAL` — not a missing node, not a
busy device.

## 2. What the stock module asks for

The stock playback handler builds its `struct pcm_config` from what the link
offers, not from a constant:

| where | what |
|---|---|
| `AudioALSAPlaybackHandlerNormal::open()` 0x9898c | `pcm_params_get(card, pcmindex, 0)` (0x98b38), then `pcm_params_get_max(params, PCM_PARAM_BUFFER_BYTES)` (0x98b4c, parameter number 13) |
| 0x98bb0-0x98bd8 | `period_size = max_buffer_bytes / (channels * 2) / (4 or 2)`, with `channels = 2` and `period_count = 2` written into the config |
| 0x98bbc-0x98c30 | config at `this+0x128`: `channels` 2, `rate` from `ChooseTargetSampleRate()` (0x98b88), `period_size` as computed, `period_count` 2, `format` from `transferAudioFormatToPcmFormat()` (0x98be0), the three thresholds 0 |
| `AudioALSAPlaybackHandlerBase::openPcmDriver()` 0x96900 | `pcm_open(0, device, 8, this+0x128)` at 0x969a0 — card 0, flags 8 = `PCM_OUT \| PCM_MONOTONIC` |

The divisor is the bit converter's output width: 2 bytes when its format word
is 1, 4 bytes otherwise (0x98bcc-0x98bd8); for the 16-bit-in/32-bit-out
converter this phone uses (`initBitConverter(), audio_format: 0x1 => 0x4`)
every frame is `channels * 4` bytes, so

```
period_size_frames = buffer_bytes_max / (channels * bytes_per_sample * period_count)
```

which is half the link's buffer, i.e. the whole buffer with the two periods the
module asks for.

The phone agrees, on the same link:

```
AudioALSAPlaybackHandlerNormal: AudioALSAPlaybackHandlerNormal::open() pcmindex = 8
AudioALSAPlaybackHandlerBase:  Period size:	min=0		max=16384
AudioALSAPlaybackHandlerBase: Period count:	min=1		max=4
AudioALSAPlaybackHandlerBase: PCM_PARAM_BUFFER_BYTES :	 max=32768
AudioALSAPlaybackHandlerNormal: ChooseTargetSampleRate SampleRate = 48000 outputdevice = 2
AudioALSAPlaybackHandlerBase: transferAudioFormatToPcmFormat(), audio_format(0x4) => pcm_format(0x1)
AudioALSAPlaybackHandlerNormal: open(), mConfig: channels = 2, rate = 48000, period_size = 2048, period_count = 2, format = 1
AudioALSAPlaybackHandlerNormal: SetLowJitterMode() bEanble = 1 SampleRate = 48000
AudioALSAPlaybackHandlerBase: +openPcmDriver(), pcm device = 8
```

**[phone log]**, stock module, speaker (`output_devices = 0x2`).  So the stock
request on this phone is

| field | value | source |
|---|---|---|
| card | 0 (`mt-snd-card`) | **[kern]** `mt_soc_machine.c:1133` |
| PCM device | 8 = `I2S0DL1_PLayback` | **[phone log]** `pcmindex = 8`, **[kern]** `mt_soc_machine.c:930-940` |
| direction | playback | **[kern]** `mt_soc_dai_stub.c:320-331` (the I2S0DL1 CPU DAI has `.playback` only, `soc-pcm.c:2464-2480`) |
| rate | 48000 (the client rate, mapped by `ChooseTargetSampleRate`) | **[phone log]**, **[blob addr]** 0x988bc |
| channels | 2 | **[phone log]**, **[blob addr]** 0x98bbc |
| format | 1 = `PCM_FORMAT_S32_LE` | **[phone log]**, **[blob addr]** 0x98be0 |
| period_size | 2048 frames (= `32768 / 16`) | **[phone log]**, **[blob addr]** 0x98bb0-0x98bd8 |
| period_count | 2 | **[phone log]**, **[blob addr]** 0x98bc4 |
| flags | `PCM_OUT \| PCM_MONOTONIC` (8) | **[blob addr]** 0x96998 |

The same handler and the same PCM device serve speaker, earpiece and wired
headset: the device only changes the mixer sequences applied *after* the PCM is
open (section 5), and `AudioALSAPlaybackHandlerNormal::open()` logs the same
config for all three.  Which number "device 8" is, the module does not
hardcode: it looks the stream name up in `/proc/asound/pcm`
(`AudioALSADeviceParser::GetPcmIndexByString()`, 0xb434c, used at 0x98ac8;
**[phone log]** `stringpair = I2S0DL1_PLayback`, `compare success = 8`).  On
this kernel that table is the `mt_soc_dai_common[]` order
(`sound/soc/mediatek/mt_soc_audio_v3/mt_soc_machine.c:848-1102`) and the phone
prints exactly it, `00-08: I2S0DL1_PLayback` **[phone log, /proc/asound/pcm]**
— so 8 is right on this kernel and the replacement keeps using it.

### 2.1 The headphone-impedance probe

On a route change to a headset the module opens, starts, stops and closes the
impedance PCM on the same card:

| field | value | source |
|---|---|---|
| device | 20 = `HP_IMPEDANCE_Playback` | **[blob addr]** `OpenHpImpeDancePcm()` 0x984d0, `GetPcmIndexByString` at 0x98520 |
| rate | the stream's rate (`[this+0xc]+0x1c`) | **[blob addr]** 0x985c8 |
| channels / count | 2 / 2 | **[blob addr]** 0x985e8, 0x985ec |
| format | 0 = `PCM_FORMAT_S16_LE` | **[blob addr]** 0x985f8 (config word 0 at `this+0x1d0`) |
| period_size | `buffer_bytes_max >> 3` frames | **[blob addr]** 0x98590 (`pcm_params_get_max(..., 13)`), 0x985c0 (`lsr r6, r6, #3`) |

`>> 3` is `buffer_bytes_max / (2 channels * 2 bytes) / 2 periods`: the same
"whole buffer in two periods" rule as playback, for 16-bit frames.

### 2.2 Capture

The capture path is the one described in `SPEC.md` §4.2 and is unchanged by
this work: card 0, device 1 (`MultiMedia1_Capture`), 48000 Hz, two channels,
`PCM_FORMAT_S32_LE`, 960-frame periods, four periods — 960 = 48000/50, a 20 ms
period, and 960 × 8 × 4 = 30720 bytes stay inside the link's 36864 bytes.
The replacement keeps its documented difference (it opens the link at the
client's rate and channel count, `SPEC.md` §11).

### 2.3 The voice link

Unchanged, and already what the module does: card 0, device 2 (`Voice_MD1`),
16000 Hz, two channels, `PCM_FORMAT_S16_LE`, 1024-frame periods, two periods
(**blob trace** `PCM open card=0 device=2 dir=in rate=16000 ch=2 fmt=0
period=1024 count=2`; the number is small enough to survive the period limit
below, 1024 × 4 × 2 = 8192 bytes).

## 3. What the kernel accepts

`num` in `snd_pcm_new()` is the link index (`sound/soc/soc-pcm.c:2454`,
2479-2495), so the PCM device numbers are the `mt_soc_dai_common[]` order.  Per
link the constraints are the link's platform driver (`snd_pcm_hardware`, copied
into `runtime->hw` in its `open()`), the CPU DAI and the codec DAI
(`snd_soc_dai_driver.playback/capture`), plus the rate list its `open()` adds
with `snd_pcm_hw_constraint_list()`.  For the devices this HAL opens:

| dev | link | platform driver | buffer_bytes_max | period_bytes_max | periods | rates | ch | formats |
|---|---|---|---|---|---|---|---|---|
| 0 | MultiMedia1 (DL1) | `mt_soc_pcm_dl1.c:153-162`, 307 (`GetPLaybackSramFullSize()`) | 32768 (SRAM) / 36864 (DRAM) | 36864 | 1..4 | high list | 1..2 | ADV |
| 1 | MultiMedia2 (UL1 capture) | `mt_soc_pcm_capture.c:81-96`, 371-381 | 36864 | 36864 | 1..36864 | normal list | 1..2 | ADV |
| 2 | Voice_MD1 | `mt_soc_pcm_voice_md1.c:94-114` | 36864 | 36864 | 1..4096 | {8000,16000,32000} | 1..2 | STD |
| 8 | I2S0DL1OUTPUT | `mt_soc_pcm_dl1_i2s0Dl1.c:122-136`, 303-313 | 32768 (SRAM) / 36864 (DRAM) | 49152 | 1..4 | high list | 1..2 | ADV |
| 20 | HP_IMPEDANCE | `mt_soc_pcm_hp_impedance.c:97-112`, 187-191 | 36864 | 36864 | 1..4 | high list | 1..2 | ADV |

- the size constants: `mt_soc_pcm_common.h:110-125` (`MAX_BUFFER_SIZE`,
  `Dl1_MAX_BUFFER_SIZE`, `UL1_MAX_BUFFER_SIZE`, all 36 KiB),
  `mt_soc_pcm_common.h:179-182` (`SOC_NORMAL_USE_CHANNELS_*`,
  `SOC_NORMAL_USE_PERIODS_MAX` = 4, `SOC_NORMAL_USE_BUFFERSIZE_MAX` = 48 KiB);
- the SRAM branch: `GetPLaybackSramFullSize()` clamps the 36 KiB request to the
  internal SRAM, `AFE_INTERNAL_SRAM_SIZE = 0x8000`
  (`AudDrv_Afe.h:387`, `mt_soc_afe_control.c:279-290`), and it is taken while
  another playback stream holds it (`SRAM_STATE_FREE` /
  `mt_soc_pcm_dl1_i2s0Dl1.c:303-313`).  The phone's first stream reports 32768
  **[phone log]** and the second stream of a pair gets 36864 **[guess: the
  branch is the code's, but only one stream was open in the capture]**;
- the rate lists: `mt_soc_pcm_common.h:190-207` (`normal` 8000..48000 in nine
  steps, `high` 8000..192000 in thirteen, `voice` {8000,16000,32000}) added by
  each driver's `open()`, e.g. `mt_soc_pcm_dl1_i2s0Dl1.c:292-296,326`;
- the per-link CPU DAI ranges: `mt_soc_dai_stub.c:92-104` (DL1),
  320-331 (I2S0DL1 playback 8000..192000, 1..2 channels);
- the format masks: `mt_soc_pcm_common.h:155-171` (`SND_SOC_ADV_MT_FMTS`
  incl. `S32_LE`, `SND_SOC_STD_MT_FMTS` 16-bit only).

## 4. Why `period_size = 0x0FFFFFFF` is refused

`libtinyalsa`'s `pcm_open()` sends the period size as a *lower bound* and the
period count, rate, channels and frame bits as exact values
(`external/tinyalsa/pcm.c:921-929`).  The kernel then

1. derives `PERIOD_BYTES = PERIOD_SIZE * FRAME_BITS / 8`
   (`sound/core/pcm_native.c:2099-2101`);
2. intersects that with `[period_bytes_min, period_bytes_max]` of the link
   (`sound/core/pcm_native.c:2163-2165`, `hw->period_bytes_max`), and
   `BUFFER_BYTES` with `[period_bytes_min, buffer_bytes_max]`
   (`pcm_native.c:2173-2175`);
3. fails the whole ioctl with `-EINVAL` as soon as one interval comes out empty
   (`pcm_native.c:306-309`).

For PCM device 8, `period_bytes_max` is 49152
(`mt_soc_pcm_dl1_i2s0Dl1.c:134`, `SOC_NORMAL_USE_BUFFERSIZE_MAX`) and a frame
is 8 bytes, so a period may be at most 6144 frames.  `0x0FFFFFFF` frames ask
for `0x3FFFFFFC` bytes — five orders of magnitude over the limit, and a lower
bound cannot be clamped downwards, so the interval is empty and the open fails
exactly as the log says.  The stock request, 2048 frames = 16384 bytes with two
periods = 32768 bytes, sits inside both limits and is accepted.

(The 32-bit frame assumption is not a guess: with `PCM_FORMAT_S32_LE` the frame
bits are 32 (`pcm_format_to_bits(1)`), and `param_set_int()` on
`SNDRV_PCM_HW_PARAM_FRAME_BITS` sets 32 exactly.)

## 5. How the bogus value got into the specification

`SPEC.md` §4.1 said the module "asks for period_size 0x0FFFFFFF".  That value
is an artefact of the test world: the emulated `pcm_params_get_max()` in
`tests/halrec.c` answered `0xFFFFFFFF` for every parameter it did not model,
including `PCM_PARAM_BUFFER_BYTES` (13), and `0xFFFFFFFF / 16 = 0x0FFFFFFF` is
exactly what the recorder logged for the stock module.  On the phone the same
instruction sequence reads 32768 and asks for 2048.  The replacement trusted
the recorded number and hardcoded it, which is why it fails on hardware and
passes in the old test world.  `tests/` now models the buffer size, and
`SPEC.md` §4.1 is corrected.

## 6. Mixer controls per route

The sequences are data (`/system/etc/audio_device.xml`), applied by name; the
PCM is opened first and the device sequences follow:

```
AudioALSAPlaybackHandlerBase: +openPcmDriver(), pcm device = 8        (36.841)
AudioALSAPlaybackHandlerNormal: SetLowJitterMode() bEanble = 1 SampleRate = 48000
AudioALSAHardwareResourceManager: +startOutputDevice(), new_devices = 0x2  (36.858)
AudioALSADeviceConfigManager: ApplyDeviceTurnonSequenceByName() DeviceName = headphone_output
AudioALSADeviceConfigManager: cltname = Audio_Amp_R_Switch cltvalue = On
AudioALSADeviceConfigManager: cltname = Audio_Amp_L_Switch cltvalue = On
AudioALSADeviceConfigManager: ApplyDeviceTurnonSequenceByName() DeviceName = ext_speaker_output
AudioALSADeviceConfigManager: cltname = Ext_Speaker_Amp_Switch cltvalue = On
```

**[phone log]**, stock module, speaker.  Per device:

| device | sequences (turn-on, reverse on turn-off) | controls written |
|---|---|---|
| speaker | `headphone_output`, `ext_speaker_output` | `Audio_Amp_R_Switch=On`, `Audio_Amp_L_Switch=On`, `Ext_Speaker_Amp_Switch=On` |
| earpiece | `receiver_output` | `Voice_Amp_Switch=On` |
| wired headset / headphone | `headphone_output` | `Audio_Amp_R_Switch=On`, `Audio_Amp_L_Switch=On` |
| headset + speaker | `headphone_output`, `ext_speaker_output` | both sets |
| low-jitter (`Audio_I2S0dl1_hd_Switch`) | written by the module, not the XML | `On` before `pcm_open` at 48000 Hz, `Off` after `pcm_close` |

The replacement applies the same sequences in the same order
(`src/routes.c`, `src/streams.c`) — that part was never the problem: with the
old module the log shows the input route sequences being applied normally and
`builtin_Mic_SingleMic.turnon Audio_ADC_1_Switch = On` **[phone log]**; only the
output path died at `pcm_open`.

## 7. The input device list

The other `audioserver` complaint,

```
E APM_AudioPolicyManager: onNewAudioModulesAvailableInt: Input device list is empty!
```

is not a property of our module, and the second phone capture (the one with
the round-1 fix, `oss4/`) shows it is still not.  It appears **twice in the
stock image's log as well**, in both captures, immediately after
`loadHwModule() Loaded a2dp audio interface` and `Loaded usb audio interface`
**[phone log]**.  The source says why:

```c
const DeviceVector &supportedDevices = inProfile->getSupportedDevices();
DeviceVector availProfileDevices = supportedDevices.filter(mInputDevicesAll);
if (availProfileDevices.isEmpty()) {
    ALOGE("%s: Input device list is empty!", __FUNCTION__);
```

`AudioPolicyManager::onNewAudioModulesAvailableInt()`
(`frameworks/av/services/audiopolicy/managerdefault/AudioPolicyManager.cpp:4697-4699`):
the message is printed per newly loaded module whose input profiles name no
attached device.  A2DP and USB have an input profile (SCO/A2DP-in, USB-in) and
no such device in this device tree's `audio_policy_configuration.xml`, so each
of them logs it once; the primary module logs it **never**, in either image.
The available input *devices* the policy has are also identical in both
captures (`dumpsys media.audio_policy`: Built-In Mic `0x80000004`, FM tuner,
Telephony Rx, all four with the same profiles), as is the primary input the
framework opens (`devices = 0x80000004`, 48 kHz, two channels, source 1
recognition **[phone log]** both sides) and the two record threads it keeps
(`dumpsys media.audio_flinger`: `AudioIn_E`, `AudioIn_16`).

So the input side of the policy is not something the HAL can change, and no
capture was attempted in either phone capture to compare further.  What the
HAL *does* ask the capture link for was wrong in a different way and is
section 3 below.

## 8. Audit of the emulated kernel

The emulated PCM answers in `tests/halrec.c` were checked against the kernel
source; `tests/run.sh check_world()` fails the run if a value below drifts.

| emulated answer | kernel source that gives the same answer |
|---|---|
| device numbers 0,1,2,8,20 with those directions | `soc-pcm.c:2454`, 2479-2495 (`snd_pcm_new(..., num, playback, capture, ...)`, `num` = link index) and `mt_soc_machine.c:848-1102` |
| 0 is playback-only, 1 capture-only, 8 playback-only | `mt_soc_dai_stub.c:92-104` (DL1 has `.playback`), 105-118 (UL1 has `.capture`), 320-331 (I2S0DL1 has `.playback`); `soc-pcm.c:2464-2480` |
| device 2 and 20 both directions / playback | `mt_soc_pcm_voice_md1.c:100-114` (both), `mt_soc_pcm_hp_impedance.c:97-112` (`.info` + playback-only open) |
| rate lists (high/normal/voice) | `mt_soc_pcm_common.h:190-207`, added by `mt_soc_pcm_dl1_i2s0Dl1.c:292-296,326`, `mt_soc_pcm_capture.c:351-355,389`, `mt_soc_pcm_voice_md1.c:94-97,161`, `mt_soc_pcm_hp_impedance.c:187-191,207` |
| channels 1..2 everywhere | `mt_soc_pcm_common.h:178-179`, `mt_soc_dai_stub.c:97-98` |
| `buffer_bytes_max` 32768 first / 36864 later on 8 | `mt_soc_pcm_dl1_i2s0Dl1.c:303-313`, `mt_soc_afe_control.c:158,279-290`, `AudDrv_Afe.h:387` |
| `buffer_bytes_max` 36864 on 1, 2, 20 | `mt_soc_pcm_capture.c:92-93`, `mt_soc_pcm_voice_md1.c:111-112`, `mt_soc_pcm_hp_impedance.c:108-109` with `mt_soc_pcm_common.h:110-125` |
| `period_bytes_max` 49152 on 8, 36864 elsewhere | `mt_soc_pcm_dl1_i2s0Dl1.c:134`, `mt_soc_pcm_capture.c:93`, `mt_soc_pcm_voice_md1.c:112`, `mt_soc_pcm_hp_impedance.c:109` |
| `periods_max` 4 on 8 and 20 | `mt_soc_pcm_common.h:181` via `mt_soc_pcm_dl1_i2s0Dl1.c:136`, `mt_soc_pcm_hp_impedance.c:111` |
| `EINVAL` when `period_size * frame_bytes > period_bytes_max` or `period_size * periods * frame_bytes > buffer_bytes_max` | `pcm_native.c:2099-2101`, 2163-2165, 2173-2175, 306-309 |
| `EINVAL` when the rate is not in the link's list | `pcm_native.c:1976-1983` (`snd_pcm_hw_rule_rate`), added by `snd_pcm_hw_constraint_list()` in each driver's `open()` |
| `EINVAL` when the frame format is not in the link's mask, and the mask `pcm_params_format_test()` answers | `pcm_native.c` intersects the FORMAT mask with `hw->formats`; the masks are `SND_SOC_ADV_MT_FMTS` / `SND_SOC_STD_MT_FMTS` (`mt_soc_pcm_common.h:155-171`), which `tests/gen_pcm_limits.py` reads out of each driver's `snd_pcm_hardware` |
| device 14 takes 32-bit frames at 44100 Hz; devices 22 and 12 only 16-bit | `mt_soc_pcm_fmtx.c:140-149` (ADV formats, FM rate list), `mt_soc_pcm_fm_i2s_awb.c:80-89`, `mt_soc_pcm_bt_dai.c:69-78` (STD) |
| the FM transmit link's buffer is 32768 while the SRAM is free | `mt_soc_pcm_fmtx.c:307-313` (`GetPLaybackSramFullSize()`), `AudDrv_Afe.h:387` |
| the negotiated `period_size` is written back to the caller's config | `external/tinyalsa/pcm.c:953-956` |

Not modelled, and why:

| answer | why it does not change a decision |
|---|---|
| `PCM_PARAM_PERIOD_SIZE`/`PERIODS` maxima reported to the module | the module logs them (`Period size: min=0 max=16384`) and branches only on `PCM_PARAM_BUFFER_BYTES` **[blob addr]** 0x98b4c |
| the first `pcm_start()` failing with `EPIPE` | the phone shows `openPcmDriver(), pcm_start(...) fail due to cannot start channel: Broken pipe` and the module carries on **[phone log]**; both sides ignore a failed start, and modelling a one-shot failure would make the trace depend on call order rather than on behaviour |
| `hw->info` (`MMAP`/`RESUME`) | neither side requests mmap: `param_set_mask(ACCESS, RW_INTERLEAVED)` (`external/tinyalsa/pcm.c:940-946`), no `PCM_MMAP` flag |

## 9. Unknowns

- Which concrete rate `ChooseTargetSampleRate()` returns for the framework's
  non-standard rates (it maps 192000/96000 when `DeviceSupportHifi()` says so,
  and everything above 48000 to 44100 otherwise, **[blob addr]** 0x988bc-0x98930);
  the replacement uses the client rate on the playback link, which takes every
  rate in its list.  A capture with a client rate above 48000 on a real phone,
  or a `dumpsys media.audio_flinger` after a 96 kHz stream, would settle it.
- Whether the stock HAL holds an FM capture stream open at a client rate other
  than 48 kHz; it opens 48 kHz for the recorded case, and the replacement
  resamples to whatever the client asked for.  An FM app that opens the tuner
  at 44.1 kHz on a real phone would settle it.
- Whether the second playback stream on the phone really gets 36864 bytes: the
  code says so (`SRAM_STATE_FREE` branch), the capture only had one stream.
- Whether `period_count` 2 with `period_size` = half the buffer is what the
  kernel ends up programming, or the ALSA layer rounds it up in
  `snd_pcm_hw_params_choose()` (`pcm_lib.c:1708-1732`); the module reads the
  negotiated value back (`external/tinyalsa/pcm.c:953-956`), so either way the
  HAL writes one period at a time.

## 10. The FM, BT and capture links: why the round-1 fix was still not enough

Round 1 fixed the parameters of the *speaker/earpiece/headset* handler.  Three
other things were wrong in the same way, and the phone's second capture
(`oss4/`) is what made them visible: capture was opened at the client's rate and
channel count instead of 48 kHz stereo, FM playback went to the wrong link with
a frame format that link refuses, FM capture likewise, and BT SCO capture never
opened at all.  None of the four is a property of the framework; each is a
parameter set the kernel refuses or would drive wrongly.

### 10.1 FM and BT: measured, then matched

`scenario play_fm` and `scenario play_bt` in `tests/` trace the stock module
opening these links.  The blob's own trace, from a recorded run:

```
PCM params_get card=0 device=14 dir=out
PCM open card=0 device=14 dir=out rate=44100 ch=2 fmt=1 period=2048 count=2
PCM write card=0 device=14 bytes=3536 / 3528
PCM open card=0 device=22 dir=in rate=48000 ch=2 fmt=0 period=2048 count=8
PCM read card=0 device=22 bytes=8192      (repeats while the stream is open)
PCM open card=0 device=12 dir=in rate=8000 ch=1 fmt=0 period=2048 count=4   (BT SCO capture)
```

So the stock module asks for

| link | device | rate | ch | format | period | periods | source |
|---|---|---|---|---|---|---|---|
| FM playback | 14 `FM_MRGTX_Playback` | 44100 | 2 | S32_LE (1) | 2048 | 2 | **[blob log]** `play_fm` |
| FM capture | 22 `FM_I2S_Capture` | 48000 | 2 | S16_LE (0) | 2048 | 8 | **[blob log]** `play_fm` |
| BT SCO capture | 12 `VOIP_Call_BT_Capture` | the client's (8000) | the client's (1) | S16_LE (0) | 2048 | 4 | **[blob log]** `play_bt` |
| BT SCO playback | — | — | — | — | — | — | refused with `-EINVAL` by the blob **[blob log]** `OPEN_OUT BT_SCO_HEADSET ... -> rc=-22` |

The kernel agrees with every one of those numbers:

- **44100 Hz is the only usable FM transmit rate here**: the driver's `open()`
  adds `soc_fm_supported_sample_rates = {32000, 44100, 48000}`
  (**[kern]** `mt_soc_pcm_common.h:190-207`, applied at
  `mt_soc_pcm_fmtx.c:294-298, 327`), and the FM broadcast rate is 44100.
- **device 22 and device 12 take 16-bit frames only**: both platform drivers
  use `SND_SOC_STD_MT_FMTS` (**[kern]** `mt_soc_pcm_fm_i2s_awb.c:80`,
  `mt_soc_pcm_bt_dai.c:69`, mask at `mt_soc_pcm_common.h:163-171`), while the
  FM transmit link (14) takes `SND_SOC_ADV_MT_FMTS` and therefore S32
  (`mt_soc_pcm_fmtx.c:140`, `mt_soc_pcm_common.h:155-161`).  A 32-bit request
  on a STD link is exactly what `SNDRV_PCM_HW_PARAMS` refuses with `-EINVAL`,
  which is what the round-1 replacement did (`repl.play_fm.pcm`: `PCM open
  card=0 device=21 dir=out rate=48000 ch=2 fmt=1 period=4096 count=2 -> cannot
  set hw params`, and the same on 21-in and 12-in).
- **the periods follow the same rule as playback**: `buffer_bytes_max /
  frame_bytes / period_count`.  For 14 that is 32768/8/2 = 2048 (the SRAM
  size, **[kern]** `mt_soc_pcm_fmtx.c:307-313`, `AudDrv_Afe.h:387`), for 22
  65536/4/8 = 2048 (`FM_I2S_MAX_BUFFER_SIZE`, `mt_soc_pcm_common.h:150`, with
  `FM_I2S_MAX_PERIOD_SIZE = MRGRX_MAX_BUFFER_SIZE`, :146-152) and for 12
  16384/4/4 = 2048 (`BT_DAI_MAX_BUFFER_SIZE`).

The replacement now opens those links with those parameters
(`src/streams.c` `out_link_params()` / `in_link_params()`): it asks the link
which frame format it takes (`pcm_params_format_test()`) and how large a buffer
it offers (`pcm_params_get_max(PCM_PARAM_BUFFER_BYTES)`), then converts the
client's stream to the link's rate with `src/resample.c`.  `tests/run.sh`
`play_fm` now compares the whole PCM trace, and `play_fm.pcm` is compared with a
budget of 7 lines that are all named in `known_diff()`.  FM playback at a client
rate other than 44100 Hz is the same code path; the phone was never asked to
play FM, so that conversion is measured in the harness only.

Two things on this path are still the blob's, not ours:

- **the converter's frame counts and sample values.**  libblisrc emits 442
  frames for the first 480 the client writes and 441 for the next 480; the
  linear converter here emits 441 for both, so a write length differs by one
  frame.  The *samples* differ too (the harness hashes them): a polyphase
  resampler and a linear one do not produce the same numbers, and there is no
  open description of libblisrc's filter to copy.
- **FM chip and BT SCO control.**  The blob opens `/dev/fm` and writes the four
  `Audio_PGA*_Setting` controls for both; the replacement does neither
  (`SPEC.md` section 9).

### 10.2 Capture: 48 kHz stereo, then converted

The stock capture provider records at a fixed 48 kHz stereo with 32-bit frames
and converts for the client — the same handler serves the built-in mic, the
wired headset mic and the BT SCO uplink (`capture` and `play_bt` scenarios):

```
PCM open card=0 device=1 dir=in rate=48000 ch=2 fmt=1 period=960 count=4
PCM read card=0 device=1 bytes=7680
```

960 frames is a 20 ms period at 48 kHz (`48000 / 50`); the read is one period,
7680 bytes = 960 × 2 × 4.  `get_input_buffer_size()` and
`in_get_buffer_size()` are the client's side of the same arithmetic: 320 bytes
for the phone's 8 kHz mono stream (160 frames × 2 bytes), 3840 for 48 kHz
stereo — the number the phone logs (`AudioALSAStreamIn: set() done, sampleRate =
48000, num_channels = 2, buffer_size=3840` **[phone log]**), which the
replacement reproduces.

The replacement now opens this link with exactly the stock parameters and
converts, instead of asking the kernel for the client's rate and channel count:

- the 24-bit samples of the left channel become 16-bit ones for every client
  channel, without the DC offset and with the digital microphone gain
  (`SPEC.md` section 4.2);
- the 16-bit FM and Bluetooth links are averaged for a mono client;
- the rate is converted with `src/resample.c` when the client's is not 48 kHz;
- the period is `rate / 50` frames, four periods.

`tests/run.sh` `capture` now reports `same` for the whole PCM trace (`device=1
dir=in rate=48000 ch=2 fmt=1 period=960 count=4`, one 7680-byte read per client
read).  What still differs is the second read's first byte: the blob's
resampler output starts at `0xfe` (and `0xda` on the BT uplink) where the linear
one starts at `0x00`, a 4-line budget in `known_diff()` with that reason.

Whether the kernel would have driven the ADC correctly at 8 kHz mono — the
round-1 request — is now moot, but it is worth recording that the driver
programs the ADC I2S rate from `runtime->rate` (`mt_soc_pcm_capture.c:119-135`,
`ConfigAdcI2S()`), so it was not a request that only *looked* odd.

## 11. The other two lines in the phone's second capture

Neither comes from this HAL, and both are recorded here so the next reader does
not chase them again.

### 11.1 `ccci: write(msg 0x2f02) failed: Text file busy`

`0x2f02` is `MSG_SET_UL_MUTE` (`src/speech.c`), sent when an input stream starts
or the mic is muted.  `ETXTBSY` is what this kernel's CCCI character driver
returns for an audio port while the modem is in `EXCEPTION`
(`dev_char_write()`:

```c
if (port->modem->md_state == EXCEPTION && port->tx_ch != CCCI_MD_LOG_TX
    && port->tx_ch != CCCI_UART1_TX && port->tx_ch != CCCI_FS_TX)
    return -ETXTBSY;
```

**[kern]** `drivers/misc/mediatek/eccci/port_char.c:405-411`).  The same driver
answers `-ENODEV` while the modem is booting or gated
(`port_char.c:400-404, 411-413`), which is the `0x2f76` error of the first
capture.  In other words the write did not fail because of the HAL: the modem
had crashed, and the port cannot accept anything until it is reset.

The replacement now treats `ETXTBSY` like `ENODEV` — one error line, then it
stops writing for the rest of the call instead of retrying every message
(`src/speech.c`, `ccci_send_extra()`).  Nothing else changes: the call audio
path is local, and the modem side is reopened at the next call.  `tests/run.sh`
`check_ack_modes()` runs the same call sequence with the port failing this way
from the sixth write and requires the HAL to finish, to keep the number of
write attempts bounded, and to play afterwards.

The stock HAL cannot be compared here: its log in the same capture shows no
equivalent line because its speech driver logs at a different tag and level,
and the harness models the port, not the stock driver's retry logic
(`known_diff()` has no entry for it, and the `ccci`/`devh` kinds are reported,
not compared).

### 11.2 `createTrack_l(): mismatch between requested flags (00000004) and output flags (00000002)`

`0x4` is `AUDIO_OUTPUT_FLAG_FAST` on the track and `0x2` is
`AUDIO_OUTPUT_FLAG_PRIMARY` on the output thread.  The line is **identical in
the stock image's capture** (`AudioFlinger` prints it once in both, when the
lock screen's sound is played) and so is everything that decides it:
`dumpsys media.audio_policy` lists the same single output in both — `Flags
00000002`, latency 170 ms, 48 kHz, `0x3` channels — because the output profiles
come from `/vendor/etc/audio_policy_configuration.xml`, which this HAL does not
control, and `AudioTrack` logs its own
`AUDIO_OUTPUT_FLAG_FAST denied by server; frameCount 0 -> 8329` in both.  The
stock HAL does not offer a fast output on this device either; there is nothing
to fix, and the tests do not compare framework logs.

## 12. What the second full run compares

- every scenario in `must_kinds` (`steps ctl pcm ccciq dev cccinode`) is
  compared line by line, in order, except the differences listed with a budget
  and a reason in `known_diff()`;
- `play_fm` is compared now (it used to be skipped: the blob's own read count
  varies with how long the capture provider thread lives, so identical
  consecutive reads are collapsed before comparing, as in `capture`).  Its PCM
  trace now matches except for the seven lines named in `known_diff()`: one
  write length off by a frame, one extra parameter query, and the two PCMs the
  replacement stops and closes where the blob leaves them open
  (deliberate difference 3);
- `capture` no longer carries a PCM difference at all: the link parameters
  (48 kHz stereo S32, 960-frame periods, four periods) and the 7680-byte read
  sizes are the stock ones, and the whole trace compares line for line;
- `play_bt` steps dropped from twelve changed lines to four (both sides now
  refuse the SCO output with `-EINVAL` and open the BT capture link with the
  same parameters), and its control trace to the four PGA writes the blob makes
  for the SCO path.

Two full runs of the suite passed (`exit status 0`, all 38 scenario headings,
including the five ack modes with the new `exception` one) while this work was
being done.  Three robustness edits came after the last of those runs: a mono client stream
on a rate-converting output path is duplicated into a stereo pair before
converting, the output buffer is sized for upsampling as well as downsampling,
and the capture period buffer grows when a route change opens a link with a
larger period (built-in mic 7680 bytes, FM tuner 8192).  `play_fm`, `capture`
and `play_bt` were re-run after the first two and compare exactly as above; the
third is a reallocation in the read path that no scenario reaches (none routes
an input stream from the mic to the FM tuner), and it was checked by compiling
the module with the platform's `-Wall -Werror` only.  The suite could not be run in full a third
time: the host's PID counter passed 65535 during that run, at which point every
32-bit guest aborts at its first mutex lock and `tests/run.sh` refuses to start
(`host pid counter is at N, above the 65535 that 32-bit bionic accepts`).  A
rebooted host, or a PID namespace with `CAP_SYS_ADMIN`, is what a third full run
needs.  That last reallocation is the one change in this work with no
comparison behind it, and it is listed here rather than glossed over.
