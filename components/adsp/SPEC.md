# adsp — specification of the closed MTK audio processing libraries

Scope: the thirteen closed libraries under `lib/` that the stock audio HAL
pulled in for sample-rate conversion, loudness/EQ, compensation filtering,
limiting, shifting, speech enhancement, custom parameters and the Bluetooth
SCO codecs.  For each: its exported interface, who loads it, the call path
that reaches it, and the evidence.  Addresses are file offsets in the stock
binaries of the reference phone's Android 6 system tree; `custparam` means
`lib/libaudiocustparam.so`, `compengine` means
`lib/libaudiocomponentengine.so`, `HAL` means
`lib/hw/audio.primary.mt6737t.so`.  Guesses are marked; unknowns say what
would settle them (section 9).

Method: static analysis only (`readelf`, `objdump -d`, string xrefs resolved
through the literal pools).  No blob was executed for this document; the
runtime experiment that would measure the filter chain is listed in section 9.
The consumer scans are reproducible with `tests/run.sh`.

## 1. The libraries

| library | size (B) | exports (funcs) | role |
|---|---|---|---|
| `libblisrc.so` | 95,844 | 79 | 16-bit sample-rate converter (`BLI_Open/Convert/...`) + `drvb_f0` veneer |
| `libblisrc32.so` | 99,916 | 39 | 32-bit sample-rate converter (`Blisrc_Open/Process/...`, multichannel) |
| `libbessound_hd_mtk.so` | 67,180 | 113 | BesSound HD loudness/DRC/FIR fixed-point DSP (`BLOUD_HD_*`) |
| `libbessurround_mtk.so` | 30,316 | 29 | "surround" virtualizer; no consumer anywhere (section 3.12) |
| `libaudiocompensationfilter.so` | 13,820 | 4 | speaker/headphone compensation-filter NVRAM get/set |
| `libaudiocomponentengine.so` | 34,408 | 61 | `MtkAudioSrc` (SRC), `MtkAudioLoud` (BesSound+comp filter), `MtkAudioBitConverter` |
| `libaudiocustparam.so` | 38,396 | 68 | all audio NVRAM record getters/setters |
| `libaudioresampler.so` | 149,040 | 227 | wrapper over `libblisrc`/`libblisrc32`; no consumer anywhere (section 3.11) |
| `libcvsd_mtk.so` | 42,752 | 42 | CVSD encoder/decoder + G.711 PLC |
| `libmsbc_mtk.so` | 30,308 | 32 | mSBC encoder/decoder (SBC subset) + PLC |
| `libmtklimiter.so` | 34,408 | 106 | limiter DSP (`Limiter_*`) |
| `libmtkshifter.so` | 18,024 | 21 | shifter DSP (`Shifter_Process`) |
| `libspeech_enh_lib.so` | 456,396 | 330 | AP speech enhancement (AEC/NR/AGC/beamforming), `ENH_API_*` |

All are ELF32 ARM, stripped to `.dynsym`, SONAME == file name, linked against
`libmtk_drvb.so` (the DRVB platform check) except `libspeech_enh_lib.so` and
`libaudiocustparam.so`/`libaudiocompensationfilter.so` (which need the NVRAM
stack instead).

## 2. Who loads what

### 2.1 Stock Android 6 image

`DT_NEEDED` scan over every ELF in the stock system tree (reproduced by
`tests/run.sh --stock`):

| library | loaded by (NEEDED) |
|---|---|
| `libblisrc.so` | the HAL, `libaudioresampler.so` |
| `libblisrc32.so` | `libaudiocomponentengine.so`, `libaudioresampler.so` |
| `libbessound_hd_mtk.so` | `libaudiocomponentengine.so` |
| `libaudiocompensationfilter.so` | the HAL, `libaudiocomponentengine.so` |
| `libaudiocomponentengine.so` | the HAL |
| `libaudiocustparam.so` | the HAL, `libaudiocompensationfilter.so` |
| `libmtklimiter.so` | `libaudiocomponentengine.so` |
| `libmtkshifter.so` | `libaudiocomponentengine.so` |
| `libspeech_enh_lib.so` | the HAL |
| `libcvsd_mtk.so` | the HAL |
| `libmsbc_mtk.so` | the HAL |
| `libaudioresampler.so` | **nothing** (no NEEDED, no name string anywhere in the tree) |
| `libbessurround_mtk.so` | **nothing** (same) |

