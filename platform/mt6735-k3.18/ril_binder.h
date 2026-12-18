// SPDX-License-Identifier: Apache-2.0
/*
 * Kernel ABI for the binder device node the RIL process opens during libbinder
 * initialisation. Line references are to that kernel tree.
 */
#ifndef MTKOSS_PLATFORM_MT6735_K318_RIL_BINDER_H
#define MTKOSS_PLATFORM_MT6735_K318_RIL_BINDER_H

#include <stdint.h>
#include <sys/ioctl.h>

/* drivers/staging/android/uapi/binder.h:230-233 defines struct
 * binder_version; Android 11 also has hwbinder and vndbinder under /dev. */
#define RIL_BINDER_DEV "/dev/binder"
#define RIL_BINDER_HW_DEV "/dev/hwbinder"
#define RIL_BINDER_VND_DEV "/dev/vndbinder"

/* drivers/staging/android/uapi/binder.h:236-241, :262: BINDER_VERSION is
 * _IOWR('b', 9, struct binder_version) and an LP64 kernel speaks protocol 8. */
struct ril_binder_version {
    int32_t protocol_version;
};
#define RIL_BINDER_VERSION_IOCTL _IOWR('b', 9, struct ril_binder_version)
#define RIL_BINDER_PROTOCOL_VERSION 8

#endif /* MTKOSS_PLATFORM_MT6735_K318_RIL_BINDER_H */
