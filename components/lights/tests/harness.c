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
#include <stdlib.h>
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

/* Extra ids to probe, from $LIGHTS_EXTRA_IDS (space separated).  Unset means
 * exactly the list above, so the default run is unchanged; a device whose
 * stock module accepts more ids (the Pro 7s "backlight1") lists them in its
 * fixtures directory and run.sh exports the variable. */
static const char* extra_ids[16];
static int n_extra_ids;

static void load_extra_ids(void) {
    char* env = getenv("LIGHTS_EXTRA_IDS");
    char* save = NULL;
    char* tok;

    if (!env) return;
    env = strdup(env);
    if (!env) return;
    for (tok = strtok_r(env, " \t", &save); tok && n_extra_ids < 16;
         tok = strtok_r(NULL, " \t", &save))
        extra_ids[n_extra_ids++] = tok;
}

/* Extra set_light() cases, from $LIGHTS_EXTRA_STATES: space separated
 * "color:flashMode:onMS:offMS" tokens (color in hex).  Unset means exactly the
 * table above; a device whose stock module decodes colours the table does not
 * reach (the Pro 7s notification bit chain) lists them in its fixtures
 * directory.  The token itself becomes the case name. */
static struct test_state extra_states[32];
static int n_extra_states;

static void load_extra_states(void) {
    char* env = getenv("LIGHTS_EXTRA_STATES");
    char* save = NULL;
    char* tok;

    if (!env) return;
    env = strdup(env);
    if (!env) return;
    for (tok = strtok_r(env, " \t", &save); tok && n_extra_states < 32;
         tok = strtok_r(NULL, " \t", &save)) {
        struct test_state* s = &extra_states[n_extra_states];
        unsigned int color, on, off;
        int flash;

        if (sscanf(tok, "%x:%d:%u:%u", &color, &flash, &on, &off) != 4) continue;
        s->what = tok;
        s->color = color;
        s->flash_mode = flash;
        s->on_ms = on;
        s->off_ms = off;
        n_extra_states++;
    }
}

int main(int argc, char** argv) {
    void* h;
    struct hw_module_t* mod;
    struct hw_device_t* dev[6 + 16];
    int nopen = 0;
    int i, j;
    int nids = (int)(sizeof(ids) / sizeof(ids[0]));

    if (argc < 2) {
        fprintf(stderr, "usage: %s <module.so>\n", argv[0]);
        return 2;
    }

    load_extra_ids();
    load_extra_states();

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

    for (i = 0; i < nids + n_extra_ids; i++) {
        const char* id = i < nids ? ids[i] : extra_ids[i - nids];
        struct hw_device_t* d = NULL;
        int ret;

        memset(&d, 0, sizeof(d));
        ret = mod->methods->open(mod, id, &d);
        printf("OPEN id=\"%s\" ret=%d dev=%s\n", id, ret, d ? "set" : "null");
        if (ret != 0 || !d) continue;

        printf("DEV id=\"%s\" tag=%08x version=%d module_ok=%d "
               "close=%d\n",
               id, d->tag, d->version, d->module == mod, d->close != NULL);

        dev[nopen++] = d;
    }

    /* Replay the state table on every opened device, in open order. */
    for (j = 0; j < nopen; j++) {
        struct light_device_t* ld = (struct light_device_t*)dev[j];
        int nbase = (int)(sizeof(states) / sizeof(states[0]));
        int nstates = nbase + n_extra_states;

        for (i = 0; i < nstates; i++) {
            const struct test_state* ts = i < nbase ? &states[i] : &extra_states[i - nbase];
            struct light_state_t st;
            int ret;

            st.color = ts->color;
            st.flashMode = ts->flash_mode;
            st.flashOnMS = ts->on_ms;
            st.flashOffMS = ts->off_ms;
            st.brightnessMode = BRIGHTNESS_MODE_USER;

            ret = ld->set_light(ld, &st);
            printf("SET dev%d case \"%s\" color=%08x flash=%d on=%u off=%u "
                   "ret=%d\n",
                   j, ts->what, st.color, st.flashMode, st.flashOnMS, st.flashOffMS, ret);
        }
    }

    for (j = 0; j < nopen; j++) {
        int ret = dev[j]->close(dev[j]);
        printf("CLOSE dev%d ret=%d\n", j, ret);
    }

    printf("DONE\n");
    return 0;
}