No `dlopen` name strings for any of the thirteen exist outside the libraries
themselves and the HAL's own NEEDED entries; no init rc service, no Java
`System.loadLibrary` (every `.jar`/`.apk` in the tree scanned) references them.
The HAL is linked `-z now` (`DT_FLAGS BIND_NOW`), so each NEEDED entry must
resolve at load time — with the stock HAL in the image, all of its NEEDED
libraries must stay.

The dependency chain inside the set:

```
HAL ──▶ libaudiocomponentengine ──▶ libbessound_hd_mtk, libblisrc32,
 │                                    libmtklimiter, libmtkshifter,
 │                                    libaudiocompensationfilter ──▶ libaudiocustparam
 ├──▶ libaudiocustparam, libaudiocompensationfilter,
 │    libspeech_enh_lib, libcvsd_mtk, libmsbc_mtk, libblisrc (drvb_f0 only)
 └─▶ (libaudioresampler.so: orphan, needs libblisrc + libblisrc32)
```

### 2.2 The Android 11 image as the device tree builds it

The device tree ships the stock files listed in its `proprietary-files.txt`.
Scanning exactly those files (not the whole stock tree) for NEEDED entries
and name strings gives the same table as 2.1: the only consumers inside the
Android 11 image are the stock HAL and the chain above it.  Nothing built
from AOSP source references any of the thirteen names — `frameworks/av`,
`system/media`, `system/bt`, `system/core`, `hardware/`, `packages/`,
`vendor/lineage` grepped clean.  The device tree itself mentions
`libaudiocomponentengine.so` once, in `TARGET_LD_SHIM_LIBS`
(`BoardConfig.mk`), a shim for the *stock* HAL chain; with the open HAL that
line is dead and the porter should drop it (NOTES.md).

### 2.3 The open audio HAL (components/audio)

`components/audio/Android.mk` links `liblog libcutils libtinyalsa libdl`
plus the static `libmtkoss_config`; its sources name none of the thirteen
(the only hits are comments comparing its own converter to libblisrc, and
`speech.c` sending the enhancement mask to the modem).  It `dlopen`s
`libnvram.so` only, for the speech parameter records.  `tests/run.sh`
re-checks this mechanically.

**Consequence.** Once the device lists both `audio` and `adsp` in
`MTKOSS_COMPONENTS`, no file in the image loads any of the thirteen, and
`MTKOSS_adsp_REPLACES` removes them.  Without `audio` (stock HAL still
shipped), they must stay — hence `MTKOSS_adsp_REQUIRES := audio`.

## 3. Per-library interface and call path

### 3.1 `libblisrc.so` — 16-bit SRC

Exports `BLI_Open`, `BLI_Convert`, `BLI_GetMemSize`, `BLI_SetSamplingRate`,
`BLI_Reset`, `BLI_Close` and the `drvb_*` veneer family.  The HAL imports
exactly one symbol, `drvb_f0` — not an SRC entry point (section 3.13) — called
once in the whole 1.1 MB of text, at HAL 0xd6b58.  The `BLI_*` API is used
only by `libaudioresampler.so`, which nothing loads.  **No call path reaches
the converter itself.**

### 3.2 `libblisrc32.so` — 32-bit SRC

Exports `Blisrc_Open`, `Blisrc_Process`, `Blisrc_GetBufferSize`,
`Blisrc_Reset`, `Blisrc_SetSamplingRate`, five `Blisrc_MultiChannel_*`.
Imported only by `libaudiocomponentengine.so` (9 symbols, the `MtkAudioSrc`
implementation) and by the orphan `libaudioresampler.so` (0 symbols).  The
HAL reaches it only through `MtkAudioSrc` (section 4.1).

### 3.3 `libbessound_hd_mtk.so` — BesSound HD DSP

