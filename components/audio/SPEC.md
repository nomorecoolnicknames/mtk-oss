# SPEC: audio.primary.mt6737t.so and the audio helper libraries

Reference device: MT6737T, arm64 MediaTek 3.18 kernel, 32-bit Android
userspace. This document describes what the closed 32-bit HAL in
`/system/lib/hw/audio.primary.mt6737t.so` is and does, from four kinds of
evidence, marked per claim:

- **[blob addr]** — read out of the ELF, a virtual address in the file;
- **[blob log]** — a line the *stock blob itself printed* while running under
  `tests/` (the recorder captures `__android_log_print`);
- **[kern file:line]** — the phone's 3.18 kernel source;
- **[guess]** — explicitly a guess, with what would settle it.

Everything else in this file waits for one of those. Where a claim has no
evidence it says *unknown*.

The implementation lives in `components/audio/src/`.  Kernel ABI values,
framework property names and platform defaults are in
`platform/mt6735-k3.18/audio*.h`; values that can differ between phones are
read at run time from `/vendor/etc/mtkoss/audio.conf` (every key is in
`CONFIG.md`, installed from `devices/<device>/audio/audio.conf`).  The stock
volume-range table and speech record ids/sizes are generated at build/test
time by `tools/audio-extract.py` from the file the device names in
`BoardConfig.mk` as `MTKOSS_audio_NVRAM_LIB` (the phone's own
`libcustom_nvram.so`).

---

## 1. What the blob is

A MediaTek MT6735-generation audio HAL built from
`vendor/mediatek/proprietary/hardware/audio/mt6735/...` (source paths are in
its rodata; see `strings` around file offset 0xeab80).

It exports a legacy AOSP audio module and wraps it:

| item | value | evidence |
|---|---|---|
| module symbol | `HMI`, 128 bytes at 0x116008 | **[blob addr]** `.data` symbol |
| `hw_module_t.tag` | `0x48574d54` = `HARDWARE_MODULE_TAG` ('H','W','M','T') | **[blob addr]** word at 0x116008 |
| `id` / `name` / `author` | `"audio"` / `"MTK Audio HW HAL"` / `"MTK"` | **[blob addr]** pointers at +8/+12/+16 |
| `module_api_version`, `hal_api_version` | 1, 1 (`0x00010001` packed) | **[blob addr]** word at +4 |
| `methods->open` | 0x71bd8 = `legacy_adev_open` from AOSP `audio_hw_hal.cpp` | **[blob addr]** `strcmp(name,"audio_hw_if")`, `calloc(1,0xf8)` |

`audio_hw_hal.cpp` is AOSP's bridge from the pre-N `AudioHardwareInterface`
class to the `audio_hw_device` C API. The blob therefore contains
`android_audio_legacy::AudioHardwareInterface` (implemented by
`android::AudioALSAHardware`, vtable symbol `_ZTVN7android17AudioALSAHardwareE`
at 0x112df8) and a shim that stores the interface pointer at `dev+0xf4` and
tails every HAL member into its vtable (**[blob addr]** thunks at 0x719a4…
0x71bc8 do `ldr r0,[r0,#0xf4]; ldr r3,[r0]; ldr rN,[r3,#slot]; bx rN`).

### 1.1 The interface, as measured

Running the blob through this ROM's `audio.h` (**[blob log]**, scenario
`device`; the test driver in `tests/halcheck.c` replays it):

With the device-tree patch to `hardware/libhardware/include/hardware/audio.h`
(`patches/lineage-18.1/hardware/libhardware/0001-audio-keep-get_microphones-at-the-end-of-audio_hw_de.patch`),
which moves `get_microphones` to the end of `audio_hw_device`, the IOCTL probes
(`tests/`, scenario `device` and `api`) give:

```
device version=0x300            (AUDIO_DEVICE_API_VERSION_3_0)
get_supported_devices -> 0xca103cff
init_check            -> 0
dump                  -> returns 0 (implemented)
set_master_mute       -> NULL
get_master_mute       -> NULL
```

`audio_hw_device` offsets on 32-bit Android with that patch
(`$T/hardware/libhardware/include/hardware/audio.h`; `hw_device_t` is 0x40
bytes, `common.close` at 0x3c):

| offset | member | blob fills |
|---|---|---|
| 0x00 | `common.tag` = `HWDT` | yes |
| 0x04 | `common.version` = 0x300 | yes |
| 0x08 | `common.module` | yes |
| 0x3c | `common.close` | yes (wrapper 0x7217c) |
| 0x40 | `get_supported_devices` | yes, returns constant 0xca103cff |
| 0x44 | `init_check` | yes, returns 0 |
| 0x48 | `set_voice_volume` | yes |
| 0x4c | `set_master_volume` | yes |
| 0x50 | `get_master_volume` | yes |
| 0x54 | `set_mode` | yes |
| 0x58 | `set_mic_mute` | yes |
| 0x5c | `get_mic_mute` | yes |
| 0x60 | `set_parameters` | yes |
| 0x64 | `get_parameters` | yes |
| 0x68 | `get_input_buffer_size` | yes (always returns 1024) |
| 0x6c | `open_output_stream` | yes |
| 0x70 | `close_output_stream` | yes |
| 0x74 | `open_input_stream` | yes |
| 0x78 | `close_input_stream` | yes |
| 0x7c | `dump` | yes: wrapper 0x72330, returns 0 |
| 0x80 | `set_master_mute` | **NULL** |
| 0x84 | `get_master_mute` | **NULL** |
| 0x88 | `create_audio_patch` | yes (wrapper 0x71b90) |
| 0x8c | `release_audio_patch` | yes (0x71ba8) |
| 0x90 | `get_audio_port` | yes (returns -ENOSYS) |
| 0x94 | `set_audio_port_config` | yes (returns -ENOSYS) |
| 0x98…0xf0 | MediaTek's own added members (24 slots) | yes |
| 0xf4 | MediaTek's own: the `AudioHardwareInterface*` | yes |
| 0xa0 (patched header) | `get_microphones` | sits on the first MTK extra in the old layout; A11 calls it, returns 0 |

The device-tree patch is needed because Android 9 inserted `get_microphones`
between `close_input_stream` and `dump`, shifting every later member by four
bytes; the blob's old layout then calls `dump` as `get_microphones`, `create_audio_patch`
as `get_master_mute` and so on. With the patch the old layout is a prefix of
A11's. `set_master_mute` and `get_master_mute` are NULL in the blob's own
(Android 6) layout; the HIDL patch `hardware/interfaces 0002` still reports
master mute as not supported and is harmless. The tests compile against the
same patched header (`tests/build.sh`).

`0xca103cff` decoded as an `audio_devices_t` mask: `AUDIO_DEVICE_BIT_DEFAULT`
(0x40000000) plus bits for in/out devices at 0-7, 10-13, 20, 25, 27. Which
device each bit is, is *not* worth establishing: A11 ignores
`get_supported_devices` for API >= 2.0 (**[kern]**
`$T/hardware/libhardware/include/hardware/audio.h:683` says so). The
replacement returns the same constant so that the two are indistinguishable.

### 1.2 Class structure (for orientation)

