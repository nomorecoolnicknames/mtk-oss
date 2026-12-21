// SPDX-License-Identifier: Apache-2.0
/*
 * ALSA PCM device numbers and limits of the MT6735/MT6737 sound card
 * (4.9 kernel).  Every value cites the kernel file and line it comes from.
 *
 * Driver: sound/soc/mediatek/mt6735/ (old-architecture MT_SND_SOC_V3 build,
 * selected by CONFIG_MT_SND_SOC_V3=y, arch/arm64/configs/m5c_defconfig:2728;
 * see the "Old architecture" branch of sound/soc/mediatek/Makefile).
 */
#ifndef MTKOSS_AUDIO_PCM_H
#define MTKOSS_AUDIO_PCM_H

/* The card index is the one ALSA assigns to mt-snd-card; the name is at
 * mt_soc_machine.c:1173 and MODULE_ALIAS at :1235. */
#define AUDIO_PCM_CARD 0
#define AUDIO_PCM_CARD_NAME "mt-snd-card"

/* The PCM device number is the index into mt_soc_dai_common[]
 * (mt_soc_machine.c:893-1142): each link gets rtd->num = card->num_rtd++ in
 * array order (soc-core.c:585-586, links iterated at soc-core.c:1854,1868)
 * and snd_pcm_new() receives that number as the device number
 * (soc-core.c:1660, soc-pcm.c:2728).  Stream names come from
 * sound/soc/mediatek/mt6735/AudDrv_Def.h. */
enum audio_pcm_device {
    AUDIO_PCM_DL1 = 0,             /* MultiMedia1, mt_soc_machine.c:896; "MultiMedia1_PLayback", AudDrv_Def.h:328 */
    AUDIO_PCM_UL1 = 1,             /* MultiMedia2, :906; "MultiMedia1_Capture", AudDrv_Def.h:347 */
    AUDIO_PCM_VOICE_MD1 = 2,       /* Voice_MD1, :916; "Voice_MD1_PLayback", AudDrv_Def.h:331 */
    AUDIO_PCM_HDMI = 3,            /* HDMI_OUT, :926; "HMDI_PLayback", AudDrv_Def.h:337 */
    AUDIO_PCM_ULDLLOOPBACK = 4,    /* ULDLOOPBACK, :936; "ULDL_Loopback", AudDrv_Def.h:344 */
    AUDIO_PCM_I2S0 = 5,            /* I2S0OUTPUT, :946; "I2S0_PLayback", AudDrv_Def.h:338 */
    AUDIO_PCM_MRGRX = 6,           /* MRGRX, :956; "MRGRX_PLayback", AudDrv_Def.h:341 */
    AUDIO_PCM_MRGRX_CAPTURE = 7,   /* MRGRXCAPTURE, :966; "MRGRX_CAPTURE", AudDrv_Def.h:342 */
    AUDIO_PCM_I2S0_DL1 = 8,        /* I2S0DL1OUTPUT, :976; "I2S0DL1_PLayback", AudDrv_Def.h:339 */
    AUDIO_PCM_DL1_AWB = 9,         /* DL1AWBCAPTURE, :1002; "DL1_AWB_Record", AudDrv_Def.h:346 */
    AUDIO_PCM_VOICE_MD1_BT = 10,   /* Voice_MD1_BT, :1012; "Voice_MD1_BT_Playback", AudDrv_Def.h:333 */
    AUDIO_PCM_VOIP_BT_OUT = 11,    /* VOIP_CALL_BT_PLAYBACK, :1022; "VOIP_Call_BT_Playback", AudDrv_Def.h:335 */
    AUDIO_PCM_VOIP_BT_IN = 12,     /* VOIP_CALL_BT_CAPTURE, :1032; "VOIP_Call_BT_Capture", AudDrv_Def.h:336 */
    AUDIO_PCM_TDM_DEBUG = 13,      /* TDM_Debug_CAPTURE, :1042; "TDM_Debug_Record", AudDrv_Def.h:355 */
    AUDIO_PCM_FM_MRGTX = 14,       /* FM_MRG_TX, :1052; "FM_MRGTX_Playback", AudDrv_Def.h:354 */
    AUDIO_PCM_UL2 = 15,            /* MultiMedia3, :1062; "MultiMediaData2_Capture", AudDrv_Def.h:348 */
    AUDIO_PCM_I2S0_AWB = 16,       /* I2S0_AWB_CAPTURE, :1072; "I2S0AWB_Capture", AudDrv_Def.h:349 */
    AUDIO_PCM_VOICE_MD2 = 17,      /* Voice_MD2, :1083; "Voice_MD2_PLayback", AudDrv_Def.h:332 */
    AUDIO_PCM_ROUTING = 18,        /* PLATOFRM_CONTROL, :1093; "MultiMedia_Routing", AudDrv_Def.h:353 */
    AUDIO_PCM_VOICE_MD2_BT = 19,   /* Voice_MD2_BT, :1103; "Voice_MD2_BT_Playback", AudDrv_Def.h:334 */
    /* 3.18: 20 (HP_IMPEDANCE_Playback link).  unknown on k4.9: the 4.9
     * mt_soc_dai_common[] has no HP-impedance DAI link, so no PCM device is
     * created; only the mixer control "Audio HP ImpeDance Setting" survives
     * (mt_soc_codec_63xx.c:4482).  Would be settled by a 4.9 machine driver
     * that registers an HP-impedance link. */
    AUDIO_PCM_HP_IMPEDANCE = -1,
    AUDIO_PCM_FM_I2S = 20,         /* FM_I2S_RX_Playback, :1113; "FM_I2S_Playback", AudDrv_Def.h:359 (3.18: 21) */
    AUDIO_PCM_FM_I2S_CAPTURE = 21, /* FM_I2S_RX_Capture, :1123; "FM_I2S_Capture", AudDrv_Def.h:360 (3.18: 22) */
    /* 3.18: 23 (OFFLOAD_GDMA_Playback compress node).  unknown on k4.9: no
     * DAI link uses MT_SOC_OFFLOAD_GDMA_STREAM_NAME (defined but unused at
     * AudDrv_Def.h:361) and no cpu_dai in this build provides compress_new,
     * so no compress device is created.  Would be settled by a 4.9 link
     * with an offload-capable CPU DAI. */
    AUDIO_PCM_OFFLOAD = -1,
    AUDIO_PCM_DL2 = 22,            /* MultiMedia_DL2, :1133; "MultiMedia2_PLayback", AudDrv_Def.h:330 (3.18: 24) */
    AUDIO_PCM_DEVICE_MAX = 22,
};