Exports the `BLOUD_HD_*` fixed-point engine (113 functions, 43 coefficient
objects).  Imported only by `libaudiocomponentengine.so`
(`BLOUD_HD_Filter_Design`, `BLOUD_HD_SetHandle`, ...), i.e. it is the DSP
behind `MtkAudioLoud` (section 4.2).  The HAL imports nothing from it
directly.

### 3.4 `libaudiocompensationfilter.so`

Exports `Get/SetAudioCompFltCustParamFromNV/ToNV(AudioCompFltType_t,
_AUDIO_ACF_CUSTOM_PARAM_STRUCT*)` (1260-byte struct).  The HAL imports the
pair; call sites: `AudioALSAStreamManager::UpdateACFHCFEi` (HAL 0x62b68; Gets
at 0x62c08, 0x62c70, 0x62ccc — one per filter type), `AudioFtm::
GetVibSpkCalibrationStatus` (0x6ded4, Get at 0x6df08), and the Set at 0x73748
inside the `AudioMTKFilter_VibSpkAddTone` constructor (0x73608).  Also
imported by `libaudiocomponentengine.so` (3 symbols).  The struct it reads is
the NVRAM compensation-filter record (section 7).

### 3.5 `libaudiocomponentengine.so` — the component engine

Exports `MtkAudioSrc`, `MtkAudioLoud`, `MtkAudioBitConverter` and helpers.
The HAL imports 8 symbols; every call site:

| import | call site (HAL) | enclosing function |
|---|---|---|
| `MtkAudioSrc::MtkAudioSrc(uint,uint,uint,uint,SRC_PCM_FORMAT)` | 0x97230 | `AudioALSAPlaybackHandlerBase::initBliSrc` (0x97168) |
| same | 0x81088, 0x8125c | `AudioVUnlockDL::GetSRCInputParameter` / `SetSRC` |
| same | 0x9ecb4, 0x9ed20 | `AudioALSACaptureDataClient::CheckNeedBesRecordSRC` |
| same | 0xa08b8 | `AudioALSACaptureDataClient` ctor |
| same | 0xa150c, 0xa1560 | `AddEchoRefDataProvider` |
| same | 0x7c2d8 | `BGSPlayBuffer::InitBGSPlayBuffer` |
| same | 0xb6234…0xb63fc | `AudioBTCVSDControl::BT_SCO_InitialModule` |
| `MtkAudioLoud::MtkAudioLoud(uint)` | 0x72bec | `AudioMTKFilter::init` (0x72bbc) |
| `MtkAudioLoud::SetWorkMode(uint,uint,uint,bool)` | 0x72d8c | `AudioMTKFilter::start` (0x72d24) |
| `MtkAudioLoud::IsZeroCoeffFilter()` | 0x72c8c, 0x73048 | `AudioMTKFilter::init` / `setParameter` |
| `MtkAudioLoud::getBesSoundVer()` | 0x72d18 | `AudioMTKFilter` ctor (0x72cc4) |
| `MtkAudioLoud::SetOutputGain(int,uint)` | 0x730ac | `AudioMTKFilter::setOutputGain` |
| `MtkAudioLoud::SetNotchFilterParam(uint,uint,int)` | 0x730ec | `AudioMTKFilter::setFilterParam` |
| `MtkAudioBitConverter::MtkAudioBitConverter(uint,uint,BCV_PCM_FORMAT)` | 0x73788 | `AudioMTKFilter_VibSpkAddTone` ctor |