`android::` classes exported with symbols, i.e. readable names:
`AudioALSAHardware`, `AudioALSAStreamManager`, `AudioALSAStreamOut`,
`AudioALSAStreamIn`, `AudioALSAHardwareResourceManager`,
`AudioALSAVolumeController`, `AudioALSAPlaybackHandler{Normal,Fast,DeepBuffer,
Offload,HDMI,BTSCO,BTCVSD,FMTransmitter,Voice}`,
`AudioALSACaptureHandler{...}`, `AudioALSACaptureDataProvider{...}`,
`AudioALSACodecDeviceOut{SpeakerPMIC,EarphonePMIC,ReceiverPMIC,
SpeakerEarphonePMIC,ReceiverSpeakerSwitch,ExtSpeakerAmp}`,
`AudioALSADeviceParser`, `AudioALSADeviceConfigManager`,
`AudioALSAFMController`, `WCNChipController`, `AudioBTCVSDControl`,
`AudioALSAVoiceWakeUpController`, `SpeechDriver{LAD,CCCI,EVDO}`,
`SpeechMessenger{ECCCI,EVDO}`, `SpeechEnhancementController`,
`AudioALSAVolumeController`, `AudioFtm`/`AudioFtmBase` (factory test),
`AudioMTKFilter*`, `BGSPlayer`, `Record2Way`, `Play2Way`.

---

## 2. Device nodes, files, properties

### 2.1 Character devices

| node | used for | evidence |
|---|---|---|
| `/dev/ccci_aud` | the modem's speech port — the node the *kernel* creates | **[kern]** `drivers/misc/mediatek/eccci/port_cfg.c:19`; **[blob addr]** the string is in the blob, but the blob prefers it only when `/sys/kernel/ccci/version` reads 3 or 5 (see below) |
| `/dev/ccci2_aud` | second modem (`AUDIO_MODE_IN_CALL_2`) | **[blob addr]** `SpeechMessengerECCCI::Initial()` picks it for `mModemIndex==1` |
| `/dev/ttySDIO0` | EVDO/external modem name | **[blob addr]** `SpeechMessengerEVDO::GetEvdoDeviceName()`; **[blob log]** `dev_node=/dev/ttySDIO0` |
| `/dev/ccci_pcm_rx`, `/dev/ccci_pcm_tx` | the names `SpeechMessengerECCCI::Initial()` falls back to | **[blob addr]** it is used only when `/sys/kernel/ccci/version` is neither 3 nor 5. **[kern]** the node is not created by this kernel (`eccci/port_cfg.c:19` creates `ccci_aud`), so that path cannot work. The attribute is present on this kernel and prints 3, so the phone takes the `/dev/ccci_aud` path; the tests serve the same attribute and check that neither side opens the fallback |
| `/dev/vow` | voice wake-up | **[blob log]** `DEV open /dev/vow`; **[kern]** no such driver in this kernel → open fails |
| `/dev/fm` | FM chip control: the only thing the blob does with it at an FM stream open is one `FM_IOCTL_GET_AUDIO_INFO` (`_IOWR('\xf5', 48, fm_audio_info_t*)` = `0xc004f530`, **[kern]** `fmradio/inc/fm_ioctl.h:79`), then it closes it — measured, scenario `play_fm` | **[blob log]** `DEV open /dev/fm`, `ioctl 0xc004f530`; **[blob addr]** string |
| `/dev/accdet` | headset detection | **[blob addr]** string |
| `/dev/eemcs_*`, `/dev/emd_*`, `/dev/ttyC*`, `/dev/ccci_ioctl*` | other MTK modems, strings only in this blob | **[blob addr]** `strings` |

### 2.2 Files

| path | use | evidence |
|---|---|---|
| `/system/etc/audio_device.xml` | every analog switch sequence, keyed by name/value; the path can be overridden with the `audio_device_xml` config key | **[blob addr]** string 0xe…; **[blob log]** `AudioALSADeviceConfigManager` parses it at open |
| `/proc/asound/pcm` | PCM device numbers, looked up by stream name | **[blob log]** `GetAllPcmAttribute()`, `AddPcmString`, `GetPcmIndexByString() stringpair = I2S0DL1_PLayback` |
| `/sys/class/switch/h2w/state` | headset jack | **[blob addr]** string |
| `/proc/fm` | FM chip state | **[blob addr]** string |
| `/sys/kernel/ccci/version` | pick the CCCI port version | **[blob addr]** `SpeechMessengerECCCI::Initial()` reads 2 bytes and switches on them |
| `/data/nvram/**` (via `libnvram.so`) | audio parameter records: `Audio_CompFlt`, `Audio_Sph`, `Audio_Wb_Sph`, `Audio_Volume_Ver1`, … | **[blob log]** `NVRAM: Open /data/nvram/media/Audio_CompFlt,LID:51` |

### 2.3 Properties read

`persist.af.audio_patch_fm`, `persist.af.feature.{vibspk,dmic,2in1spk}`,
`persist.af.modem.sph_enh_mask` (framework property name in
`platform/mt6735-k3.18/audio_framework.h`, default in the `speech_enh_mask`
config key), `persist.af.voip.sph_enh_mask`,
`persist.af.bt_headset_nrec_on`, `persist.af.hac_on`,
`persist.af.magic_con_call_on`, `persist.af.sph_drc_ver`,
`persist.af.vw_need_on`, `persist.af.vm_recycle_on`,
`af.recovery.{dl_mute_on,ul_mute_on,mic_mute_on}`,
`af.resouce.extdac_support`, `af.modem_{1,2,ext}.status`, `af.rf_info`,
`af.rf_mode`, `service.nvram_init` (**[blob addr]** string table;
`service.nvram_init` also in **[blob log]** `checkNvramReady()`).
None of these is set in the device tree's `system.prop`, so on this device the HAL's
defaults apply.

### 2.4 Threads

| thread | purpose | evidence |
|---|---|---|
| `SpeechMessengerECCCI::ReadingThread` | reads modem messages | **[blob log]** `SpeechMessengerECCCI: ReadMessage ECCCI, ...` |
| `SpeechMessengerEVDO::EVDOReadThread` | second (dead) messenger | **[blob log]** `EVDOReadThread(), ret(...) != NO_ERROR` |
| `AudioBTCVSDControl` TX/RX | BT SCO codec data | **[blob addr]** `AudioBTCVSDControl::AudioExtMDCVSDCreateThread()` |
| `AudioMTKFilterManager` / dump thread | PCM dump to file | **[blob addr]** `android::DumpThread`, `AudioDumpPCMData` |

---

## 3. Start-up order (measured)

At `audio_hw_device_open` (**[blob log]**, scenario `device`):

1. `mixer_open(card 0)` — **[blob log]** `MIXER open card=0`.
2. `ResetDevice()`: `Audio_Amp_R_Switch=Off`, `Audio_Amp_L_Switch=Off`,
   `Voice_Amp_Switch=Off`, `Speaker_Amp_Switch=Off`,
   `Headset_Speaker_Amp_Switch=Off`, `Ext_Speaker_Amp_Switch=Off`,
   `Audio_ADC_1_Switch=Off`, `Audio_ADC_2_Switch=Off` — **[blob addr]**
   0x590cc…0x591e8 in that order.
3. Headphone DC offset read: `Audio HPL Offset`, `Audio HPR Offset` —
   **[blob addr]** `AudioALSACodecDeviceOutEarphonePMIC::DeviceDoDcCalibrate`
   0xac644.
4. `setMicType()`: `Audio_MIC{1..4}_Mode_Select = ACCMODE` through the XML —
   **[blob log]** four `MIXER set`.
