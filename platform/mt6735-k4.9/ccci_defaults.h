// SPDX-License-Identifier: Apache-2.0
//
// Platform defaults for the per-phone ccci.conf keys, MT6735 family,
// Linux 4.9 kernel line.
//
// Ported from the 3.18 platform header. These values are a USERSPACE
// contract, not kernel ABI: they describe what the stock userspace daemons
// (gsm0710muxd, ccci_fsd, ccci_mdinit) expect, and the kernel line does not
// change them. They therefore could not be "re-verified in kernel source"
// the way ioctl numbers can; each entry below states what it is, any
// kernel-adjacent cross-check that exists, and what would settle it on a
// specific 4.9 phone. The family-level evidence for these defaults lives in
// components/ccci/CONFIG.md and components/ccci/SPEC.md; a phone overrides
// a key in its own ccci.conf only when its value differs.
//
// Kernel files cross-cited (4.9 tree, built driver is eccci1/ per
// drivers/misc/mediatek/Makefile:103-107):
//   drivers/misc/mediatek/eccci1/port_cfg.c            ttyC0 / ccci_fs ports
//   drivers/misc/mediatek/include/mt-plat/mtk_ccci_common.h  firmware paths
#ifndef MTKOSS_PLATFORM_MT6735_K49_CCCI_DEFAULTS_H
#define MTKOSS_PLATFORM_MT6735_K49_CCCI_DEFAULTS_H

/* gsm0710muxd logical channels, "dlci=dev-node" in pty creation order.
 * Userspace daemon contract: the mux daemon opens the kernel's CCCI serial
 * port /dev/ttyC0 (drivers/misc/mediatek/eccci1/port_cfg.c:47) and creates
 * the /dev/radio/pty* nodes itself; the DLCI table is not in the kernel.
 * Value carried over from the 3.18 family default; would be settled on a
 * specific 4.9 phone by its stock gsm0710muxd channel table (the DLC
 * numbers rild opens). */
#define CCCI_DEFAULT_MUX_CHANNELS                                           \
    "1=/dev/radio/pttycmd4 2=/dev/radio/pttynoti 3=/dev/radio/pttycmd1 "    \
    "4=/dev/radio/pttycmd2 5=/dev/radio/pttycmd3 26=/dev/radio/atci1 "      \
    "6=/dev/radio/ptty2cmd4 7=/dev/radio/ptty2noti 8=/dev/radio/ptty2cmd1 " \
    "9=/dev/radio/ptty2cmd2 10=/dev/radio/ptty2cmd3 27=/dev/radio/atci2"

/*
 * ccci_fsd modem DOS drive letters and their partition roots. Userspace
 * daemon contract: ccci_fsd serves the modem's file requests arriving on
 * the kernel's /dev/ccci_fs port (drivers/misc/mediatek/eccci1/port_cfg.c:48)
 * and maps the drive letters itself; the kernel never sees them. The five
 * roots are the same for every MD: Z: the NVRAM tree, X: /protect_f, Y:
 * /protect_s, W: the DSP firmware directory and V: the common NVRAM tree;
 * only the roots ending in "/md" take the MD suffix. Value carried over
 * from the 3.18 family default; would be settled on a specific 4.9 phone by
 * its fstab/init scripts and stock ccci_fsd drive table.
 * Kernel-adjacent cross-checks: the W: root corresponds to the kernel's
 * CONFIG_MODEM_FIRMWARE_PATH "/etc/firmware/"
 * (drivers/misc/mediatek/include/mt-plat/mtk_ccci_common.h:70) and the
 * DSP fallback below to CONFIG_MODEM_FIRMWARE_CIP_PATH (:71).
 */
#define CCCI_DEFAULT_FSD_PARTITIONS                                                       \
    "Z:=/data/nvram/md X:=/protect_f/md Y:=/protect_s/md W:=/system/etc/firmware "        \
    "V:=/data/nvram/md_cmn"

/* Where the stock daemon looks for a DSP image the W: drive does not have.
 * Matches the kernel's CONFIG_MODEM_FIRMWARE_CIP_PATH
 * (drivers/misc/mediatek/include/mt-plat/mtk_ccci_common.h:71), which is
 * where the kernel itself looks for CIP firmware. */
#define CCCI_DEFAULT_FSD_DSP_FALLBACK "/custom/etc/firmware"

/* Suffix appended to each partition root for MD index 0, 1, 2; '-' is empty.
 * Userspace daemon contract (stock ccci_fsd has three modem slots); would be
 * settled on a specific 4.9 phone by its NVRAM directory names. */
#define CCCI_DEFAULT_FSD_MD_SUFFIXES "- 2 3"

/* Directories created at start-up. Userspace daemon contract; would be
 * settled on a specific 4.9 phone by its /data/nvram layout and init
 * scripts. */
#define CCCI_DEFAULT_FSD_STARTUP_DIRS "/data/nvram /data/nvram/md_cmn"

/* ccci_mdinit NVRAM records; -1 or empty disables the lookup.
 * Userspace contract: the record is read through the userspace libnvram
 * (NVM_GetFileDesc) and the value is sent to the kernel with
 * CCCI_IOC_RELOAD_MD_TYPE; the kernel never reads the record itself, so
 * there is no kernel citation. Would be settled on a specific 4.9 phone by
 * its NVRAM record table (on this family MD_Type lives under
 * /data/nvram/APCFG/APRDCL/). */
#define CCCI_DEFAULT_NVRAM_MD_TYPE_LID 19
#define CCCI_DEFAULT_NVRAM_SBP_PATH ""

#endif
