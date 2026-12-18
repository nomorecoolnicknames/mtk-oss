// SPDX-License-Identifier: Apache-2.0
/*
 * MediaTek audio-framework userspace ABI shared by the MT6735/MT6737 family.
 * These are strings from the stock HAL's rodata and the audio_device.xml
 * format, not kernel values; SPEC.md sections 2.2, 2.3 and 5 have the evidence.
 */
#ifndef MTKOSS_AUDIO_FRAMEWORK_H
#define MTKOSS_AUDIO_FRAMEWORK_H

/* audio_device.xml sequence keys (SPEC.md section 2.2, section 5):
 * <path name="..." value="..."> and the value each sequence is applied with. */
#define AUDIO_FRAMEWORK_XML_TURNON "turnon"
#define AUDIO_FRAMEWORK_XML_TURNOFF "turnoff"
#define AUDIO_FRAMEWORK_XML_SETTING "setting"

/* Persist property carrying the modem speech-enhancement mask; the stock HAL's
 * property table and log line name it (SPEC.md sections 2.3 and 7). */
#define AUDIO_FRAMEWORK_PROP_SPEECH_ENH_MASK "persist.af.modem.sph_enh_mask"

#endif /* MTKOSS_AUDIO_FRAMEWORK_H */
