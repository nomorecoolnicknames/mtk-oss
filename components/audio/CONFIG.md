# audio configuration

The audio HAL is built once for the MT6735/MT6737 platform family.  Values
that can differ between phones are read at run time from
`/vendor/etc/mtkoss/audio.conf` with `mtkoss_config_load("audio")`.
A missing file or key gives the platform default in
`platform/mt6735-k3.18/audio_defaults.h`, which is the reference phone's
value.  The file syntax is `key = value`, one key per line; `#` starts a
comment; keys are case-sensitive and later lines win (see
`common/config/mtkoss_config.h`).

Only a key whose phone value differs from the platform default needs to be
written.  `devices/ctyon-ct07/audio/audio.conf` therefore has no overrides.
`mtk-oss.mk` copies `$(MTKOSS_CONFIG)/audio/*.conf` to
`/vendor/etc/mtkoss/`; absent `MTKOSS_CONFIG` it uses
`devices/$(MTKOSS_DEVICE)/audio/`.

## Keys

| key | type | default | meaning | how to find the value on a phone |
|---|---|---|---|---|
| `audio_device_xml` | string (path) | `/system/etc/audio_device.xml` | The stock analog-switch database parsed at device open. | Check that `/system/etc/audio_device.xml` exists; the path is also in the stock HAL's string table (`strings system/lib/hw/audio.primary.<platform>.so`). |
| `seq_headphone_output` | string | `headphone_output` | `audio_device.xml` sequence applied for headphone/wired-headset output and for the speaker's headphone-amplifier stage. | Find `<path name="...">` entries in `/system/etc/audio_device.xml`; the stock `OpenHeadphonePath()` string table names the sequence it applies. |
| `seq_ext_speaker_output` | string | `ext_speaker_output` | `audio_device.xml` sequence for the external speaker amplifier (speaker output and speaker+headphone). | Same XML and stock `OpenSpeakerPath()`/`OpenHeadphoneSpeakerPath()` strings; the turnoff order is the reverse. |
| `seq_receiver_output` | string | `receiver_output` | `audio_device.xml` sequence for the earpiece receiver. | Same XML and stock `OpenReceiverPath()` string; the 2-in-1 variant uses a different sequence name on boards that select it. |
| `seq_builtin_mic` | string | `builtin_Mic_SingleMic` | `audio_device.xml` sequence for the built-in microphone and the call's input path. | Same XML; stock capture open log/string table (`ApplyDeviceTurnonSequenceByName`, `builtin_Mic_SingleMic`). |
| `seq_back_mic` | string | `builtin_Mic_BackMic` | `audio_device.xml` sequence for the back microphone. | Same XML; capture handler string for the back mic. |
| `seq_headset_mic` | string | `headset_mic_input` | `audio_device.xml` sequence for the wired-headset microphone. | Same XML; stock capture open log/string table (`headset_mic_input`). |
| `seq_mic1_type_acc` | string | `Mic1TypeACCMode` | `audio_device.xml` setting sequence applied to microphone bias 1 at device open. | Same XML (`Mic?TypeACCMode`); stock `setMicType()` strings. |
| `seq_mic2_type_acc` | string | `Mic2TypeACCMode` | Microphone bias 2 initialisation sequence. | Same as `seq_mic1_type_acc`. |
| `seq_mic3_type_acc` | string | `Mic3TypeACCMode` | Microphone bias 3 initialisation sequence. | Same as `seq_mic1_type_acc`; omit/keep unused if the board has no such input. |
| `seq_mic4_type_acc` | string | `Mic4TypeACCMode` | Microphone bias 4 initialisation sequence. | Same as `seq_mic1_type_acc`; omit/keep unused if the board has no such input. |
| `supported_devices` | integer (decimal or `0x` hex) | `0xca103cff` | Value returned by `get_supported_devices()`. Android 11 ignores it for HAL API 2.0+, but the stock module returns a constant from its board configuration. | Disassemble the stock `get_supported_devices` wrapper (`0x...` in the blob) or read its return value in an emulation/on-device trace. |
| `vowcfg2` | integer | `8738` | Value written to `Audio VOWCFG2 Data` at device open. This board has no `/dev/vow` driver, but the writes are part of the stock HAL's start-up sequence. | Trace the stock HAL's mixer writes at device open (or read the values from its start-up log); `tinymix`/`logcat` on a rooted phone shows the same writes. |
| `vowcfg3` | integer | `34663` | Value written to `Audio VOWCFG3 Data` at device open. | Same as `vowcfg2`. |
| `vowcfg4` | integer | `14` | Value written to `Audio VOWCFG4 Data` at device open. | Same as `vowcfg2`. |
| `speech_enh_mask` | string (two integers separated by a space) | `0xffbf 0xffffff9e` | Default for the modem speech-enhancement mask when the framework property is unset; the main half is the message parameter and the dynamic half is the reserved word. If the property is set, the property wins. | Run `getprop persist.af.modem.sph_enh_mask`; if it is empty, the stock HAL's default is in its string/log table (it prints the value it parses). |
| `speech_md_ul_gain` | integer | `0x38` | Parameter of the modem uplink-gain message sent when capture opens in a call. It comes from the NVRAM microphone table (0x38 = 14 dB in 0.25 dB units on the default table). | Trace the stock HAL's CCCI `0x2f01` write during a call (tests/halrec logs the frames), or read the phone's NVRAM microphone record with the NVRAM tools. |
| `speech_hac_send_len` | integer | `604` | Number of bytes of the HAC NVRAM record sent in the `0x2f77` payload. The record is longer (650 bytes on the reference phone); the stock HAL sends only this prefix. | Trace the stock HAL's `0x2f77` CCCI frame at call start and subtract the 6-byte block header, or compare with the HAC record size generated by the extractor. The NVRAM read clamps a value above the record size to the record size; values above the 2416-byte speech-block buffer are rejected. |

The MediaTek framework property name (`persist.af.modem.sph_enh_mask`) and the
`audio_device.xml` schema tokens (`turnon`, `turnoff`, `setting`) are the same
across the platform and live in `platform/mt6735-k3.18/audio_framework.h`.

## Build-time data from the phone's stock binaries

The per-slot volume ranges and the speech NVRAM record ids/sizes exist only in
the phone's stock `libcustom_nvram.so`.  They are never committed.  In
`BoardConfig.mk` the device names that file:

```make
MTKOSS_audio_NVRAM_LIB := $(MTKOSS_SYSROOT)/system/lib/libcustom_nvram.so
```

At build time `components/audio/Android.mk` passes that path to
`tools/audio-extract.py --nvram-lib ... --out-dir $(TARGET_OUT_INTERMEDIATES)/audio`,
which generates `audio_generated.h` with `AUDIO_VOL_RANGE_COUNT`,
`audio_vol_range[]` and `AUDIO_NVRAM_SPEECH_{NB,WB,HAC}_{LID,RECORD_SIZE}`.
The component tests pass the same file from `$MTKOSS_SYSROOT`.  If
`MTKOSS_audio_NVRAM_LIB` is not set, the build falls back to
`$(MTKOSS_SYSROOT)/system/lib/libcustom_nvram.so`; commit neither the blob nor
the generated header.
