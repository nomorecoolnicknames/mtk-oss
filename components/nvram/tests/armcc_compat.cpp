// SPDX-License-Identifier: Apache-2.0
/* Test-only stubs for API 28 libutils symbols called by Android 11 headers.
 * The sysroot's libutils is older than the headers and may not export them
 * (the M5c Nougat libutils lacks sp_report_race; the CT07 one has it). */
#include <stdlib.h>
namespace android {
void sp_report_stack_pointer() {
    abort();
}
void sp_report_race() {
    abort();
}
}  // namespace android
