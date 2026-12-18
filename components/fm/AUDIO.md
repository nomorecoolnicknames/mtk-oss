# Request for the audio HAL: FM playback and capture routing

Target: `mtk-oss/components/audio` (not edited by this stream).  The FM chip
control (power up/down, tuning, seek/scan, RDS, mute, antenna) is handled by
`components/fm` in the FMRadio process.  The audio HAL only has to carry audio
between the FM chip and AudioFlinger.

## What the stock phone does

The FMRadio app (`FmService.java`, `config_useSoftwareRenderingForAudio=true`)
records FM with `AudioRecord(MediaRecorder.AudioSource.RADIO_TUNER, 44100,
stereo, PCM_16BIT)` and plays the same bytes with an `AudioTrack` on
`STREAM_MUSIC` (speaker or headset), so the normal path is:

1. HAL `open_input_stream` with `devices = AUDIO_DEVICE_IN_FM_TUNER` and
   `source = AUDIO_SOURCE_FM_TUNER`, 44100 Hz stereo S16;
2. HAL `open_output_stream` for the ordinary speaker/headset device (the app
   says `FORCE_SPEAKER` or `FORCE_NONE` through
   `AudioSystem.setForceUse(FOR_PROPRIETARY, ...)`).

The stock HAL also has a direct path (`AUDIO_DEVICE_OUT_FM` and
`AUDIO_DEVICE_IN_FM_TUNER`) and the app can create an FM-tuner-to-headset
audio patch when `config_useSoftwareRenderingForAudio` is false.

## What the audio HAL must do (measured stock behaviour and kernel ABI)

1. **Query the FM chip audio path.**  On opening an FM stream
   (`AUDIO_DEVICE_IN_FM_TUNER` or `AUDIO_DEVICE_OUT_FM`), open `/dev/fm`
   `O_RDWR`, issue `FM_IOCTL_GET_AUDIO_INFO` (`_IOWR(0xf5, 48, fm_audio_info_t*)`
   = `0xc004f530`, `fmradio/inc/fm_ioctl.h:79`, handler
   `fmradio/core/fm_module.c:1016-1033`) with the 20-byte `fm_audio_info_t`
   from `platform/mt6735-k3.18/audio_fm.h`, and close the fd.  This is the
   only `/dev/fm` action the stock audio HAL performs at FM stream open
   (`re-audio` measurement `play_fm`: `DEV open /dev/fm`, `ioctl
   0xc004f530`, close).  Do not use `FM_IOCTL_I2S_SETTING`: on this kernel
   the low-level `i2s_set` callback is compiled out (`mt6627_fm_lib.c:1565-1568`
   inside `#if 0`), so ioctl 33 returns `-FM_EPARA` (-1002).

2. **Select the audio path from the answer.**
   `mt6627_fm_config.c:84-109` initializes the default `aud_cfg`:
   `aud_path = FM_AUD_I2S (1)`, `i2s_info = {status = FM_I2S_OFF (1),
   mode = FM_I2S_MASTER (0), rate = FM_I2S_32K (0)}`, `i2s_pad =
   FM_I2S_PAD_CONN (0)`.  The phone's `etc/fmr/mt6627_fm_cust.cfg` changes
   only RX thresholds/de-emphasis/oscillator, not the audio path.
   - `FM_AUD_I2S` (1): carry FM audio over the FM I2S link.  The kernel links
     are `FM_I2S_RX_Playback` / `FM_I2S_Playback` (PCM platform header
     `AUDIO_PCM_FM_I2S = 21`, `mt_soc_machine.c:1062-1076`) and
     `FM_I2S_Capture` (`AUDIO_PCM_FM_I2S_CAPTURE = 22`), with
     `mt_soc_dai_stub.c:485-525` allowing 8000..48000 Hz, 1..2 channels, and
     the platform header limit 32000..48000 Hz.  The chip's I2S rate comes
     from `i2s_info.rate`: 0 -> 32000, 1 -> 44100, 2 -> 48000 Hz;
     `i2s_info.mode` is MASTER (0) or SLAVE (1).  Use that rate for the FM
     PCM, or resample to the client's 44100 Hz as the stock HAL's capture
     provider does with its `libblisrc` conversion.  For an FM capture stream
     the audio comes from this link, not from the ordinary microphone/PCM 1
     path; for an FM output stream no generic speaker/headset amplifier or
     gain-table path is applied — the stock HAL only writes the ADC gains and
     lets the FM chip's own output path feed the codec
     (`re-audio` `play_fm` trace), so do not route it through the ordinary
     `I2S0DL1` playback path/amplifiers.
   - `FM_AUD_ANALOG` (0): analog FM enters the codec directly; select the
     codec/mixer analog FM path (no FM I2S PCM).  Which exact mixer controls
     the stock HAL toggles for analog FM is not extractable from the blob
     without a phone; the default on this MT6627 config is I2S, so I2S is the
     path that matters first.
   - `FM_AUD_MRGIF` (2): FM via the merged interface (`FM_MRGTX_Playback`,
     `AUDIO_PCM_FM_MRGTX = 14`, 44100 Hz only per
     `mt_soc_dai_stub.c:391-400`); keep it as the fallback if the chip
     reports this path.
   - `FM_AUD_ERR` / invalid fields: do not crash; fall back to the FM I2S
     link or return `-ENODEV` and log.

3. **Chip volume.**  The stock `WCNChipController::SetFmChipVolume` sends
   `FM_IOCTL_SETVOL` (`_IOWR(0xf5, 4, uint32_t*)` = `0xc004f504`,
   `fm_ioctl.h:12`, handler `fm_module.c:433-451`) to `/dev/fm` with a value
   clamped by the kernel to 0..15 (`fm_main.c:1423-1443`; `fm_setvol`
   returns `-EPERM` unless the chip is RX-on).  The stock HAL exposes
   `set_parameters("fm_volume=N")` and `AudioALSAFMController::setFmVolume`;
   implement it by writing the chip volume over `/dev/fm` if the stream is
   open, with the same 0..15 clamp.  Do not change the FM chip's regulatory,
   tuning or antenna settings from the audio HAL.

4. **Lifecycle.**  Start the FM PCM/route when the FM stream starts, stop and
   close it on standby/close; a second FM stream can share the capture
   provider as the stock HAL does.  Keep `/dev/fm` opens short (open, ioctl,
   close) as the stock HAL does so the FMRadio process's own `/dev/fm` fd is
   not held by audioserver.

5. **What is already in `components/audio`.**  The current tree already maps
   `AUDIO_DEVICE_OUT_FM` and `AUDIO_DEVICE_IN_FM_TUNER` to
   `AUDIO_PCM_FM_I2S` and enforces the 32..48 kHz FM range
   (`components/audio/src/streams.c:321-345`,
   `platform/mt6735-k3.18/audio_pcm.h:62-63`), and
   `platform/mt6735-k3.18/audio_fm.h` already defines the ioctl and
   structures.  What is missing is the `/dev/fm` open + `GET_AUDIO_INFO` step,
   using `i2s_info.rate` (32/44.1/48 kHz) for the FM PCM, not applying the
   generic output amplifier/gain path to FM, and the optional `SETVOL`
   handling above.
