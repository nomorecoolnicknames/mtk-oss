// SPDX-License-Identifier: Apache-2.0
// Android 11 declares logwrap_fork_execvp() without C linkage, so md_ctrl.c cannot call it
// directly. This keeps the old android_fork_execvp_ext() entry point for it.
#include <logwrap/logwrap.h>

extern "C" int android_fork_execvp_ext(int argc, char* argv[], int* status, int forward_signals,
                                       int log_target, int abbreviated, const char* file_path) {
    return logwrap_fork_execvp(argc, argv, status, forward_signals != 0, log_target,
                               abbreviated != 0, file_path);
}
