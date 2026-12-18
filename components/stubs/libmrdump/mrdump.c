// SPDX-License-Identifier: Apache-2.0
/*
 * libmrdump: stub of MediaTek's kernel panic dump client.
 *
 * Only libaed imports mrdump_status_get() and mrdump_status_clear(); the
 * stock library reads the MRDUMP kernel interface (SPEC.md section 3). The
 * replacement answers "no dump recorded" and "nothing to clear" and opens
 * nothing. The symbols stay exported so a stock libaed can still be dropped
 * in beside it.
 */
#include "stubs_kernel.h"

int mrdump_status_get(void) {
    return 0;
}

int mrdump_status_clear(void) {
    return 0;
}
