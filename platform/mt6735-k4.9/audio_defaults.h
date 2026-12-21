// SPDX-License-Identifier: Apache-2.0
/*
 * Platform defaults for the audio HAL's run-time configuration on
 * MT6735/MT6737 with a 4.9 kernel.  A phone overrides a key in
 * /vendor/etc/mtkoss/audio.conf; components/audio/CONFIG.md documents every
 * key, type and how to find its value.
 *
 * NOTE: every value in this header is a userspace constant (stock HAL
 * rodata, audio_device.xml content, persist properties).  None of them has a
 * counterpart in the 4.9 kernel source, so no kernel file:line citation
 * exists; the values are carried over unchanged from the mt6735-k3.18
 * platform directory, where they were evidenced outside the kernel tree.
 * They are listed as not kernel-verifiable in the k4.9 survey report.
 */
#ifndef MTKOSS_AUDIO_DEFAULTS_H
#define MTKOSS_AUDIO_DEFAULTS_H

/* Stock analog-switch database (userspace file, not a kernel interface). */
#define AUDIO_DEFAULT_XML_PATH "/system/etc/audio_device.xml"

/* Sequence names in the standard MTK audio_device.xml applied by the stock
 * Open*Path()/setMicType() functions (userspace XML content). */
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
 * (userspace HAL constant). */
#define AUDIO_DEFAULT_SUPPORTED_DEVICES 0xca103cffu
#define AUDIO_DEFAULT_SUPPORTED_DEVICES_STR "0xca103cff"

/* Voice-wakeup mixer values the stock HAL writes at device open, even on
 * boards without a VOW node (userspace HAL constants; the kernel side only
 * provides the "Audio VOWCFG2/3/4 Data" controls, mt_soc_codec_63xx.c:4531-4536,
 * not these defaults). */
#define AUDIO_DEFAULT_VOWCFG2_DATA 8738
#define AUDIO_DEFAULT_VOWCFG3_DATA 34663
#define AUDIO_DEFAULT_VOWCFG4_DATA 14

/* Modem speech enhancement mask and its default when the property is unset
 * (userspace HAL constant). */
#define AUDIO_DEFAULT_SPEECH_ENH_MASK "0xffbf 0xffffff9e"

/* Uplink gain message parameter for the default NVRAM microphone table
 * (0x38 = 14 dB in 0.25 dB units; userspace HAL/NVRAM constant). */
#define AUDIO_DEFAULT_SPEECH_MD_UL_GAIN 0x38

/* Bytes of the HAC record block the stock HAL sends (userspace HAL
 * constant). */
#define AUDIO_DEFAULT_SPEECH_HAC_SEND_LEN 604

#endif /* MTKOSS_AUDIO_DEFAULTS_H */
