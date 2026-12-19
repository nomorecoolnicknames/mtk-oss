// SPDX-License-Identifier: Apache-2.0
//
// Platform defaults for the per-phone ccci.conf keys. A phone overrides a key
// only when its own value differs; components/ccci/CONFIG.md documents every
// key and how to find its value on a phone.
#ifndef MTKOSS_PLATFORM_MT6735_K318_CCCI_DEFAULTS_H
#define MTKOSS_PLATFORM_MT6735_K318_CCCI_DEFAULTS_H

/* gsm0710muxd logical channels, "dlci=dev-node" in pty creation order. */
#define CCCI_DEFAULT_MUX_CHANNELS                                           \
    "1=/dev/radio/pttycmd4 2=/dev/radio/pttynoti 3=/dev/radio/pttycmd1 "    \
    "4=/dev/radio/pttycmd2 5=/dev/radio/pttycmd3 26=/dev/radio/atci1 "      \
    "6=/dev/radio/ptty2cmd4 7=/dev/radio/ptty2noti 8=/dev/radio/ptty2cmd1 " \
    "9=/dev/radio/ptty2cmd2 10=/dev/radio/ptty2cmd3 27=/dev/radio/atci2"

/*
 * ccci_fsd modem DOS drive letters and their partition roots.  The stock
 * daemon's tables (.data 0x18280/0x18320/0x183c0 for MD1/MD2/MD3) give the
 * same five roots for every MD: Z: the NVRAM tree, X: /protect_f, Y:
 * /protect_s, W: the DSP firmware directory and V: the common NVRAM tree.
 * The drive letters come from its lookup at 0x7934 (cmp #0x5a, #0x58, #0x59,
 * #0x57, #0x56).  Only the roots ending in "/md" take the MD suffix.
 */
#define CCCI_DEFAULT_FSD_PARTITIONS                                                       \
    "Z:=/data/nvram/md X:=/protect_f/md Y:=/protect_s/md W:=/system/etc/firmware "        \
    "V:=/data/nvram/md_cmn"

/* Where the stock daemon looks for a DSP image the W: drive does not have. */
#define CCCI_DEFAULT_FSD_DSP_FALLBACK "/custom/etc/firmware"

/* Suffix appended to each partition root for MD index 0, 1, 2; '-' is empty. */
#define CCCI_DEFAULT_FSD_MD_SUFFIXES "- 2 3"

/* Directories created at start-up. */
#define CCCI_DEFAULT_FSD_STARTUP_DIRS "/data/nvram /data/nvram/md_cmn"

/* ccci_mdinit NVRAM records; -1 or empty disables the lookup. */
#define CCCI_DEFAULT_NVRAM_MD_TYPE_LID 19
#define CCCI_DEFAULT_NVRAM_SBP_PATH ""

#endif
