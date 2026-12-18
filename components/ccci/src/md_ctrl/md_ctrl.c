// SPDX-License-Identifier: Apache-2.0
/*
 * md_ctrl - gate muxreport behind the vold encryption state.
 *
 * See SPEC.md, "md_ctrl".
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cutils/properties.h>
#include <log/log.h>

#include <ccci_framework.h>

#define TAG "md_ctrl"

/* logwrap.h: LOG_NONE 0, LOG_ALOG 1, LOG_KLOG 2, LOG_FILE 4 */
#define LOGWRAP_ALOG 1

/* Provided by logwrap_glue.cpp on Android 11, by the test harness in tests/. */
extern int android_fork_execvp_ext(int argc, char* argv[], int* status, int forward_signals,
                                   int log_target, int abbreviated, const char* file_path);

#define LOGI(...) __android_log_buf_print(LOG_ID_SYSTEM, ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define LOGE(...) __android_log_buf_print(LOG_ID_SYSTEM, ANDROID_LOG_ERROR, TAG, __VA_ARGS__)
#define LOGD(...) __android_log_buf_print(LOG_ID_SYSTEM, ANDROID_LOG_DEBUG, TAG, __VA_ARGS__)

static int run_muxreport(char* arg) {
    char* argv[2] = {(char*)CCCI_MUXREPORT_PATH, arg};
    int status = 0;

    return android_fork_execvp_ext(2, argv, &status, 0, LOGWRAP_ALOG, 0, NULL);
}

static void stop_modem(void) {
    LOGD("Use muxreport to stop modem\n");
    if (run_muxreport("3")) LOGE("stop md1 failed due to logwrap error");
    if (run_muxreport("7")) LOGE("stop md2 failed due to logwrap error");
}

static void start_modem(void) {
    LOGD("Just use muxreport to start modem\n");
    if (run_muxreport("4")) LOGE("start md1 failed due to logwrap error");
    if (run_muxreport("8")) LOGE("start md2 failed due to logwrap error");
}

static void usage(void) {
    fprintf(stderr, "%s\n%s\n", "usage: md_ctrl 0,   stop modem",
            "       md_ctrl 1,   start modem");
    exit(1);
}

int main(int argc, char** argv) {
    char crypto[PROP_VALUE_MAX];
    char decrypt[PROP_VALUE_MAX];
    char enctype[PROP_VALUE_MAX];

    if (argc != 2) usage();
    if ((unsigned char)(argv[1][0] - '0') > 1) usage();

    property_get(CCCI_PROP_RO_CRYPTO_STATE, crypto, "");
    property_get(CCCI_PROP_VOLD_DECRYPT, decrypt, "");
    property_get(CCCI_PROP_VOLD_ENCRYPTION_TYPE, enctype, "");
    LOGI(CCCI_PROP_RO_CRYPTO_STATE "=%s, " CCCI_PROP_VOLD_DECRYPT
                                   "=%s, " CCCI_PROP_VOLD_ENCRYPTION_TYPE "=%s, start/stop=%c",
         crypto, decrypt, enctype, argv[1][0]);

    if (!crypto[0]) {
        LOGI("this is first boot and will to encrypt. set " CCCI_PROP_VOLD_ENCRYPTION_TYPE
             " to " CCCI_ENCRYPTION_TYPE_DEFAULT);
        property_set(CCCI_PROP_VOLD_ENCRYPTION_TYPE, CCCI_ENCRYPTION_TYPE_DEFAULT);
        LOGE("ccci is waiting. No need to start/stop modem");
        return -1;
    }

    if (!strcmp(crypto, CCCI_CRYPTO_STATE_ENCRYPTED)) {
        if (!strcmp(decrypt, CCCI_VOLD_DECRYPT_MIN_FRAMEWORK)) {
            property_set(CCCI_PROP_VOLD_ENCRYPTION_TYPE, CCCI_ENCRYPTION_TYPE_NOT_DEFAULT);
            property_get(CCCI_PROP_VOLD_ENCRYPTION_TYPE, enctype, "");
        } else if (strcmp(enctype, CCCI_ENCRYPTION_TYPE_NOT_DEFAULT) &&
                   !strcmp(decrypt, CCCI_VOLD_DECRYPT_FRAMEWORK)) {
            property_set(CCCI_PROP_VOLD_ENCRYPTION_TYPE, CCCI_ENCRYPTION_TYPE_DEFAULT);
        }

        if (!strcmp(enctype, CCCI_ENCRYPTION_TYPE_NOT_DEFAULT)) {
            if (!strcmp(decrypt, CCCI_VOLD_DECRYPT_MIN_FRAMEWORK)) {
                LOGE("encryption.type is NOT default. ccci is waiting. No need to start/stop "
                     "modem");
                return -1;
            }
        } else if (!strcmp(enctype, CCCI_ENCRYPTION_TYPE_DEFAULT)) {
            LOGE("encryption.type is default. ccci is waiting. No need to start/stop modem");
            return -1;
        }
    }

    if (argv[1][0] == '0') stop_modem();
    if (argv[1][0] == '1') start_modem();

    return 0;
}
