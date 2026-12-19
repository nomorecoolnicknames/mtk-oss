// SPDX-License-Identifier: Apache-2.0
/*
 * ALSA PCM device numbers and limits of the MT6735/MT6737 sound card
 * (3.18 kernel).  Every value cites the kernel file and line it comes from.
 */
#ifndef MTKOSS_AUDIO_PCM_H
#define MTKOSS_AUDIO_PCM_H

/* The card index is the one ALSA assigns to mt-snd-card; the name is at
 * mt_soc_machine.c:1133 and MODULE_ALIAS at :1195. */
#define AUDIO_PCM_CARD 0
#define AUDIO_PCM_CARD_NAME "mt-snd-card"

/* The PCM device number is the index into mt_soc_dai_common[]
 * (mt_soc_machine.c:848-1102), because snd_pcm_new() receives the link index
 * as its device number (soc-pcm.c:2507).  Stream names come from
 * AudDrv_Def.h:297-331. */
enum audio_pcm_device {
    AUDIO_PCM_DL1 = 0,             /* MultiMedia1_PLayback, AudDrv_Def.h:298 */
    AUDIO_PCM_UL1 = 1,             /* MultiMedia1_Capture, AudDrv_Def.h:316 */
    AUDIO_PCM_VOICE_MD1 = 2,       /* Voice_MD1_PLayback, AudDrv_Def.h:301 */
    AUDIO_PCM_HDMI = 3,            /* HMDI_PLayback, AudDrv_Def.h:307 */
    AUDIO_PCM_ULDLLOOPBACK = 4,    /* ULDL_Loopback, AudDrv_Def.h:313 */
    AUDIO_PCM_I2S0 = 5,            /* I2S0_PLayback, AudDrv_Def.h:308 */
    AUDIO_PCM_MRGRX = 6,           /* MRGRX_PLayback, AudDrv_Def.h:310 */
    AUDIO_PCM_MRGRX_CAPTURE = 7,   /* MRGRX_CAPTURE, AudDrv_Def.h:311 */
    AUDIO_PCM_I2S0_DL1 = 8,        /* I2S0DL1_PLayback, AudDrv_Def.h:309 */
    AUDIO_PCM_DL1_AWB = 9,         /* DL1_AWB_Record, AudDrv_Def.h:315 */
    AUDIO_PCM_VOICE_MD1_BT = 10,   /* Voice_MD1_BT_Playback, AudDrv_Def.h:303 */
    AUDIO_PCM_VOIP_BT_OUT = 11,    /* VOIP_Call_BT_Playback, AudDrv_Def.h:305 */
    AUDIO_PCM_VOIP_BT_IN = 12,     /* VOIP_Call_BT_Capture, AudDrv_Def.h:306 */
    AUDIO_PCM_TDM_DEBUG = 13,      /* TDM_Debug_Record, AudDrv_Def.h:325 */
    AUDIO_PCM_FM_MRGTX = 14,       /* FM_MRGTX_Playback, AudDrv_Def.h:324 */
    AUDIO_PCM_UL2 = 15,            /* MultiMediaData2_Capture, AudDrv_Def.h:317 */
    AUDIO_PCM_I2S0_AWB = 16,       /* I2S0AWB_Capture, AudDrv_Def.h:318 */
    AUDIO_PCM_VOICE_MD2 = 17,      /* Voice_MD2_PLayback, AudDrv_Def.h:302 */
    AUDIO_PCM_ROUTING = 18,        /* MultiMedia_Routing, AudDrv_Def.h:322 */
    AUDIO_PCM_VOICE_MD2_BT = 19,   /* Voice_MD2_BT_Playback, AudDrv_Def.h:304 */
    AUDIO_PCM_HP_IMPEDANCE = 20,   /* HP_IMPEDANCE_Playback, AudDrv_Def.h:324 */
    AUDIO_PCM_FM_I2S = 21,         /* FM_I2S_Playback, AudDrv_Def.h:329 */
    AUDIO_PCM_FM_I2S_CAPTURE = 22, /* FM_I2S_Capture, AudDrv_Def.h:330 */
    AUDIO_PCM_OFFLOAD = 23,        /* OFFLOAD_GDMA_Playback, compress node */
    AUDIO_PCM_DL2 = 24,            /* MultiMedia2_PLayback, AudDrv_Def.h:300 */
    AUDIO_PCM_DEVICE_MAX = 24,
};

/* Per-link hardware limits.  SOC_NORMAL_USE_RATE_MIN/MAX, CHANNELS_MIN/MAX
 * and SOC_HIGH_USE_* are at mt_soc_pcm_common.h:175-189; the voice link
 * constrains the rate to soc_voice_supported_sample_rates = {8000,16000,32000}
 * (mt_soc_pcm_common.h:196-198, applied at mt_soc_pcm_voice_md1.c:94-98,
 * :161), the FM transmit link to soc_fm_supported_sample_rates =
 * {32000,44100,48000} (mt_soc_pcm_common.h:192-194, applied at
 * mt_soc_pcm_fmtx.c:294-298, :327).  I2S0DL1 and UL1 use the high-rate range
 * (mt_soc_pcm_dl1_i2s0Dl1.c:122-136, mt_soc_pcm_capture.c:87-95). */
#define AUDIO_PCM_RATE_MIN 8000
#define AUDIO_PCM_RATE_MAX 192000
#define AUDIO_PCM_NORMAL_RATE_MAX 48000
#define AUDIO_PCM_CHANNELS_MIN 1
#define AUDIO_PCM_CHANNELS_MAX 2
#define AUDIO_PCM_VOICE_RATE_MIN 8000
#define AUDIO_PCM_VOICE_RATE_MAX 32000
/* The voice PCM link forces 16 kHz in both directions on open
 * (mt_soc_pcm_voice_md1.c:176,179); the modem sampling-rate message carries
 * this rate. */
#define AUDIO_PCM_VOICE_RATE 16000
#define AUDIO_PCM_FM_RATE_MIN 32000
#define AUDIO_PCM_FM_RATE_MAX 48000
/* The rate the stock HAL opens the FM links at, whatever the client asked for
 * (`PCM open card=0 device=14 dir=out rate=44100`, device 22 likewise,
 * NOTES-playback.md section 10); the FM transmit link accepts only
 * {32000,44100,48000} and 44100 is the FM broadcast rate. */
#define AUDIO_PCM_FM_RATE 44100
/* Capture is always opened here, stereo, and resampled for the client: the
 * stock HAL asks for 48000 Hz on MultiMedia1_Capture (SPEC.md section 4.2). */
#define AUDIO_PCM_CAPTURE_RATE 48000

#endif /* MTKOSS_AUDIO_PCM_H */