`initBliSrc` is called from the `open()` of every playback handler —
`AudioALSAPlaybackHandlerNormal` (0x98c44), `...Fast` (0x99820),
`...FMTransmitter` (0x9a4b4), `...BTSCO` (0x9aba4), `...HDMI` (0x9b8d4),
`...Offload` (0xd2f04) — so the engine's SRC sits in the normal playback path
whenever the client rate differs from the link rate.  The open HAL converts
rates itself (`components/audio/src/resample.c`, a linear interpolator; the
audio component's SPEC.md §11.6 records the sample-level difference).

### 3.6 `libaudiocustparam.so` — audio NVRAM parameters

68 exports, all `Get/Set…ParamFromNV/ToNV` over the audio NVRAM records
(section 7).  The HAL imports 29 of them (volume, speech NB/WB/HAC, dual-mic,
VoIP, HD-record, DC calibration, function switches, BesLoudness/AudEnh
options, feature query).  They are called from the volume tables, the speech
parameter upload, `UpdateACF`, and the capture client.  The open HAL reads
the handful of records it needs through the `nvram` component instead
(`components/audio/src/speech.c`) and compiles the volume ranges from the
build-time extraction (`tools/audio-extract.py`).

`QueryFeatureSupportInfo()` (custparam 0x2a0c) returns the compile-time
constant `0x02290055`; it reads no record.

### 3.7 `libspeech_enh_lib.so` — AP speech enhancement

480 exports: the 42 `ENH_API_*` entry points (generic `Alloc/Free/Get_Memory/
Get_Version/Process/Rst` plus per-module `FE/AEC/NDC/STE/HSR/SCH/Compressor`
variants) and internal DSP.  The HAL imports only the six generic ones, and
every call site is inside `SPELayer`:

| call site (HAL) | enclosing function |
|---|---|
| 0x86168, 0x86ab8 (`ENH_API_Free`) | `SPELayer::Clear` / `SPELayer::Start` (0x86878) |
| 0x86ae0 (`Get_Version`), 0x86b14 (`Get_Memory`), 0x86b80 (`Alloc`), 0x86b8c (`Rst`) | `SPELayer::Start` |
| 0x8a454 (`ENH_API_Process`) | `SPELayer::Process_Record` (0x8a104) |
| 0x8acd0 (`ENH_API_Process`) | `SPELayer::Process_VoIP` (0x8a6e4) |

`SPELayer::Process` (dispatch at 0x8b424/0x8b488) is called only from
`AudioALSACaptureDataClient::BesRecordPreprocess` (0xa00a0; calls at 0xa011c),
which is called only from `AudioALSACaptureDataClient::copyCaptureDataToClient`
(0xa0fe4, 0xa10b8) — the capture read path.  `SPELayer::Start` is called only
from `AudioALSACaptureDataClient::StartBesRecord` (0x9e2d0, call at 0x9e30c),
reached from the capture client constructor (0xa0948) and `UpdateBesRecParam`
(0x9fc20).  See section 5 for what this means.

The library itself reads no NVRAM and does no I/O (NEEDED: `libnativehelper,
libcutils, libc++, libdl, libc, libm`; no `NVM_*`, no `property_get`, no
sockets).  Its tuning-parameter names exist only as strings (`enhance_pars[%d]`,
`MIC_DG`, `RCV_DG`, `Device_mode`, …) — the same field names as the speech
NVRAM records — and it ships an offline file harness (`input_filename1/2`,
`output_UL_filename1/2`, `error opening CONFIG file %s`), i.e. its parameters
are meant to be handed in by the caller.  In the stock HAL the caller is
`AudioSpeechEnhanceInfo`, which fills them from `libaudiocustparam`'s
`GetNBSpeechParamFromNVRam` / `GetWBSpeechParamFromNVRam` /
`GetHACSpeechParamFromNVRam` / `GetDualMicSpeechParamFromNVRam` and the
HD-record records (section 7).

### 3.8 `libcvsd_mtk.so` / `libmsbc_mtk.so` — BT SCO codecs

Pure codec libraries: `CVSD_{ENC,DEC}_{Init,Process,GetBufferSize}` plus
`g711plc_*` PLC, and `MSBC_{ENC,DEC}_{Init,Process,GetBufferSize}` plus the
`sbc_*` frame pack/unpack.  Their undefined-symbol sets contain no I/O at all
(no `open/read/write/socket/ioctl`; the only non-libc import is
`sec_drv_base_check`/`sec_drv_info_update` from `libmtk_drvb.so`).  Every call
site in the HAL is inside `AudioBTCVSDControl`:

| call site (HAL) | enclosing function |
|---|---|
| 0xb5f9c…0xb6004 (`*_GetBufferSize`, `g711plc_GetMemorySize_v2`) | `BT_SCO_GetMemorySize_4ByteAlign` |
| 0xb60f8…0xb6450 (`g711plc_construct_v2`, `CVSD/MSBC_{ENC,DEC}_Init`) | `BT_SCO_InitialModule` (0xb6088) |
| 0xb70d8…0xb778c (`CVSD/MSBC_DEC_Process`, `g711plc_*`) | `btsco_process_RX_CVSD` / `btsco_process_RX_MSBC` |
| 0xb7970, 0xb7a70 (`CVSD/MSBC_ENC_Process`) | `btsco_process_TX_CVSD` / `btsco_process_TX_MSBC` |

The transport around them is the HAL's own BT-SCO-over-modem machinery
(`AudioBTCVSDControl`, `AudioExtMDCVSDThread`, `/dev/ccci_aud` shared
buffers); the HAL imports no `socket`/`connect`/`send` at all.  See section 6.

Confirmed by execution (qemu `run32` against the stock tree; probes in
`tests/smoke/`, interposer audited in AUDIT.md):

- `CVSD_ENC_GetBufferSize()` = 12, `CVSD_DEC_GetBufferSize()` = 12,
  `MSBC_ENC_GetBufferSize()` = 1504, `MSBC_DEC_GetBufferSize()` = 1984
  (state-buffer bytes; these entry points do not call `drvb_f0`).
- `CVSD_ENC_Init(state)` takes only the 12-byte state and leaves its three
  words at `{0, 0, 10}`.
- `CVSD_ENC_Process(state, pcm16, int *in_samples_io, unsigned char *out,
  int *out_bytes_io)` returned 160 for 160 input samples, left
  `*in_samples_io` at 0 and `*out_bytes_io` at 20 — one bit per sample,
  packed LSB-first within each byte (packing order read from the
  disassembly, 0x1464…0x1510).
- The encoder calls `drvb_f0` at the top of every `Process` (0x140c) and
  takes an anti-tamper branch at 0x1530 when it returns non-zero: that path
  mixes `time()` into the state words, so a failed DRVB check corrupts the
  codec output instead of refusing to run.  What `drvb_f0` checks on a real
  platform remains unknown (section 9).
- The meaning of the three state words (estimator / step size / sign
  history) is inferred from the disassembly, not verified.

### 3.9 `libmtklimiter.so` / `libmtkshifter.so`

Imported only by `libaudiocomponentengine.so` (4 `Limiter_*` symbols;
`Shifter_Process`).  No HAL call site reaches them except through the engine's
filter chain (section 4).

### 3.10 `libbessound_hd_mtk.so` vs `libbessurround_mtk.so`

`libbessurround_mtk.so` has **no consumer anywhere** in the stock tree: no
NEEDED entry, no name string outside the file itself.  It can be deleted
without touching anything, independent of the HAL question.

### 3.11 `libaudioresampler.so`

Same: no consumer anywhere in the stock tree (no NEEDED, and the substring
`audioresampler` occurs in no other file, so no fragment for a
runtime-constructed dlopen name exists either).  It needs `libblisrc.so` and
`libblisrc32.so`, which is the only reason those two would otherwise look
"used" beyond the HAL chain.

### 3.12 `drvb_f0` (why `libblisrc.so` looks needed)

`drvb_f0` is exported by 22 MTK DSP libraries (among them `libblisrc`,
`libbessound_hd_mtk`, `libcvsd_mtk`, `libmsbc_mtk`, `libmtklimiter`,
`libmtkshifter`).  In `libblisrc.so` it is a 6-byte Thumb veneer
(`b.w` into ARM code).  The HAL calls it exactly once (0xd6b58) and it
resolves to `libblisrc.so` only because that is the first NEEDED entry among
its providers.  Beyond the DRVB platform check it also gates correct codec
output: in `libcvsd_mtk.so` a non-zero return sends the encoder down an
anti-tamper path that corrupts the state (section 3.8), so the check doubles
as copy protection.  What it reads on a real platform is **unknown**
(section 9).  A rebuilt HAL simply never references it; the open HAL does not.

## 4. The playback filter chain and its gates

The stock HAL runs a post-processing chain on playback buffers:

```
AudioALSAPlaybackHandlerBase::doPostProcessing   (HAL 0x96fe0)
  └── AudioMTKFilterManager::start/process/stop  (0x73278 / 0x73ff4 / 0x7341c)
        └── AudioMTKFilter (one per comp-filter type, ctor 0x72cc4)
              └── MtkAudioLoud  (compengine; BesSound HD + comp filter
                  + limiter + shifter inside libaudiocomponentengine.so)
```

`AudioALSAStreamManager::openOutputStream` creates the manager (call at
0x5ed00); `doPostProcessing` runs it per buffer when the stream attributes
allow (HAL 0x96fe0: skips when the attribute byte at +0xd0 is non-zero, when
the byte at +0x31 is zero and the word at +8 has bit 2 set — the
`stream_attribute_t` layout behind those offsets is **unknown**, section 9).

`AudioMTKFilterManager::init` (0x737bc) creates four `AudioMTKFilter` objects
with `AudioCompFltType_t` = 0, 1, 2, 3 and modes 4, 6, 7, 4, plus a
`AudioMTKFilter_VibSpkAddTone`.  `AudioMTKFilter::init` (0x72bbc) builds the
`MtkAudioLoud` (2488-byte object) and pushes the constructor's four uints
through the engine's `SetParameter(uint, void*)` dispatcher (compengine
vtable slot 0, selectors 1, 2, 3, 4, 5, and 7 when the mode is 0).

