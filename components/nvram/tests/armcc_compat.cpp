// SPDX-License-Identifier: Apache-2.0
/* Test-only stub for an API 28 libutils symbol called by Android 11 headers. */
#include <stdlib.h>
namespace android {
void sp_report_stack_pointer() {
    abort();
}
}  // namespace android