/* The DEEP_BUFFER_DL_OUTPUT link that 3.18-style lists may expect between
 * I2S0DL1OUTPUT and DL1AWBCAPTURE is compiled out on this kernel
 * (#if 0 at mt_soc_machine.c:985-1000), so it creates no PCM device and
 * does not shift the numbers above. */

/* Per-link hardware limits.  SOC_NORMAL_USE_RATE_MIN/MAX, CHANNELS_MIN/MAX
 * and SOC_HIGH_USE_* are at mt_soc_pcm_common.h:189-202; the voice link
 * constrains the rate to soc_voice_supported_sample_rates = {8000,16000,32000}
 * (mt_soc_pcm_common.h:209-211, applied at mt_soc_pcm_voice_md1.c:96-98,
 * :160-161), the FM transmit link to soc_fm_supported_sample_rates =
 * {32000,44100,48000} (mt_soc_pcm_common.h:205-207, applied at
 * mt_soc_pcm_fmtx.c:296-298, :329).  DL1 uses the high-rate range
 * (mt_soc_pcm_dl1.c:155-157); UL1's hardware is high-rate
 * (mt_soc_pcm_capture.c:89-91) but open() constrains it to the 9-entry
 * normal list, max 48000 (mt_soc_pcm_capture.c:380-382, :397); I2S0DL1 uses
 * the high-rate range and the 13-entry high list
 * (mt_soc_pcm_dl1_i2s0Dl1.c:161-163, :327-329, :364). */
#define AUDIO_PCM_RATE_MIN 8000
#define AUDIO_PCM_RATE_MAX 192000
#define AUDIO_PCM_NORMAL_RATE_MAX 48000
#define AUDIO_PCM_CHANNELS_MIN 1
#define AUDIO_PCM_CHANNELS_MAX 2
#define AUDIO_PCM_VOICE_RATE_MIN 8000
#define AUDIO_PCM_VOICE_RATE_MAX 32000
/* The voice PCM link forces 16 kHz in both directions on open
 * (mt_soc_pcm_voice_md1.c:169, runtime->rate = 16000); the modem
 * sampling-rate message carries this rate. */
#define AUDIO_PCM_VOICE_RATE 16000
#define AUDIO_PCM_FM_RATE_MIN 32000
#define AUDIO_PCM_FM_RATE_MAX 48000
/* The rate the stock HAL opens the FM links at; a userspace choice, not a
 * kernel constant.  The kernel accepts only {32000,44100,48000} on the FM
 * transmit link (mt_soc_pcm_fmtx.c:296-298) and 44100 is the FM broadcast
 * rate, so 44100 is always a valid open. */
#define AUDIO_PCM_FM_RATE 44100
/* Capture rate the stock HAL asks for on MultiMedia1_Capture; a userspace
 * choice.  The kernel-side ceiling for this link is 48000
 * (mt_soc_pcm_capture.c:380-382, soc_normal_supported_sample_rates at
 * mt_soc_pcm_common.h:214-216), so 48000 is always a valid open. */
#define AUDIO_PCM_CAPTURE_RATE 48000

#endif /* MTKOSS_AUDIO_PCM_H */