The gates, all read at HAL/manager construction:

1. **BesLoudness status** — `AudioALSAStreamManager` ctor (0x63da4) calls
   `GetBesLoudnessControlOptionParamFromNV` (0x63fb4) and stores
   `mBesLoudnessStatus = bit 1 of the first word of NVRAM LID 16`
   (`Audio_AudEnh_Control_Opt`; the bit extract is `ubfx r3, r3, #1, #1` at
   custparam 0x4294).  Factory default record `02 00 00 00` → **1 (on)**.
   (The same ctor reads the property `persist.af.vw_need_on`, default "0",
   at 0x63f88 — voice wakeup, unrelated to the filter chain.)
2. **AudEnh control option** — `AudioMTKFilterManager::init` calls
   `GetAudEnhControlOptionParamFromNV` (0x73874) and stores
   `bit 0 of the same LID 16 word` (mask `and r3, r2, #1` at custparam
   0x4054).  Factory default → **0 (off)**.  `setParamFixed` (0x73508) writes
   the bit back to NVRAM; `AudioALSAStreamManager::SetMusicPlusStatus` drives
   it from a `setParameters` key.
3. **Feature properties** — `IsAudioSupportFeature(n)` (HAL 0x759c8) is
   `property_get` of `persist.af.feature.dmic` (n=1),
   `persist.af.feature.2in1spk` (n=2), `persist.af.feature.vibspk` (n=3),
   each default `"0"`, result = first char != '0'.  None of the three
   properties exists in the stock `build.prop` or in the Android 11 device
   tree, so all three read **0** on this phone.
