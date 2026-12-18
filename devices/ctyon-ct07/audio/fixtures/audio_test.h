// SPDX-License-Identifier: Apache-2.0
/*
 * Properties served by the emulated property service in the audio tests.
 * The reference phone sets none of the persist.af.* keys, so their defaults
 * are what the HAL sees (SPEC.md section 2.3).
 */
#ifndef MTKOSS_AUDIO_DEVICE_TEST_H
#define MTKOSS_AUDIO_DEVICE_TEST_H

struct audio_test_prop {
    const char* key;
    const char* value;
};

static const struct audio_test_prop audio_test_props[] __attribute__((unused)) = {
        {"ro.hardware", "mt6735"}, {"ro.board.platform", "mt6737t"},
        {"ro.arch", "mt6735"},     {"ro.crypto.state", "unencrypted"},
        {"vold.decrypt", ""},      {"service.nvram_init", "Ready"},
};

#endif /* MTKOSS_AUDIO_DEVICE_TEST_H */