5. Speech: open the control channel and start the read thread. **Which node it
   opens comes from `/sys/kernel/ccci/version`**, which this device does have:
   `SpeechMessengerECCCI::Initial()` (0xc8060) reads it and takes `3` and `5` as
   "use `/dev/ccci_aud`". The attribute is created by `ccci_util`, which is
   built into this kernel — `ccci_util_lib_sys.c:149-161` prints the port
   version (`3`), `:618` registers the attribute under `kernel_kobj`,
   `ccci_util_lib_main.c:34` is the `subsys_initcall`, and
   `arch/arm64/configs/ct07_go_defconfig:202` sets `CONFIG_MTK_ECCI_DRIVER=y`.
   The harness serves the attribute, so both the blob and the replacement open
   `/dev/ccci_aud` (**[blob log]**, `tests/run.sh` `check_world()`).
6. Voice wake-up: the blob writes `Audio VOWCFG2/3/4 Data` (values
   8738/34663/14 on the reference phone; configurable as `vowcfg2/3/4`) —
   **[blob log]**. Dead on this ROM: it goes through
   `android::AudioSystem` voice-unlock statics that libaudioclient does not
   export (device tree stubs them, the device tree's shim,
   `shims/ct07_shim.c:19-48`).
7. NVRAM parameters are pushed into the component engine / speech library;
   every read fails without a `/data/nvram`, and the blob falls back to
   `getDefaultVer1VolumeParam` — **[blob log]**.

The replacement does 1-4, then 5 (opens `/dev/ccci_aud` and sends the `0x2f76`
handshake), then 6 (writes `Audio VOWCFG2/3/4 Data` after the speech port is
open — `device` and `tests/run.sh` `check_device_order`), and 7 only for the
three speech parameter records through `libnvram`; it does not use
`libaudiocustparam`.

---

## 4. PCM devices and parameters

The card is `mt-snd-card` (**[kern]** `mt_soc_machine.c:1131`). PCM device
numbers are the indices of `mt_soc_dai_common[]`, in order
(**[kern]** `soc-pcm.c:2508`, `snd_pcm_new(card, new_name, num, ...)`), one
PCM device per link:

| dev | link | stream name (PCM id) | dir | notes |
|---|---|---|---|---|
| 0 | MultiMedia1 | `MultiMedia1_PLayback` | out | DL1 |
| 1 | MultiMedia2 | `MultiMedia1_Capture` | in | UL1 |
| 2 | Voice_MD1 | `Voice_MD1_PLayback` | out+in | call; `.open` forces 16 kHz (`mt_soc_pcm_voice_md1.c:174`) |
| 8 | I2S0DL1OUTPUT | `I2S0DL1_PLayback` | out | **speaker/headset playback uses this** |
| 10 | Voice_MD1_BT | `Voice_MD1_BT_Playback` | out | BT SCO downlink |
| 12 | VOIP_CALL_BT_CAPTURE | `VOIP_Call_BT_Capture` | in | BT SCO uplink; **16-bit frames only** (BT DAI, `mt_soc_pcm_bt_dai.c:69`) |
| 14 | FM_MRG_TX | `FM_MRGTX_Playback` | out | 44100 Hz only (`mt_soc_dai_stub.c:391`); **FM playback uses this**, 32-bit frames |
| 21 | FM_I2S_RX_Playback | `FM_I2S_Playback` | out+in | FM over I2S; 16-bit frames only (`mt_soc_pcm_fm_i2s.c:137`) |
| 22 | FM_I2S_RX_Capture | `FM_I2S_Capture` | in | **FM capture uses this**, 16-bit frames, eight periods |
| 23 | OFFLOAD_GDMA_OUT | `OFFLOAD_GDMA_Playback` | compress | `comprC0D23`, not a PCM node |
| 24 | MultiMedia_DL2 | `MultiMedia2_PLayback` | out | DL2 |

Per-link limits (the numbers the emulated kernel in `tests/` enforces, all read
out of the kernel by `tests/gen_pcm_limits.py`):

| dev | buffer_bytes_max | period_bytes_max | periods_max | rates |
|---|---|---|---|---|
| 0 | 32768 while free, else 36864 (SRAM/DRAM) | 36864 | 4 | 8000..192000 |
| 1 | 32768 while free, else 36864 | 36864 | 36864 | 8000..48000 |
| 2 | 36864 | 36864 | 4096 | 8000, 16000, 32000 |
| 8 | 32768 while free, else 36864 | 49152 | 4 | 8000..192000 |
| 12 | 16384 | 16384 | 4 | 8000..48000 |
| 14 | 32768 while free, else 36864 | 36864 | 36864 | 32000, 44100, 48000 |
| 20 | 36864 | 36864 | 4 | 8000..192000 |
| 22 | 65536 | 65536 | 65536 | 8000..48000 |

The frame formats are the link's `snd_pcm_hardware.formats` mask:
`SND_SOC_ADV_MT_FMTS` (16/24/32-bit) on 0, 1, 8, 14 and 20,
`SND_SOC_STD_MT_FMTS` (16-bit only) on 2, 10, 12, 21 and 22 (**kern**
`mt_soc_pcm_common.h:155-171`; per driver `mt_soc_pcm_fmtx.c:140`,
`mt_soc_pcm_fm_i2s_awb.c:80`, `mt_soc_pcm_bt_dai.c:69`).  A frame format
outside the mask is refused with `-EINVAL`, and `pcm_params_format_test()`
answers the same mask; the HAL asks the link before opening it (`link_query()`
in `src/streams.c`).

The two dynamic entries come from `GetPLaybackSramFullSize()` /
`GetCaptureSramSize()`, clamped to `AFE_INTERNAL_SRAM_SIZE` (**kern**
`mt_soc_afe_control.c:279-290,307-313`, `AudDrv_Afe.h:387`); the phone's first
stream reports `PCM_PARAM_BUFFER_BYTES : max=32768` (**[phone log]**,
`NOTES-playback.md` §2). A period longer than `period_bytes_max` or a buffer
longer than `buffer_bytes_max` is refused with `-EINVAL` (**kern**
`sound/core/pcm_native.c:2099-2101,2163-2165,2173-2175,306-309`).

### 4.1 Playback, measured end to end

`openOutputStream(devices=SPEAKER, 44100, stereo, S16, PRIMARY)` produces
(**[blob log]**, scenario `play_speaker`):

```
AudioALSAPlaybackHandlerNormal: AudioALSAPlaybackHandlerNormal::open() pcmindex = 8
AudioALSAPlaybackHandlerNormal: open(), mConfig: channels = 2, rate = 44100,
                                period_size = 268435455, period_count = 2,
                                format = 1
AudioALSAPlaybackHandlerBase:   initBitConverter(), audio_format: 0x1 => 0x4
AudioALSAPlaybackHandlerNormal: SetLowJitterMode() bEanble = 1 SampleRate = 44100
AudioALSAPlaybackHandlerBase:   +openPcmDriver(), pcm device = 8
```

- pcm format `1` is tinyalsa's `PCM_FORMAT_S32_LE`: the HAL converts 16-bit
  input to 32-bit and the kernel only ever sees 32-bit frames — a 1764-byte
  `write()` reaches `pcm_write` as 3528 bytes (**[blob log]**).