4. **Device bits** — `AudioMTKFilterManager::start` (0x73278) switches on the
   output device: speaker (0x2) starts filter type 0 (and type 3 only if
   feature 3); headset/headphone (0x4|0x8) runs filter type 2 only when the
   AudEnh option (gate 2) is non-zero **and** the filter's zero-coefficient
   flag is clear; earpiece (0x1) requires features 2 and 3.
5. **Zero coefficients** — `MtkAudioLoud::copyParam` (compengine 0x413e…)
   checks the coefficient banks of the pushed parameter block (object offsets
   92–104, 204–216, and six 8-word banks at 108+4k…284+4k) and caches the
   result at object+2480; `IsZeroCoeffFilter` (compengine 0x4928) returns
   that byte.  With the factory-default compensation-filter records all
   checked banks are zero (section 7), so every filter reports
   "zero coefficients".

`AudioMTKFilter::start` (0x72d24) itself calls `SetWorkMode` and the engine's
`Open` (vtable slot 2) without consulting the zero-coefficient flag; the flag
is consulted by the manager (gate 4) and re-computed in `setParameter`
(0x72f60) after pushing a new parameter block through `SetParameter`
selector 6.  Whether a started filter with all-zero coefficients changes a
single sample is **not established by static analysis** — that is the runtime
experiment in section 9.

## 5. `libspeech_enh_lib.so`: AP or modem?

