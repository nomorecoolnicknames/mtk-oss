// SPDX-License-Identifier: Apache-2.0
/*
 * Platform defaults for the audio HAL's run-time configuration on
 * MT6735/MT6737 with a 3.18 kernel.  A phone overrides a key in
 * /vendor/etc/mtkoss/audio.conf; components/audio/CONFIG.md documents every
 * key, type and how to find its value.
 */
#ifndef MTKOSS_AUDIO_DEFAULTS_H
#define MTKOSS_AUDIO_DEFAULTS_H

/* Stock analog-switch database (SPEC.md sections 2.2 and 5). */
#define AUDIO_DEFAULT_XML_PATH "/system/etc/audio_device.xml"

/* Sequence names in the standard MTK audio_device.xml applied by the stock
 * Open*Path()/setMicType() functions (SPEC.md sections 3 and 5). */
#define AUDIO_DEFAULT_SEQ_HEADPHONE_OUTPUT "headphone_output"
#define AUDIO_DEFAULT_SEQ_EXT_SPEAKER_OUTPUT "ext_speaker_output"
#define AUDIO_DEFAULT_SEQ_RECEIVER_OUTPUT "receiver_output"
#define AUDIO_DEFAULT_SEQ_BUILTIN_MIC "builtin_Mic_SingleMic"
#define AUDIO_DEFAULT_SEQ_BACK_MIC "builtin_Mic_BackMic"
#define AUDIO_DEFAULT_SEQ_HEADSET_MIC "headset_mic_input"
#define AUDIO_DEFAULT_SEQ_MIC1_TYPE_ACC "Mic1TypeACCMode"
#define AUDIO_DEFAULT_SEQ_MIC2_TYPE_ACC "Mic2TypeACCMode"
#define AUDIO_DEFAULT_SEQ_MIC3_TYPE_ACC "Mic3TypeACCMode"
#define AUDIO_DEFAULT_SEQ_MIC4_TYPE_ACC "Mic4TypeACCMode"

/* audio_devices_t mask the stock HAL returns from get_supported_devices()
 * (SPEC.md section 1.1). */
#define AUDIO_DEFAULT_SUPPORTED_DEVICES 0xca103cffu
#define AUDIO_DEFAULT_SUPPORTED_DEVICES_STR "0xca103cff"

/* Voice-wakeup mixer values the stock HAL writes at device open, even on
 * boards without a VOW node (SPEC.md section 3). */
#define AUDIO_DEFAULT_VOWCFG2_DATA 8738
#define AUDIO_DEFAULT_VOWCFG3_DATA 34663
#define AUDIO_DEFAULT_VOWCFG4_DATA 14

/* Modem speech enhancement mask and its default when the property is unset
 * (SPEC.md section 7). */
#define AUDIO_DEFAULT_SPEECH_ENH_MASK "0xffbf 0xffffff9e"

/* Uplink gain message parameter for the default NVRAM microphone table
 * (0x38 = 14 dB in 0.25 dB units, SPEC.md section 10). */
#define AUDIO_DEFAULT_SPEECH_MD_UL_GAIN 0x38

/* Bytes of the HAC record block the stock HAL sends (SPEC.md section 7); the
 * record itself is 650 bytes on the reference phone. */
#define AUDIO_DEFAULT_SPEECH_HAC_SEND_LEN 604

#endif /* MTKOSS_AUDIO_DEFAULTS_H */
