// SPDX-License-Identifier: Apache-2.0
/*
 * MediaTek audio-framework userspace ABI shared by the MT6735/MT6737 family.
 * These are strings from the stock HAL's rodata and the audio_device.xml
 * format, not kernel values; no kernel file:line citation exists for them in
 * the 4.9 tree either.  They are carried over unchanged from the
 * mt6735-k3.18 platform directory and are listed as not kernel-verifiable in
 * the k4.9 survey report.
 */
#ifndef MTKOSS_AUDIO_FRAMEWORK_H
#define MTKOSS_AUDIO_FRAMEWORK_H

/* audio_device.xml sequence keys (userspace XML format):
 * <path name="..." value="..."> and the value each sequence is applied with. */
#define AUDIO_FRAMEWORK_XML_TURNON "turnon"
#define AUDIO_FRAMEWORK_XML_TURNOFF "turnoff"
#define AUDIO_FRAMEWORK_XML_SETTING "setting"

/* Persist property carrying the modem speech-enhancement mask; a userspace
 * property name, not a kernel interface. */
#define AUDIO_FRAMEWORK_PROP_SPEECH_ENH_MASK "persist.af.modem.sph_enh_mask"

#endif /* MTKOSS_AUDIO_FRAMEWORK_H */
