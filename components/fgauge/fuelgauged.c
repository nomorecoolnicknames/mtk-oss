// SPDX-License-Identifier: Apache-2.0
/*
 * fuelgauged for MediaTek MT6735/MT6737 boards whose kernel has no HAFG_20
 * fuel-gauge driver.
 *
 * The stock daemon loads the system fuel-gauge library and calls
 * libfgauge_setup(), which opens a netlink socket for FGAUGE_NETLINK_PROTOCOL
 * and waits for the kernel's HAFG_20 gauge.  Without CONFIG_MTK_HAFG_20 the
 * socket fails and the wait never ends (SPEC.md §3), while the kernel's own
 * gauge publishes capacity (SPEC.md §4).  This replacement logs that and exits
 * 0 without touching any device.
 */

#include <android/log.h>

#include "fgauge_kernel.h"
#include "mtkoss_config.h"

#define LOG_TAG "MTK_FG"

int main(void) {
    struct mtkoss_config* cfg = mtkoss_config_load("fgauge");
    int has_netlink =
        mtkoss_config_bool(cfg, "has_netlink_fgd", FGAUGE_DEFAULT_HAS_NETLINK_FGD);
    int has_attrs =
        mtkoss_config_bool(cfg, "has_daemon_attrs", FGAUGE_DEFAULT_HAS_DAEMON_ATTRS);
    /* The replacement never touches /dev/kmsg, but the key is part of the
     * phone description (and the test fixture), so parse it as well. */
    (void)mtkoss_config_bool(cfg, "kmsg_writable", FGAUGE_DEFAULT_KMSG_WRITABLE);
    mtkoss_config_free(cfg);

    if (has_netlink || has_attrs) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                            "fuelgauged: kernel has the HAFG_20 fuel-gauge interface "
                            "(netlink protocol %d); refusing the no-op replacement\n",
                            FGAUGE_NETLINK_PROTOCOL);
        return 1;
    }

    __android_log_print(ANDROID_LOG_INFO, LOG_TAG,
                        "fuelgauged: kernel has no netlink protocol %d fuel-gauge socket; "
                        "the kernel battery gauge owns capacity\n",
                        FGAUGE_NETLINK_PROTOCOL);
    return 0;
}
