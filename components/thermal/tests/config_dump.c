// SPDX-License-Identifier: Apache-2.0
/*
 * Prints the run-time thermal configuration as C defines for mkfixture.py.
 * Compiling this with a chosen MTKOSS_CONFIG_DIR and running it under the
 * emulator proves the fixture values come through mtkoss_config_load("thermal")
 * and its platform defaults, not from a device header.
 */

#include <stdio.h>

#include "thermal_config.h"

static void print_string(const char* name, const char* value) {
    const unsigned char* p = (const unsigned char*)value;

    printf("#define %s \"", name);
    for (; *p; p++) {
        if (*p == '"' || *p == '\\')
            printf("\\%c", *p);
        else if (*p >= 0x20 && *p < 0x7f)
            putchar(*p);
        else
            printf("\\%03o", *p);
    }
    printf("\"\n");
}

int main(void) {
    struct thermal_config cfg;

    thermal_config_load(&cfg);
    print_string("THERMAL_CONFIG_WLAN_IFACE", cfg.wlan_iface);
    print_string("THERMAL_CONFIG_CCEMNI_IFACE", cfg.ccemni_iface);
    print_string("THERMAL_CONFIG_MDINFOEX_THRE", cfg.mdinfoex_thre);
    thermal_config_free(&cfg);
    return 0;
}