**The AP library is not in the voice-call audio path.**  Every `ENH_API_*`
call site is inside `SPELayer` (section 3.7), and `SPELayer` is reachable
only from the capture client's BesRecord path (`StartBesRecord` →
`SPELayer::Start`; `copyCaptureDataToClient` → `BesRecordPreprocess` →
`SPELayer::Process` → `Process_Record` / `Process_VoIP`).  There is no call
site in any call-setup, voice-link or playback function.

Voice-call enhancement on this platform is **modem-side**: the HAL configures
it through `SpeechDriverLAD::SetSpeechEnhancement_bool` (HAL 0xbc50c area;
the "enhance_on = %d" log strings resolve there and in
`SpeechDriverDummy::SetSpeechEnhancement_bool` 0x78264) and
`SetAllSpeechEnhancementInfoToModem`, sending the speech NVRAM records and
the enhancement mask over the CCCI speech port.  The open HAL sends the same
mask message (`components/audio/src/speech.c`, `MSG_SET_SPEECH_ENHANCEMENT_MASK
= 0x2f24`).

What the AP library actually served on the stock image: **BesRecord**
(enhanced capture: noise suppression / AGC / beamforming on the recording,
including VoIP uplink) — gated by the HD-record NVRAM records, the
`QueryFeatureSupportInfo()` constant and `CheckBesRecordMode` /
`CheckBesRecordBypass` (the exact boolean combination is unknown, section 9).
The open HAL does not reproduce BesRecord or VoIP enhancement; that is the
real loss of deleting `libspeech_enh_lib.so`, and it affects recording and
VoIP, not the GSM call itself.  (The audio component's NOTES.md attributes a
narrowed call uplink to this library; the call-site evidence above contradicts
that for the call path — what would settle the disagreement is a call
recording on the phone, section 9.)

## 6. CVSD/mSBC and Bluetooth SCO on Android 11

Stock: the codecs run only inside `AudioBTCVSDControl` (section 3.8), which
bridges BT SCO to the **modem** PCM path over CCCI shared memory
(`Voice_MD1_BT` / `VOIP_Call_BT_*` devices), not to a Bluetooth socket.

Android 11 image as the device tree builds it:

- the manifest declares `android.hardware.bluetooth` (HCI only); **no
  `android.hardware.bluetooth.audio` HAL** is declared or shipped, so no SCO
  audio transport exists at all;
- `audio.a2dp.default` (A2DP) is shipped; A2DP does not use these libraries;
- AOSP `system/bt` mentions mSBC/CVSD only as eSCO air-interface parameters
  (`esco_parameters.cc`, `bta_ag_sco.cc`, …) — the encode/decode happens in
  the controller or a BT audio HAL, neither of which is these libraries;
- the open HAL refuses BT SCO playback with `-EINVAL`, which is what the
  stock module does on this phone when no SCO path is up, and does not
  implement the modem PCM bridge (its message payloads are unknown).

**No file in the Android 11 image loads `libcvsd_mtk.so` or
`libmsbc_mtk.so`.**

## 7. NVRAM records and factory defaults

Record table and defaults from the stock `libcustom_nvram.so` (the `nvram`
component reconstructs the same table; LIDs are the table indices):

| LID | record | size | factory default | used for |
|---|---|---|---|---|
| 16 | `Audio_AudEnh_Control_Opt` | 4 | `02 00 00 00` | bit 0 = AudEnh option (off), bit 1 = BesLoudness status (on) |
| 51 | `Audio_CompFlt` | 1260 | header words non-zero (offsets 0–87, 632), **coefficient banks zero**, bytes 1256–1257 non-zero | speaker compensation filter (type 0) |
| 60 | `Headphone_CompFlt` | 1260 | all zero except 1256–1257 | headphone filter (type 2) |
| 66 | `VibSpk_CompFlt` | 1260 | like LID 51 | vibro-speaker filter (type 3) |
| 67/68 | `MusicDRC_CompFlt` / `RingToneDRC_CompFlt` | 1260 | DRC curves present | music/ringtone DRC |
| 63/64 | `Audio_Hd_Record_Param` / `..._Scene_Table` | 4054 / 135 | non-zero (627 bytes) | BesRecord parameters |
| 73 | `AUDIO_FUNC_SWITCH_Param` | 6 | all zero | feature switches |
| 35/36/… | `Audio_Sph`, `Audio_Wb_Sph`, `Sph_Dual_Mic`, `Audio_HAC_Param` | 1444/2416/936/650 | speech tunings | sent to the modem for call enhancement |

