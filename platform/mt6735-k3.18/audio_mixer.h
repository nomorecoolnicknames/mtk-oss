// SPDX-License-Identifier: Apache-2.0
/*
 * ALSA mixer controls the audio HAL writes on MT6735/MT6737 with a 3.18
 * kernel.  Names, types and enum strings come from
 * sound/soc/mediatek/mt_soc_audio_v3; every value cites its kernel line.
 */
#ifndef MTKOSS_AUDIO_MIXER_H
#define MTKOSS_AUDIO_MIXER_H

/* Output switches, enum {Off, On}: amp_function at mt_soc_codec_63xx.c:2494,
 * registrations at :2726-2739 (Audio_DL_Enum at :2709-2723). */
#define AUDIO_CTL_AMP_R_SWITCH "Audio_Amp_R_Switch"
#define AUDIO_CTL_AMP_L_SWITCH "Audio_Amp_L_Switch"
#define AUDIO_CTL_VOICE_AMP_SWITCH "Voice_Amp_Switch"
#define AUDIO_CTL_SPEAKER_AMP_SWITCH "Speaker_Amp_Switch"
#define AUDIO_CTL_HEADSET_SPEAKER_AMP_SWITCH "Headset_Speaker_Amp_Switch"
#define AUDIO_CTL_EXT_SPEAKER_AMP_SWITCH "Ext_Speaker_Amp_Switch"
#define AUDIO_CTL_AUD_CLK_BUF_SWITCH "AUD_CLK_BUF_Switch"

/* Input switches, enum {Off, On}: ADC_function at mt_soc_codec_63xx.c:3489,
 * registrations at :4458-4459 (Audio_UL_Enum at :3508-3534). */
#define AUDIO_CTL_ADC_1_SWITCH "Audio_ADC_1_Switch"
#define AUDIO_CTL_ADC_2_SWITCH "Audio_ADC_2_Switch"

/* Headphone DC-offset integer controls: SOC_SINGLE_EXT registrations at
 * mt_soc_pcm_routing.c:851-854 (max 0x20000). */
#define AUDIO_CTL_HPL_OFFSET "Audio HPL Offset"
#define AUDIO_CTL_HPR_OFFSET "Audio HPR Offset"

/* Voice-wakeup integer controls: mt_soc_codec_63xx.c:4502-4507
 * (SOC_SINGLE_EXT max 0x80000). */
#define AUDIO_CTL_VOWCFG2_DATA "Audio VOWCFG2 Data"
#define AUDIO_CTL_VOWCFG3_DATA "Audio VOWCFG3 Data"
#define AUDIO_CTL_VOWCFG4_DATA "Audio VOWCFG4 Data"

/* Audio IRQ period integer control: mt_soc_pcm_routing.c:847-848 (max 65536). */
#define AUDIO_CTL_IRQ1_CNT "Audio IRQ1 CNT"

/* Low-jitter output switch, enum {Off, On}: I2S0dl1_HD_output at
 * mt_soc_pcm_dl1_i2s0Dl1.c:82 and registration at :118. */
#define AUDIO_CTL_I2S0DL1_HD_SWITCH "Audio_I2S0dl1_hd_Switch"

/* Voice PCM enable switch, enum {Off, On}: speech_md_usage at
 * mt_soc_pcm_voice_md1.c:119 and registration at :144. */
#define AUDIO_CTL_SPEECH_MD_USAGE "Speech_MD_USAGE"

/* Microphone bias modes, first two of Audio_AnalogMic_Mode at
 * mt_soc_codec_63xx.c:3496-3497, registered at :4480-4482. */
#define AUDIO_CTL_MIC1_MODE_SELECT "Audio_MIC1_Mode_Select"
#define AUDIO_CTL_MIC2_MODE_SELECT "Audio_MIC2_Mode_Select"
#define AUDIO_MIC_MODE_DCC "DCCMODE"
#define AUDIO_MIC_MODE_DCCECM "DCCECMSINGLEMODE"

/* Shared output/input enum strings: amp_function and aud_clk_buf_function at
 * mt_soc_codec_63xx.c:2494-2495, ADC_function at :3489. */
#define AUDIO_ENUM_OFF "Off"
#define AUDIO_ENUM_ON "On"

/* Downlink PGA controls, enum of 20 steps DAC_DL_PGA_Headset_GAIN /
 * DAC_DL_PGA_Handset_GAIN / DAC_DL_PGA_Speaker_GAIN at
 * mt_soc_codec_63xx.c:2498-2511, registered at :2732-2736. */
#define AUDIO_CTL_HEADSET_PGAL_GAIN "Headset_PGAL_GAIN"
#define AUDIO_CTL_HEADSET_PGAR_GAIN "Headset_PGAR_GAIN"
#define AUDIO_CTL_HANDSET_PGA_GAIN "Handset_PGA_GAIN"
#define AUDIO_CTL_LINEOUT_PGAL_GAIN "Lineout_PGAL_GAIN"
#define AUDIO_CTL_LINEOUT_PGAR_GAIN "Lineout_PGAR_GAIN"

/* Speaker PGA, enum speaker_PGA_function at mt_soc_codec_63xx.c:2332-2334,
 * registered at :2439 under CONFIG_MTK_SPEAKER (off on the reference phone,
 * arm64 defconfig:359). */
#define AUDIO_CTL_SPEAKER_PGA_GAIN "Audio_Speaker_PGA_gain"

/* ADC PGA controls, enum ADC_UL_PGA_GAIN at mt_soc_codec_63xx.c:3493,
 * registered at :4468-4471. */
#define AUDIO_CTL_PGA1_SETTING "Audio_PGA1_Setting"
#define AUDIO_CTL_PGA2_SETTING "Audio_PGA2_Setting"
#define AUDIO_CTL_PGA3_SETTING "Audio_PGA3_Setting"
#define AUDIO_CTL_PGA4_SETTING "Audio_PGA4_Setting"

/* Kernel enum strings, identical for the headset/handset/line-out tables
 * (mt_soc_codec_63xx.c:2498-2511). */
static const char* const audio_dac_pga[] __attribute__((unused)) = {
        "8Db",  "7Db",  "6Db",  "5Db",  "4Db",  "3Db",  "2Db",  "1Db",  "0Db",   "-1Db",
        "-2Db", "-3Db", "-4Db", "-5Db", "-6Db", "-7Db", "-8Db", "-9Db", "-10Db", "-40Db",
};

/* Speaker PGA table (mt_soc_codec_63xx.c:2332-2334); selected reversed. */
static const char* const audio_spk_pga[] __attribute__((unused)) = {
        "MUTE", "0Db",  "4Db",  "5Db",  "6Db",  "7Db",  "8Db",  "9Db",
        "10Db", "11Db", "12Db", "13Db", "14Db", "15Db", "16Db", "17Db",
};

/* ADC PGA table (mt_soc_codec_63xx.c:3493). */
static const char* const audio_adc_pga[] __attribute__((unused)) = {
        "0Db", "6Db", "12Db", "18Db", "24Db", "30Db",
};

#endif /* MTKOSS_AUDIO_MIXER_H */
