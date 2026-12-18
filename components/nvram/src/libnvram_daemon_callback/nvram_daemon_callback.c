// SPDX-License-Identifier: Apache-2.0
/* libnvram_daemon_callback: the hook the daemon runs after its restore step. */
#include "nvram.h"
#include "nvram_log.h"

int my_callback(void) {
    NVRAM_LOGD("nvram daemon callback will run!!!");
    return 0;
}

int init_callback(void) {
    callback_for_nvram_daemon = my_callback;
    return 0;
}
