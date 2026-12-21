// SPDX-License-Identifier: Apache-2.0
//
// Video encoder values shared by every phone of the MT6735 family on kernel 3.18. A phone
// only overrides them in venc.conf when it differs.

#ifndef MTKOSS_PLATFORM_VENC_DEFAULTS_H
#define MTKOSS_PLATFORM_VENC_DEFAULTS_H

// Where the stock video driver library may live, first match wins.
#define VENC_DEFAULT_RCPU_FILES \
    "/vendor/lib/libvcodecdrv.so /system/vendor/lib/libvcodecdrv.so /system/lib/libvcodecdrv.so"
// The exported RCPU image the stock driver copies for this chip family
// (libvcodecdrv.so dynsym, 16448 bytes; components/venc/SPEC.md 4b).
#define VENC_DEFAULT_RCPU_SYMBOL "ucH264RCPUCode_K2"
// VAL_CHIP_NAME_DENALI_1: what the stock GetChipVerAPI reports for this family
// (components/venc/SPEC.md section 2).
#define VENC_DEFAULT_CHIP_NAME 14

#endif
