// SPDX-License-Identifier: Apache-2.0
/* Logging for the NVRAM stack: tag "NVRAM" at DEBUG, as the stock binaries do. */
#ifndef NVRAM_LOG_H
#define NVRAM_LOG_H

#include <android/log.h>

#ifndef NVRAM_TAG
#define NVRAM_TAG "NVRAM"
#endif

#define NVRAM_LOGD(...) __android_log_print(ANDROID_LOG_DEBUG, NVRAM_TAG, __VA_ARGS__)

#endif /* NVRAM_LOG_H */