The 1260-byte `_AUDIO_ACF_CUSTOM_PARAM_STRUCT` layout beyond "header words +
coefficient banks + trailing bytes" is **unknown** (section 9); the
zero-coefficient check in section 4 gate 5 is what the engine itself looks
at, and those banks are zero in every factory-default filter record.

Caveat: factory defaults are what a **fresh** `/data/nvram` gets.  The
owner's phone may carry written records (they survive a ROM flash); reading
`/data/nvram/media/Audio_AudEnh_Control_Opt`, `Audio_CompFlt`,
`Headphone_CompFlt` and `Audio_Hd_Record_Param` off the phone settles what
the stock HAL actually applied there.

## 8. What the open image loses (deliberate differences)

1. **Rate conversion quality.** The open HAL's linear interpolator replaces
   the engine's polyphase SRC (`MtkAudioSrc` → `libblisrc32`).  Sample-level
   differences are recorded in the audio component's SPEC.md §11.6; no
   anti-alias filtering on the way down.
2. **BesSound HD / compensation filter / limiter / shifter are not
   reproduced.** With factory-default NVRAM the coefficient banks are zero
   and the AudEnh option bit is 0, so the headphone path was bypassed and
   the speaker path ran with zero coefficients; the audible effect of the
   speaker path with the owner's own records is unmeasured (section 9).
   BesLoudness status defaults to on, but status alone does not push
   coefficients into the engine.
3. **BesRecord / VoIP enhancement** (`libspeech_enh_lib.so`) is not
   reproduced: enhanced recording and VoIP uplink processing are gone; the
   GSM call path is unaffected (section 5).
4. **BT SCO audio** was already not carried over (section 6); the codecs go
   with it.
5. **MusicPlus / ACF preview `setParameters` keys** (static `String8` keys
   `SetBesLoudnessStatus`, `GetBesLoudnessStatus`, `UpdateBesRecordParameters`,
   `SetACFPreviewParameter`, … initialized in the HAL's static initializer
   block at 0x44260…) have no effect in the open HAL.

## 9. Unknowns, and what would settle them

| question | how to settle it |
|---|---|
| does a started `MtkAudioLoud` with all-zero coefficient banks alter samples (speaker path, factory defaults)? | runtime experiment: drive compengine's `MtkAudioLoud` under `run32` exactly as `AudioMTKFilter` does (ctor mode 4, `SetParameter` selectors 1–5, `SetWorkMode`, `Open`, push the factory-default 1260-byte block via selector 6, `Process`) and compare output to input; no harness exists yet |
| what does the owner's phone actually have in LIDs 16/51/60/63? | read the four records off the phone (`/data/nvram/media/…`) |
| the `stream_attribute_t` offsets gating `doPostProcessing` (attr+0xd0, +0x31, word+8 bit 2) | MTK `stream_attribute_t` header, or disassemble the attribute fillers |
| the exact BesRecord enable combination (`QueryFeatureSupportInfo` 0x02290055, HD-record params, `CheckBesRecordMode`/`Bypass`) | disassemble `CheckBesRecordMode` (HAL 0x9e740) fully, or observe a recording with enhancement on the stock ROM |
| what `drvb_f0` checks on a real platform (in `libcvsd_mtk.so` its return value visibly gates codec output, §3.8) | a phone, or the DRVB library source |
| the 1260-byte `_AUDIO_ACF_CUSTOM_PARAM_STRUCT` field layout | MTK audio headers, or `getDefault*`/`copyParam` disassembly in custparam/compengine |
| can a `dlopen` with a runtime-constructed name load one of the thirteen? | static scans exclude name strings and fragments in the image; a constructed name outside the image cannot be excluded statically — no such code exists in the AOSP tree grepped |
| does the disagreement with the audio component's "narrowed call uplink" note matter on the owner's phone? | record both sides of a call on stock and on the open image and compare |