- `period_size` is **derived from the link**, not fixed: the handler asks
  `pcm_params_get_max(PCM_PARAM_BUFFER_BYTES)` and splits that buffer into the
  two periods it opens with (**[blob addr]** `AudioALSAPlaybackHandlerNormal::
  open()` 0x9898c, the division at 0x98bb0-0x98bd8; `NOTES-playback.md` §2).
  On this phone the link answers 32768 bytes, so the request is 2048 frames of
  32-bit stereo — the value the phone logs
  (`PCM_PARAM_BUFFER_BYTES : max=32768`, `mConfig: … period_size = 2048`,
  **[phone log]**). The `period_size = 268435455` this section used to record
  was an artefact of the test world answering `0xFFFFFFFF` for that parameter;
  see `NOTES-playback.md` §5. The replacement computes the same value and keeps
  the stock arithmetic for `get_buffer_size()` (`period_frames × frame bytes`).
- The samples the blob hands the kernel are **not** `sample << 16`: a 16-bit
  sample sits in bits 8..23 of the 32-bit word (a sign-extended 24-bit value),
  and on the speaker device the blob sends the mono average of both channels in
  both slots. Writing a known pattern and reading the bytes back shows: `(0x1234, 0x5678)` → `(0x00123400, 0x00567800)` on the headset,
  `(0x00345600, 0x00345600)` on the speaker. Its `initBitConverter()` call
  says `audio_format: 0x1 => 0x4`, i.e. 16-bit in, and the converter behaves as
  if the output were 24-bit while the PCM device is opened as `S32_LE`.
- `set_volume()` on the stream does **not** change these samples: the payload is
  identical for every volume from 0.0 to 1.0 (measured). Digital volume is
  therefore not applied in the HAL at all.
- The low-jitter path (`Audio_I2S0dl1_hd_Switch`) was *bypassed*
  (`bypass low jitter mode = 1`), so no such write appears.
- `get_buffer_size()` returns 8192 for this configuration = one 1024-frame
  period of 32-bit stereo frames.
- `get_latency()` is `get_buffer_size()*1000/rate` (8192·1000/44100 = 185),
  `8192*1000/44100 = 185`; a 48000 Hz stream reports 170 on both sides.

### 4.2 Capture, measured

`openInputStream(BUILTIN_MIC, 8000, mono, S16, source DEFAULT)` produces
(**[blob log]**, scenario `capture`):

```
AudioALSADeviceParser: GetPcmIndexByString() stringpair = MultiMedia1_Capture
AudioALSACaptureDataProviderNormal: open cardindex = 0  pcmindex = 1
PCM open card=0 device=1 dir=in rate=48000 ch=2 fmt=1 period=960 count=4
AudioALSADeviceConfigManager: ApplyDeviceTurnonSequenceByName() DeviceName = builtin_Mic_SingleMic
PCM read card=0 device=1 bytes=7680
```

and a second stream on `WIRED_HEADSET` adds
`ApplyDeviceTurnonSequenceByName() DeviceName = headset_mic_input`. So:

- capture PCM is card 0 device 1 (`MultiMedia1_Capture`), **always 48000 Hz
  stereo, S32_LE, 960-frame periods, 4 periods**, regardless of what the client
  asked for; the blob resamples and downmixes in software (its bit converter and
  `libblisrc`), and one `pcm_read` is exactly one period (960 × 8 = 7680 bytes);
- the mic is opened by the *capture data provider*, not by the resource
  manager: `OpenBuiltInMicPath()` is an 8-byte stub returning 0
  (**[blob addr]** 0x58e78), and the analog switches come from the XML
  sequences `builtin_Mic_SingleMic` / `headset_mic_input`.

The replacement opens the link with exactly those parameters (48 kHz, two
channels, `PCM_FORMAT_S32_LE`, 960-frame periods, four periods) and converts
for the client itself. The kernel writes 24-bit samples into the 32-bit words
(`AFE_WLEN_32_BIT_ALIGN_8BIT_0_24BIT_DATA`, `mt_soc_pcm_capture.c:156-158`), and
the blob shifts them right by 8 (**[blob addr]** 0xa291c). With one microphone
only the left channel carries anything (seen on the phone), and the blob gives
it to every client channel. Its record processing removes the ADC's DC offset
and applies the digital part of the microphone gain (§6) plus 6 dB, measured
with a -50 dB tone: -30 dB comes out with a digital part of 14 dB and -28 dB
with 16 dB. The replacement does these four steps (`mic_to_s16()`), scenario
`capture_level` compares the levels. The start is ours: the ADC's offset jumps
when it is switched on and settles for 300 ms (seen on the phone), so the first
100 ms are silence; the blob discards 25 ms in its record processing. Also, the blob's noise reduction and equaliser
are not reproduced. FM and Bluetooth links carry 16-bit samples as they are.
The rate is converted with `src/resample.c` when the client's is not 48 kHz.  Its
`get_buffer_size()` stays in the client's terms — one 20 ms period of the
client's rate and channel count, which is 320 bytes for the phone's 8 kHz mono
stream and 3840 for 48 kHz stereo (`AudioALSAStreamIn: set() done, sampleRate =
48000, num_channels = 2, buffer_size=3840`, **[phone log]**).

Round 1 asked the kernel for the client's rate and channel count instead.  The
link does accept those (nine "normal" rates 8000-48000 Hz, 1-2 channels,
**kern** `mt_soc_pcm_capture.c:351-355`), but `ConfigAdcI2S()` programs the ADC
I2S rate from `runtime->rate` (`mt_soc_pcm_capture.c:119-135`) and the stock HAL
never asks it to run at 8 kHz.  `NOTES-playback.md` section 10.2 has the
evidence for both.

### 4.3 Rate conversion

`src/resample.c` is a linear interpolator over stereo 16-bit frames with its
phase carried across calls.  It runs wherever the client's rate is not the
link's: FM playback (a 44100 Hz link), capture (a 48 kHz link) and the voice
link.  The stock HAL uses libblisrc, a polyphase converter; the two produce
different sample values and, occasionally, frame counts that differ by one
frame (the FM write lengths in the tests).  Nothing that decides what the
kernel is asked for depends on the converter, and those parts are compared
exactly.

---

## 5. Mixer controls and the sequence per route

The sequences are data, in `/system/etc/audio_device.xml` (shipped by the
device tree, `proprietary-files.txt:4`; the path and every sequence name are
configurable, with the standard MTK names as platform defaults, see
`CONFIG.md`). The blob parses it into `AudioALSADeviceConfigManager` and
applies a named sequence when a device is turned on or off; the *names* it
applies per device are in its code:

| device | sequences applied | evidence |
|---|---|---|
| speaker | `headphone_output` → `ext_speaker_output` | **[blob addr]** `OpenSpeakerPath()` 0x5…; **[blob log]** `startOutputDevice() new_devices = 0x2` then `ApplyDeviceTurnonSequenceByName() DeviceName = headphone_output`, `… = ext_speaker_output` |
| headphone / wired headset | `headphone_output` | **[blob addr]** `OpenHeadphonePath()` |
| earpiece | `receiver_output` (`Voice_Amp_Switch=On`); the 2-in-1 variant uses `two_in_one_speaker_output` | **[blob addr]** `OpenReceiverPath()` |
| headphone+speaker | `headphone_output` + `ext_speaker_output` | **[blob addr]** `OpenHeadphoneSpeakerPath()` |
| built-in mic | nothing in the resource manager: `OpenBuiltInMicPath()` is a stub returning 0 (size 8 at 0x58e78), the mic is opened by the capture data provider | **[blob addr]** |

Sequences actually written at speaker playback (**[blob log]**), all from the
XML verbatim:

```
Audio_Amp_R_Switch=On, Audio_Amp_L_Switch=On          (headphone_output.turnon)
Ext_Speaker_Amp_Switch=On                            (ext_speaker_output.turnon)
```
and on standby, in reverse, plus `Audio_Speaker_class_Switch` left at its
`CLASSAB` default.

