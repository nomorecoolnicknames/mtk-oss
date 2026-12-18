// SPDX-License-Identifier: Apache-2.0
/*
 * Differential harness for the lights HAL.
 *
 *   harness <module.so> <fixture>
 *
 * dlopen()s the module, checks the hw_module_t fields, opens every light id
 * (including two that do not exist) and replays a fixed list of set_light()
 * calls.  Everything the module does to sysfs, every log line it emits and
 * every return value it produces is recorded, so two runs - stock blob and
 * replacement - can be diffed line by line.
 *
 * The sysfs side is virtualised by sysfs_sim.so (LD_PRELOAD), which writes the
 * OPEN/WRITE/CLOSE/ACCESS/NANOSLEEP/LOG/FILE events to $LEDSIM_TRACE.
 * Return values go to stdout.
 */

#include <dlfcn.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <hardware/hardware.h>
#include <hardware/lights.h>

struct test_state {
    const char* what;
    unsigned int color;
    int flash_mode;
    unsigned int on_ms;
    unsigned int off_ms;
};

static const struct test_state states[] = {
        /* backlight: pure RGB weighting */
        {"backlight black", 0x00000000, LIGHT_FLASH_NONE, 0, 0},
        {"backlight blue", 0x000000ff, LIGHT_FLASH_NONE, 0, 0},
        {"backlight white", 0x00ffffff, LIGHT_FLASH_NONE, 0, 0},
        {"backlight red", 0x00ff0000, LIGHT_FLASH_NONE, 0, 0},
        {"backlight green", 0x0000ff00, LIGHT_FLASH_NONE, 0, 0},
        {"backlight mixed", 0x00abcdef, LIGHT_FLASH_NONE, 0, 0},
        {"backlight alpha only", 0xff000000, LIGHT_FLASH_NONE, 0, 0},
        /* backlight must ignore flashMode */
        {"backlight timed", 0x00808080, LIGHT_FLASH_TIMED, 500, 500},
        /* keyboard / buttons: on-off only */
        {"keyboard off", 0x00000000, LIGHT_FLASH_NONE, 0, 0},
        {"keyboard on", 0xffffffff, LIGHT_FLASH_NONE, 0, 0},
        {"keyboard alpha 0 rgb", 0x00ff0000, LIGHT_FLASH_NONE, 0, 0},
        {"buttons off", 0x00000000, LIGHT_FLASH_NONE, 0, 0},
        {"buttons on", 0xffffffff, LIGHT_FLASH_NONE, 0, 0},
        /* battery / notification / attention */
        {"battery off", 0x00000000, LIGHT_FLASH_NONE, 0, 0},
        {"battery red steady", 0xffff0000, LIGHT_FLASH_NONE, 0, 0},
        {"battery red timed", 0xffff0000, LIGHT_FLASH_TIMED, 400, 600},
        {"notification off", 0x00000000, LIGHT_FLASH_NONE, 0, 0},
        {"notification green", 0xff00ff00, LIGHT_FLASH_TIMED, 300, 700},
        {"notification green again", 0xff00ff00, LIGHT_FLASH_TIMED, 300, 700},
        {"notification blue hw", 0xff0000ff, LIGHT_FLASH_HARDWARE, 250, 0},
        {"notification blue none", 0xff0000ff, LIGHT_FLASH_NONE, 0, 0},
        {"notification alpha 0", 0x00ff0000, LIGHT_FLASH_TIMED, 100, 100},
        {"attention ms=7", 0xff00ff00, LIGHT_FLASH_HARDWARE, 7, 0},
        {"attention ms=7 off", 0xff00ff00, LIGHT_FLASH_NONE, 0, 0},
        {"attention ms=1", 0xff00ff00, LIGHT_FLASH_TIMED, 1, 1},
        {"attention ms=0", 0xff00ff00, LIGHT_FLASH_NONE, 0, 0},
        /* backlight last, so the trackball helper sees a non-zero level */
        {"backlight final", 0x00808040, LIGHT_FLASH_NONE, 0, 0},
};

static const char* ids[] = {
        "backlight",
        "keyboard",
        "buttons",
        "battery",
        "notifications",
        "attention",
        /* rejected with -EINVAL by the stock module and by the replacement */
        "bluetooth",
        "wifi",
        "",
        "BACKLIGHT",
};

int main(int argc, char** argv) {
    void* h;
    struct hw_module_t* mod;
    struct hw_device_t* dev[6];
    int nopen = 0;
    int i, j;

    if (argc < 2) {
        fprintf(stderr, "usage: %s <module.so>\n", argv[0]);
        return 2;
    }

    h = dlopen(argv[1], RTLD_NOW);
    if (!h) {
        printf("RESULT dlopen failed: %s\n", dlerror());
        return 1;
    }

    mod = (struct hw_module_t*)dlsym(h, HAL_MODULE_INFO_SYM_AS_STR);
    if (!mod) {
        printf("RESULT no HMI symbol\n");
        return 1;
    }

    printf("MODULE tag=%08x api=%u/%u id=%s name=%s author=%s methods=%s\n", mod->tag,
           mod->module_api_version, mod->hal_api_version, mod->id ? mod->id : "(null)",
           mod->name ? mod->name : "(null)", mod->author ? mod->author : "(null)",
           mod->methods && mod->methods->open ? "yes" : "no");

    for (i = 0; i < (int)(sizeof(ids) / sizeof(ids[0])); i++) {
        struct hw_device_t* d = NULL;
        int ret;

        memset(&d, 0, sizeof(d));
        ret = mod->methods->open(mod, ids[i], &d);
        printf("OPEN id=\"%s\" ret=%d dev=%s\n", ids[i], ret, d ? "set" : "null");
        if (ret != 0 || !d) continue;

        printf("DEV id=\"%s\" tag=%08x version=%d module_ok=%d "
               "close=%d\n",
               ids[i], d->tag, d->version, d->module == mod, d->close != NULL);

        dev[nopen++] = d;
    }

    /* Replay the state table on every opened device, in open order. */
    for (j = 0; j < nopen; j++) {
        struct light_device_t* ld = (struct light_device_t*)dev[j];

        for (i = 0; i < (int)(sizeof(states) / sizeof(states[0])); i++) {
            struct light_state_t st;
            int ret;

            st.color = states[i].color;
            st.flashMode = states[i].flash_mode;
            st.flashOnMS = states[i].on_ms;
            st.flashOffMS = states[i].off_ms;
            st.brightnessMode = BRIGHTNESS_MODE_USER;

            ret = ld->set_light(ld, &st);
            printf("SET dev%d case \"%s\" color=%08x flash=%d on=%u off=%u "
                   "ret=%d\n",
                   j, states[i].what, st.color, st.flashMode, st.flashOnMS, st.flashOffMS, ret);
        }
    }

    for (j = 0; j < nopen; j++) {
        int ret = dev[j]->close(dev[j]);
        printf("CLOSE dev%d ret=%d\n", j, ret);
    }

    printf("DONE\n");
    return 0;
}