Control types, from the kernel (**[kern]** `mt_soc_codec_63xx.c`):

| control | type | values |
|---|---|---|
| `Audio_Amp_L_Switch`, `Audio_Amp_R_Switch`, `Voice_Amp_Switch`, `Speaker_Amp_Switch`, `Headset_Speaker_Amp_Switch`, `Ext_Speaker_Amp_Switch`, `Receiver_Speaker_Switch`, `AUD_CLK_BUF_Switch`, `Audio_ADC_{1..4}_Switch`, `Audio_Sidetone_Switch` | enum | `Off`, `On` |
| `Audio_Speaker_class_Switch` | enum | `CALSSD`, `CLASSAB`, `RECEIVER` (note the kernel's typos: `CALSSD`) |
| `Audio_MicSource1_Setting` | enum | `ADC1`…`ADC4` |
| `Audio_Preamp1_Switch`, `Audio_Preamp2_Switch` | enum | `OPEN`, `IN_ADC1`, `IN_ADC2`, `IN_ADC3` |
| `Audio_PGA{1..4}_Setting` | enum | `0Db`,`6Db`,`12Db`,`18Db`,`24Db`,`30Db` |
| `Headset_PGAL_GAIN`, `Headset_PGAR_GAIN`, `Handset_PGA_GAIN`, `Lineout_PGAL_GAIN`, `Lineout_PGAR_GAIN` | enum, 20 steps | `8Db`…`-10Db`,`-40Db` |
| `Audio_Speaker_PGA_gain` | enum, 17 steps | `MUTE`,`0Db`,`4Db`…`17Db` |
| `Audio_MIC{1..4}_Mode_Select` | enum | `ACCMODE`,`DCCMODE`,`DMIC`,`DCCECMDIFFMODE`,`DCCECMSINGLEMODE` |
| `Audio IRQ1 CNT`, `Audio HP Impedance`, `Audio HP ImpeDance Setting`, `Audio HPL Offset`, `Audio HPR Offset`, `Audio AUXADC Data` | int | ranges in the generated `mixer_table.h` |

Two things the XML does not contain are written by the HAL's own code:

- **Input start and stop.** Starting an input device writes the ADC gains
  (`Audio_PGA1..4_Setting`, from the NVRAM microphone table, §6), then the microphone
  mode of MIC1 *and* MIC2 (`setMIC1Mode(), isphonemic 0, micmode 2` →
  `DCCMODE` for the phone's own microphone; `isphonemic 1, micmode 6` →
  `DCCECMSINGLEMODE` for the headset's; the source does not matter,
  `startInputDevice()`), and only then the XML sequence
  (**[blob log]**, scenario `capture`, in that order). Stopping it writes the
  MIC1 mode again — MIC2 not — and then the turnoff sequence. The stop happens
  on `standby`; the stock HAL's input device count stays up when a stream is
  closed without standby.
- **Low-jitter ("HD audio") mode.** At 48000 Hz the blob's
  `SetLowJitterMode()` logs `bypass low jitter mode = 0` and writes
  `Audio_I2S0dl1_hd_Switch = On` before `pcm_open`, `Off` after `pcm_close`
  (**[blob log]**, `play_headset`); at 44100 Hz it logs `= 1` and writes
  nothing (`play_speaker`). The switch selects the high-quality I2S0 DL1 output
  path in `mt_soc_pcm_dl1.c`.

Two traps the replacement has to respect:

- `Audio HP Impedance` (codec, 0..512) and `Audio HP ImpeDance Setting`
  (platform, 0..65536) are different controls with almost the same name
  (**[kern]** `mt_soc_codec_63xx.c:2742` vs the platform controls). The blob
  asks for `Audio HP ImpeDance Setting` (**[blob addr]**
  `AudioALSAVolumeController::GetHeadPhoneImpedance` 0x6b224).
- `CONFIG_MTK_SPEAKER` is off in the kernel defconfig, so the five
  `Audio_Speaker_*` controls of `mt_soc_codec_speaker_63xx.c` are never
  registered (**[kern]** `arch/arm/configs/ct07_defconfig:363`). A control
  name that is absent must not be fatal — the replacement logs it and
  continues.

---

## 6. Volume and gain

Two layers, and only the second one touches hardware:

1. **Digital**, per stream, inside the HAL: `AudioALSAVolumeController::
   {linearToLog,logToLinear,setStreamVolume,setMasterVolume}`. The music
   volume AudioFlinger sends via `set_master_volume` lands here.
2. **Analog**, per device, as enum strings on the PGA controls above. The
   tables the blob uses are consecutive in `.data.rel.ro.local` at 0x111538
   (**[blob addr]**): four 20-step `8Db…-40Db` tables (headset L/R, handset,
   line-out), the 6-step ADC table `0Db…30Db`, and the 17-step speaker table
   `MUTE,0Db,4Db…17Db`.

The mapping from the volume to those indices was measured over 101 steps on
four routes (**[blob log]**, scenarios `master_speaker`, `master_headset`,
`master_earpiece`, `master_sweep`), together with the blob's own log line for
the per-slot ranges it loads from NVRAM:

```
AudioALSAVolumeController: SetVolumeRange mode=0, MaxVolume=8,  MinVolume=-4 VolumeRange = 8
AudioALSAVolumeController: SetVolumeRange mode=1, MaxVolume=8,  MinVolume=-4 VolumeRange = 5
AudioALSAVolumeController: SetVolumeRange mode=3, MaxVolume=15, MinVolume=6  VolumeRange = 10
AudioALSAVolumeController: SetVolumeRange mode=6, MaxVolume=8,  MinVolume=-4 VolumeRange = 7
AudioALSAVolumeController: SetVolumeRange mode=7, MaxVolume=15, MinVolume=6  VolumeRange = 12
```

That is `{8, 5, 5, 10, 8, 7, 7, 12, 8, 5, 5, 15, 8, 5, 5, 15}` for slots 0..15.
`setMasterVolume()` maps `EARPIECE→0, WIRED_HEADSET→1, WIRED_HEADPHONE→2,
SPEAKER→3`, and "no single device bit" (no stream open) to slots 6 and 7. The
value written is `range + (64 - range)·(256 - logToLinear(v))/256`, truncated.

Note on this board: `CONFIG_MTK_SPEAKER` is off (`ct07_go_defconfig:359`,
`mt_soc_codec_63xx.c:4612`), so the five `Audio_Speaker_*` controls are not
registered by the kernel and do not exist on the phone's card. The speaker-PGA
table below is the blob's compiled-in table and what a board with
`CONFIG_MTK_SPEAKER` would see; here the control lookup returns NULL and no
write happens (both sides compare identical in `master_speaker`).

`SetSpeakerGain(int index)` (**[blob addr]** 0x69ed8) is the clearest case:

```
cmp index, #0            ; clamp
cmp index, #0xf
rsble r6, index, #0x10   ; r6 = 16 - index     (index 0..15)
movgt r6, #1             ; index > 15 -> table[1]
movgt index, #0xf
ldr   r1, [table, r6, lsl #2]
mixer_ctl_set_enum_by_string(ctl, r1)   ; ctl = "Audio_Speaker_PGA_gain"
```

with `table = {MUTE,0Db,4Db,5Db,6Db,7Db,8Db,9Db,10Db,11Db,12Db,13Db,14Db,15Db,
16Db,17Db}`. So the loudest value this path can select is `17Db`, reached for
`index = 1` and `index = 2`; `index >= 15` gives `0Db`. **This is the ceiling
the replacement must not exceed**, and `src/volume.c` reproduces exactly this
table and clamp.

Voice volume goes through a longer chain (**[blob addr]**
`setVoiceVolume(float,audio_mode_t,unsigned)` 0x6c9c8 →
`setVoiceVolume(int,unsigned)` 0x6caa8): `index = (256 - logToLinear(v)) / 4`,
then `gain = (160 - index) / 4`, then `ApplyVoiceGain(gain, mode, device)`.
The analog result of `ApplyVoiceGain` was measured over the same 101 steps,
with a call stream open so the device bit is the one the call uses: on
the earpiece the handset PGA follows `2·((256 - logToLinear(v))/4)` saturating
at 18; on the speaker the headset pair follows the same curve saturating at 5;
on a wired headset the blob writes 6 for the whole sweep, independent of the
volume. What the analog gain does not cover goes to the modem's downlink gain:
with `dB = min(2·((256 - logToLinear(v))/4), 40)`, message `0x2f00` carries
`-4·(dB - analog part)`, so 0…-88 on the earpiece, 0…-140 on the speaker and
0…-160 on the headset. `0x2f05` is 0 in the tables without DRC, and `0x2f01`
carries the digital part of the call microphone gain (below). The blob sends
each of them only when the value changes and forgets them at speech off.

**Microphone gain.** `audio_ver1_custom_default` in `libcustom_nvram.so` holds,
from offset 0x78, one 15-byte row per output mode (0 earpiece, 1 headset,
2 speaker); the column is the use: 2 camcorder, 3 call, 4 other recording,
5 voice recognition, 6 VoIP. A raw value is worth `(raw - 56)/4` dB, and
`ApplyMicGain()` splits it with a table of 46 pairs: the ADC PGA takes 0…24 dB
in steps of 6 so that 4…16 dB stay for the digital side. In a call and in VoIP
the row follows the device of the open output stream (the headset row without
one); otherwise it follows the input device. The digital part in 0.25 dB units
is the parameter of `0x2f01`. `tools/audio-extract.py` generates the table.

The analog gain at playback start is not a fixed `-2Db`: it is the master volume
mapping applied at open, so a 44100 Hz speaker stream opens at `-2Db` on
line-out and headset (volume 1.0, slot 3, range 10) while a headset stream opens
at `3Db` (slot 1, range 5) and an earpiece at `0Db` (slot 0, range 8).

NVRAM: the volume tables come from record `Audio_Volume_Ver1`
(`_AUDIO_VER1_CUSTOM_VOLUME_STRUCT`) fetched by
`libaudiocustparam.so:GetVolumeVer1ParamFromNV`, with
`GetDefaultVolumeParameters()` as the fallback (**[blob addr]** 0x6…). The
kernel reads no NVRAM for audio at all (**[kern]** no `nvram` symbol in
`sound/soc/mediatek`).

---

## 7. The speech path (voice call)

The load-bearing facts, all **[blob addr]** unless marked:

- Control channel: opened `O_RDWR` once (`SpeechMessengerECCCI::Initial()`
  0xc8060) — `/dev/ccci_aud` when `/sys/kernel/ccci/version` is 3 or 5,
  `/dev/ccci_pcm_rx` otherwise. On this device the attribute is present and
  prints 3, so the phone opens `/dev/ccci_aud` (§2.1). The port is
  exclusive-open in the kernel (**[kern]** `eccci/port_cfg.c:19`, channel
  `CCCI_PCM_TX = 5`, `PORT_F_USER_HEADER`).
- One ioctl: `CCCI_IOC_GET_MD_STATE = 0x80044301` (`_IOR('C',1,uint)`,
  **[kern]** `mt_ccci_common.h:328`), polled until `MD_STATE_READY == 2`
  (handler `port_char.c:537`). **No mmap and no shared-memory ioctl:**
  `CCCI_IOC_PCM_BASE_ADDR/LEN` are documented no-ops (`port_char.c:562`).
- Framing: fixed 3456-byte (`CCCI_MTU`) writes/reads, a 16-byte
  `struct ccci_header` (**[kern]** `mt_ccci_common.h:75`) then payload.
  Control messages: `data[0] = 0xffffffff`, message id `u16` at +0x06, param
  `u16` at +0x04; on the wire `data[1] = (msgid << 16) | param`. Payload
  messages: `data[0]` = offset, id `u16` at +0x0e, length `u16` at +0x04,
  `data[3] = (msgid << 16) | param`, `data[1] = len`.
- Message ids the AP sends: `0x2f20` speech on, `0x2f21` speech off,
  `0x2f22` set speech mode (param = speech mode 0/1/2/3/8), `0x2f23`/`0x2f24`
  speech enhancement and its mask, `0x2f25` acoustic loopback, `0x2f29`
  speech router on/off, `0x2f30`/`0x2f31` PCM 2-way on/off,
  `0x2f34`/`0x2f36` dual-mic PCM 2-way, `0x2f38`/`0x2f39` record on/off,
  `0x2f3a`/`0x2f3b` voice memo,
  `0x2f3c`/`0x2f3d` `RecordOn(record_type_t)`/`RecordOff(record_type_t)`, sent when
  a capture stream opens and stands by in a call, `0x2f40`/`0x2f41` TTY/CTM on/off,
  `0x2f43`/`0x2f44` background sound on/off, `0x2f06` side-tone filter,
  `0x2f10` modem-side sampling rate. Payload ids: `0x2f71` NB params,
  `0x2f73` WB params, `0x2f77` HAC, `0x2f80` vib-spk, `0x2f81` NXP smart-PA.
- **The audio mode is never sent to the modem.** The modem learns only the
  speech mode (from the output device). MTK's mode numbers, proved by
  `SetActiveModemIndexByAudioMode` 0x77c40: 2 = `MODE_IN_CALL` → modem 1,
  4 = `MODE_IN_CALL_2` → modem 2, 5 → modem 3.
- The call audio itself is plain ALSA: `pcm_open(0, 2, …)` twice
  (**[blob log]/[blob addr]** 0x70250/0x70268) = `pcmC0D2p`/`pcmC0D2c`
  (`Voice_MD1`), 2 channels, 16 kHz, period 1024×2, S16, plus the mixer
  `Speech_MD_USAGE=On` (**[blob addr]** 0x6ff70/0x6fa10,
  **[kern]** `mt_soc_pcm_voice_md1.c:143`). The kernel programs the modem PCM
  interface itself (`SetModemPcmConfig(MODEM_1, Voice1Pcm)`,
  `mt_soc_pcm_voice_md1.c:291`), so userspace never needs to pump modem PCM
  through `/dev/ccci_pcm_*`.

The replacement implements the control channel (open, md-state poll, speech on
/ off / set speech mode, mic mute, the background-sound and record messages, the
enhancement mask) and the `Speech_MD_USAGE` + `Voice_MD1` PCM pair, downlink and
uplink. The three payload messages are sent too: the records are read through
`libnvram` (`NVM_GetFileDesc`, LIDs 49/58/70 from `libcustom_nvram.so`'s own
table) and framed the way `SpeechDriverLAD::SendMessage` (0xbdde4) frames them —
`0xa2a2`, type 7/7/17, length 1444/2416/604 (the HAC length is the
`speech_hac_send_len` config key), then the record. Their hashes match the
blob's byte for byte. The enhancement mask comes from
`persist.af.modem.sph_enh_mask` (framework property name in
`platform/mt6735-k3.18/audio_framework.h`; default `0xffbf 0xffffff9e` in the
`speech_enh_mask` config key), which is where the blob's log says it comes
from; the gain messages are described in §6. Acknowledgement: the modem acks the ids the
blob's own table covers and the blob serialises on it; the payload it bounds
that wait with is its `A2MBufLock` (3000 ms, **[blob log]** "Cannot get Lock!!
Timeout : 3000 msec"), which is why a dead modem costs it seconds per message.
The replacement bounds the same wait with `CCCI_ACK_TIMEOUT_MS` = 100 ms — our
number, not a measurement; `tests/run.sh` checks the four modem behaviours.

---

**Android 11 routing and calls.** A11 `Threads.cpp:4247-4255,
4308-4311, 8581-8588` uses the device-level patch API because this HAL reports
version 3.0 (`supportsAudioPatches()`). The stock blob's `create_audio_patch`
(0x71b90 → 0x90e34) reads `audio_port_config.ext` at offset 0xac (old layout),
but A11 added `union audio_io_flags flags` before `ext` (`system/media/audio/
include/system/audio.h:499-516`), moving `ext.device.type` to 0xb4: on A11 the
blob reads device.type as 0 and rejects every patch with -EINVAL. The
replacement implements the A11 layout and routes open streams by I/O handle
(`tests/run.sh` `a11_patch`); this is a real ABI gap of the stock blob and a
reason a replacement is needed for A11, not something a differential test can
copy from the blob. The speech port is opened once at device open and stays
open across calls; each call sends the parameter blocks again (`two_calls`).
The gain messages of an in-call volume step are in §6. A stream that opens during
a call is announced with `0x2f43`/`0x2f45` and taken back with `0x2f44`; what a
music stream writes during a call is dropped here, so it is not announced
(`call_over_music`). The period sentinel `0x0FFFFFFF` and its
harness clamp to 1024 are a model, not a kernel answer (see §10).

## 8. The helper libraries: what is actually needed



| library | imported by the HAL | verdict |
|---|---|---|
| `libaudiocustparam.so` | 29 NVRAM parameter getters/setters | **not needed** by the replacement: they only read `/data/nvram` records we cannot reproduce. The blob needs it; we do not |
| `libaudiocompensationfilter.so` | 2 (`Get/SetAudioCompFltCustParam*`) | not needed; only used through the component engine |
| `libaudiocomponentengine.so` | 8 (`MtkAudioSrc`, `MtkAudioLoud`, bit converter) | not needed: it is the loudness/notch/resampler DSP; A11 does that in `audioflinger` + `libaudioprocessing` |
| `libspeech_enh_lib.so` | 6 (`ENH_API_*`) | **not needed** for a working call; it is the AEC/NR/AGC block and it needs NVRAM parameters (`MIC_DG`, `RCV_DG`, `enhance_pars[]`) that we cannot supply. Without it the modem side still runs; the downlink is narrower. Documented as a loss |
| `libblisrc.so` | exactly one symbol: `drvb_f0` (a 6-byte DRVB veneer), called once at 0xd6b58 | not needed. `libblisrc32.so` is not in the NEEDED list at all |
| `libbessound_hd_mtk.so`, `libbessurround_mtk.so` | 0 symbols from the HAL | not needed. `libbessurround_mtk.so` has **no consumer anywhere** in the image |
| `libcvsd_mtk.so`, `libmsbc_mtk.so` | 11 and 7 `CVSD_*`/`MSBC_*` codec entry points | needed only for BT SCO **with software codecs over the modem PCM path**, which we do not implement (see §9) |
| `libnvram.so` | **0 symbols** in the blob (dead NEEDED entry there) | the *replacement* uses it, through `dlopen`, only for the speech parameter records (`NVM_GetFileDesc`/`NVM_CloseFileDesc`); without it the blocks are not sent and that is logged |
| `libc2kutils.so` | 0 symbols | dead NEEDED entry in the blob; not used by the replacement |
| `libcustom_nvram.so` | 4 data objects (`*_default`) | not linked; its LID table is where the three record ids above come from (**[disassembly]**) |
| `libtinyxml.so` | 8 (`TiXmlDocument`) | **not needed**: the replacement parses `audio_device.xml` itself (`src/routes.c`) |
| `libaed.so` | `aee_system_exception` | not needed |
| `libtinyalsa.so` | 23 | **needed** |
| `libtinycompress.so` | 12 | not needed (no offload in the replacement) |
| `libaudioutils.so` | `create/release_echo_reference` | not needed |
| `libsrsprocessing`, `libmtklimiter`, `libmtkshifter`, `libaudioresampler` | 0 direct | not needed (transitive) |

---

## 9. What the replacement does *not* implement

- **Offload / compress** playback (`comprC0D23`, `libtinycompress`): A11's
  offload path needs `audio_offload_info` and a working compress node; the
  gain is that the phone has no supported compressed format worth the risk.
  A11 falls back to `deep_buffer`/`primary`.
- **BT SCO audio transport.** The blob does not use a Bluetooth socket at all
  (**[blob addr]** no `socket`/`connect`/`send` imports): it runs the SCO
  codecs (`libcvsd_mtk`, `libmsbc_mtk`) over the modem PCM path
  (`Voice_MD1_BT` = device 10, `VOIP_Call_BT_*` = 11/12) through
  `AudioBTCVSDControl`. Reimplementing that means reimplementing the modem's
  PCM-to-BT bridge, whose message ids are in the same `0x2f…` space but whose
  payloads are *unknown*. The replacement routes the mixer for a BT device and
  returns the stream, but audio will not reach the headset; with A11 the SCO
  link is handled by `android.hardware.bluetooth.audio` anyway, which this
  tree builds (`audio.a2dp.default.so` is present, but no `bluetooth.audio`
  HAL is shipped for this phone — `unknown` whether the stacked BT HAL provides it).
- **FM.** `/dev/fm` is the WCN chip's control node whose ioctl set is defined
  by the FM driver; the blob's `AudioALSAFMController`/`WCNChipController`
  drive it. The replacement does the *audio routing* (FM capture and playback
  PCM devices 21/14, 44100 Hz) and leaves the chip control to the FM app/HAL,
  as on A11 (`fm.default.so` is not in this system tree either —
  `unknown` whether FM can work at all on A11 without an FM HAL).
- **Voice wake-up (VOW)**: the platform does not export the AudioSystem
  voice-unlock API (see §2.4), the device tree stubs it, and `/dev/vow` does
  not exist in this kernel. Dead code on this device.
- **Factory test (`AudioFtm`)**: reachable only through MTK engineering mode,
  which this ROM has no app for.
- **Speech enhancement / two-way recording / BGSPlayer**: need NVRAM records
  and the speech library.

---

## 10. Still unknown, and what would settle it

| question | how to settle it |
|---|---|
| ~~`get_latency()` = 185 for a 23 ms period~~ — settled: the blob divides the byte count `get_buffer_size()` returns by the frame rate, `8192·1000/44100 = 185`; the replacement does the same | n/a (a 48000 Hz stream gives 170 on both sides) |
| ~~what the phone's `libtinyalsa.so` does with `period_size = 0x0FFFFFFF`~~ — settled: nothing asks it. The stock handler computes the period from the link's `buffer_bytes_max` and the phone logs `period_size = 2048`; `0x0FFFFFFF` was the test world's unmodelled `PCM_PARAM_BUFFER_BYTES` divided by 16 (`NOTES-playback.md` §5) | n/a |
| what `ChooseTargetSampleRate()` does with a client rate the link cannot take (it maps 192000/96000 when `DeviceSupportHifi()` agrees and 44100 above 48000 otherwise, **[blob addr]** 0x988bc-0x98930; the replacement passes the client rate and lets the kernel refuse it) | a phone log of a 96 kHz stream, or `dumpsys media.audio_flinger` with a 96 kHz client |
| ~~the contents of the speech parameter blocks `0x2f71` (NB), `0x2f73` (WB), `0x2f77` (HAC)~~ — settled: they are the `Audio_Sph`, `Audio_Wb_Sph` and `Audio_HAC_Param` NVRAM records, read through `NVM_GetFileDesc` and framed as `SpeechDriverLAD::SendMessage` frames them; the bytes are the default record `libnvram` creates, and all three frames hash like the blob's | n/a on a unit with the defaults; on another unit the payloads are that unit's records, which is why they are read rather than compiled in |
| ~~whether sending speech messages at all is right on this device~~ — settled: the blob sends them on the phone too (`/dev/ccci_aud`, §2.1); the replacement sends the same list (§7) | what is still unknown is only how fast the modem answers (the 100 ms ack bound is ours) |
| speech mode numbers per output device | `GetSpeechModeByOutputDevice` (blob 0xbdfd4) returned values; or watch the modem log during a call |
| modem gain / mute / sidetone message ids | the wrappers at 0xbd544…0xbd9b8 are computed calls; resolve them with the APS2-packed `.rel.dyn` (0x307f8) decoded, which `readelf`/`rizin` do not do |
| ~~FM ioctl set~~ — the open does exactly one ioctl, `FM_IOCTL_GET_AUDIO_INFO` (settled); what it then does with the answer (analog vs digital FM path) is **unknown** | `FM_IOCTL_*` in `fmradio/inc/fm_ioctl.h`; the rest of the FM protocol is the vendor library's, not the HAL's |
| whether BT SCO is reachable on A11 at all | check whether the 18.1 BT stack uses `audio.a2dp.default.so` only, or expects a `bluetooth.audio` HAL for SCO |
| `AUDIO_MODE_IN_CALL_2` / `IN_CALL_EXTERNAL` (MTK-only mode values 4/5) | not used by A11 (its `audio_mode_t` stops at 3 + `CALL_SCREEN`), so only relevant if a dual-SIM call path is ever added |
| what `get_presentation_position` should return while a stream is playing — the blob returns 0 with a frame count from its handler/timestamp (0x651d0), the replacement returns -ENOSYS | a real PCM/timestamp capture on the phone or reproducing the blob's handler arithmetic against a real ALSA stream; a guessed value was rejected |
| what the stock `create_audio_patch` does if given an M-layout `audio_port_config` on a phone that still had one | no such phone path on A11: the framework always sends the A11 layout with `flags`; the blob's failure was measured in `a11_patch` |
| exact NVRAM partition size/erase size (the test harness uses 16 MiB, 128 KiB erase, `MTD_NANDFLASH`) | the phone's partition table (`/proc/mtd`, `dmesg`), or reading dumchar in the kernel; not read by these audio tests |
| `get_microphones` characteristics: A11's patched slot lands on an MTK extra in the old blob and returns 0 with count unchanged; replacement matches that return | a proper `get_microphones` implementation on a future HAL; no characteristics are read here |


---

## 11. Deliberate differences

Each difference below is intentional; the tests either assert the replacement's
behaviour or declare the bounded difference in `tests/run.sh`.

1. **Android 11 audio port layout.** `create_audio_patch` and
   `release_audio_patch` read the Android 11 `audio_port_config` (with the
   `flags` field before `ext`) and route open streams by I/O handle.  The stock
   blob was built against the older layout and rejects every Android 11 patch
   with `-EINVAL` (SPEC.md section 7).  Reason: routing must work on Android 11;
   copied behaviour would leave every patch rejected.
2. **Write/read error recovery.** On `pcm_write`/`pcm_read` failure other than
   the tinyalsa-handled `EPIPE`, the replacement returns `-EIO`, tears the path
   down so the device client count stays right, and reopens it on the next I/O.
   The stock HAL hides the error and keeps the dead PCM (SPEC.md section 5).
   Reason: a dead PCM must not make the rest of a track or recording fail
   silently, and the path/client count must stay consistent.
3. **Close without standby.** Closing a stream without a prior `standby` tears
   the path down and closes the PCM.  The stock HAL leaves the amplifier, clock
   buffer or PCM on until standby.  Reason: resource and power integrity; the
   framework normally stands streams by first.
4. **Bounded modem acknowledgement wait.** The replacement waits at most 100 ms
   per acknowledged CCCI message (`CCCI_ACK_TIMEOUT_MS`) and continues with the
   remaining messages; the stock HAL has no explicit bound and can stall for
   seconds per message on its A2M buffer lock.  Reason: `setMode()` runs under
   AudioFlinger's time limit; a silent modem must not hang a call.
5. **In-call stream format.** An 8000 Hz mono stream opened in
   `MODE_IN_CALL` is accepted and forced to the voice configuration (16 kHz,
   stereo, S16).  The stock HAL answers `-EINVAL`.  Reason: ask for what the
   framework may send rather than leave a call with no audio.
6. **Rate conversion.** Where the client's rate is not the link's (FM playback
   at 44100 Hz, capture at 48 kHz, the voice link) the replacement converts
   with a linear interpolator (`src/resample.c`) where the stock HAL uses
   libblisrc.  Reason: an open, readable converter; the samples and, by one
   frame, some write lengths differ from the stock HAL's (section 4.3).
7. **A modem in EXCEPTION ends signalling.** When the CCCI port answers
   `ETXTBSY` (the modem crashed, `port_char.c:405-411`) or `ENODEV` (it is
   booting), the replacement stops writing speech messages for the rest of the
   call instead of retrying each one.  Reason: nothing can succeed until the
   modem resets, and the call's audio path is local (`NOTES-playback.md`
   section 11.1).
8. **Per-device client counting.** Two output streams on different devices keep
   both paths enabled; the stock HAL tears the first device's path down when a
   second device opens.  Reason: both routes stay usable and no muted-path state
   is left behind.
9. **Not implemented paths.** FM chip control, BT SCO audio transport,
   compressed offload, voice wake-up, factory test, speech enhancement and
   two-way/BGS recording are not implemented.  Reason: their protocols or
   NVRAM parameters are unknown/absent on this ROM (SPEC.md section 9).
10. **Stream members.** `start`/`stop` are populated and `get_capture_position`
   returns `-ENOSYS`; the stock module's old layout has different slots there
   (calling `start`/`stop` crashes it).  Reason: Android 11 stream ABI safety;
   the framework only calls `start`/`stop` for mmap streams, which this HAL
   never advertises.
11. **Presentation position.** `get_presentation_position` returns `-ENOSYS`
    before playback, as the stock HAL does; after playback starts the stock
    value is unknown and not guessed (SPEC.md section 10).

Known bounded differences that are not deliberate design choices but open items
are listed in `tests/run.sh` (`known_diff`): the modem downlink gain messages on
in-call volume steps, `BGSoundOff` for a stream open before a call, re-applying
all capture controls instead of only changed ones, deferred second-stream PCM
open, the stock HAL's race on headphone DC-offset writes, and its raw packet
queue stalls.  Unknowns and their settling experiments are in section 10.
