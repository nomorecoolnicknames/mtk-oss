// SPDX-License-Identifier: Apache-2.0
/*
 * Lights HAL for MediaTek boards (leds-mt65xx driver and friends).
 *
 * A drop-in replacement for the stock lights.<platform>.so: the same module
 * interface, the same sysfs writes in the same order, the same return values.
 * SPEC.md has the contract and the evidence for each value.
 *
 * The kernel exposes LED class devices under /sys/class/leds:
 *   lcd-backlight, keyboard-backlight, button-backlight, jogball-backlight
 *   red, green, blue (brightness, trigger, delay_on, delay_off)
 * Which of them exist depends on the board's device tree; a write to a missing
 * node fails with -ENOENT and the framework ignores it.  The brightness nodes
 * are created 0644 root:root, so init must chown them to the uid the light HAL
 * runs as (Android's own init.rc does this for the common ones).
 *
 * Boards whose stock module differs from the MT6735/MT6737 one are served by
 * run-time configuration (lights.conf, see CONFIG.md): the node paths, the
 * per-write log lines, the battery blink preamble, the Allen logs, the
 * notification backend (the Meizu Pro 7s drives its RT5081 "mx-led" trigger
 * instead of the red/green/blue LEDs) and the optional "backlight1" id for a
 * second display backlight.  Every key defaults to the MT6735/MT6737 behaviour
 * documented in SPEC.md, so a phone without a lights.conf gets exactly that.
 */

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <hardware/hardware.h>
#include <hardware/lights.h>

#include "mtkoss_config.h"

#define LOG_TAG "lights"
#include <log/log.h>

static char const* LCD_FILE = "/sys/class/leds/lcd-backlight/brightness";
static char const* KEYBOARD_FILE = "/sys/class/leds/keyboard-backlight/brightness";
static char const* BUTTON_FILE = "/sys/class/leds/button-backlight/brightness";
static char const* TRACKBALL_FILE = "/sys/class/leds/jogball-backlight/brightness";

static char const* RED_LED_FILE = "/sys/class/leds/red/brightness";
static char const* RED_TRIGGER_FILE = "/sys/class/leds/red/trigger";
static char const* RED_DELAY_ON_FILE = "/sys/class/leds/red/delay_on";
static char const* RED_DELAY_OFF_FILE = "/sys/class/leds/red/delay_off";

static char const* GREEN_LED_FILE = "/sys/class/leds/green/brightness";
static char const* GREEN_TRIGGER_FILE = "/sys/class/leds/green/trigger";
static char const* GREEN_DELAY_ON_FILE = "/sys/class/leds/green/delay_on";
static char const* GREEN_DELAY_OFF_FILE = "/sys/class/leds/green/delay_off";

static char const* BLUE_LED_FILE = "/sys/class/leds/blue/brightness";
static char const* BLUE_TRIGGER_FILE = "/sys/class/leds/blue/trigger";
static char const* BLUE_DELAY_ON_FILE = "/sys/class/leds/blue/delay_on";
static char const* BLUE_DELAY_OFF_FILE = "/sys/class/leds/blue/delay_off";

/* Optional nodes; empty means the feature is off (the MT6735/MT6737 default). */
static char const* NOTIFICATION_TRIGGER_FILE = "";
static char const* SUB_BACKLIGHT_FILE = "";

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_once_t g_once = PTHREAD_ONCE_INIT;
static pthread_once_t g_cfg_once = PTHREAD_ONCE_INIT;

/* Run-time configuration; kept alive forever so the node pointers stay valid. */
static struct mtkoss_config* g_cfg;
/* Extra "write <value> to <path>" log line before every write (Pro 7s style). */
static int g_log_writes;
/* Battery blink preamble: brightness 0 (and the red 300 ms settle) before the
 * timer trigger.  The Pro 7s stock module dropped it. */
static int g_blink_preamble = 1;
/* "Allen:1"/"Allen:2" logs in update_battery_led (absent on the Pro 7s). */
static int g_allen_logs = 1;
/* Order of the two set_led_state calls when the battery colour is empty:
 * the MT6735/37 module pushes the notification state first and the battery
 * state after it (tail call); the Pro 7s module does it the other way
 * round. */
static int g_notification_first = 1;
/* Notification backend: 0 = red/green/blue LEDs (MT6735/37), 1 = single
 * trigger node (Pro 7s mx-led). */
static int g_notifications_mxled;

/* Set when /sys/class/leds/jogball-backlight/brightness exists.  The MT6735
 * leds driver only registers that node for a DTS entry with a non-zero
 * led_mode. */
static int g_trackball_exists;
/* Level the attention light last asked for (its flashOnMS), read by the
 * trackball helper. */
static int g_attention_ms;
/* Last LCD brightness written, read by the trackball helper.  The stock module
 * initialises this to 0xff000000; no path reads it before the first
 * set_light_backlight() overwrites it. */
static int g_backlight = (int)0xff000000u;
/* Last colour pushed to the buttons light.  Written, never read; kept for
 * parity with the blob. */
static int g_button_color;
/* Last level (0 off, 1 blink, 2 steady) pushed to each indicator LED. */
static int g_level_red, g_level_green, g_level_blue;
/* Last battery / notification requests. */
static struct light_state_t g_battery_state;
static struct light_state_t g_notification_state;

static int set_led_state(struct light_state_t const* state);

static int write_int(char const* path, int value) {
    char buffer[20];
    int fd;
    int bytes, amt;

    if (g_log_writes) ALOGD("write %d to %s", value, path);
    fd = open(path, O_RDWR);

    ALOGD("write_int open fd=%d\n", fd);
    if (fd < 0) return -errno;

    bytes = snprintf(buffer, sizeof(buffer), "%d\n", value);
    amt = write(fd, buffer, bytes);
    close(fd);

    return amt == -1 ? -errno : 0;
}

static int write_string(char const* path, char const* value) {
    char buffer[20];
    int fd;
    int bytes, amt;

    if (g_log_writes) ALOGD("write %s to %s", value, path);
    fd = open(path, O_WRONLY);

    if (fd < 0) return -errno;

    bytes = snprintf(buffer, sizeof(buffer), "%s", value);
    amt = write(fd, buffer, bytes);
    close(fd);

    return amt == -1 ? -errno : 0;
}

/* Sleep for `ms`, retrying on EINTR like the stock module. */
static void led_wait_delay(unsigned int ms) {
    struct timespec ts;

    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR)
        ;
}

/*
 * Blink through the hardware timer trigger: brightness 0, trigger "timer",
 * then delay_off and delay_on.  The leds driver creates the delay attributes
 * just after the trigger changes, so probe for up to 55 ms first.
 *
 * settle_ms is the pause between switching brightness off and re-programming
 * the trigger.  The stock module waits 300 ms for the red LED and not at all
 * for green or blue (blob 0x1244 versus 0x1368 and 0x1484); the asymmetry is
 * kept because it is observable in the timing of the sysfs writes.
 */
static void led_blink(char const* led_file, char const* trigger_file, char const* delay_on_file,
                      char const* delay_off_file, char const* missing_msg, int settle_ms, int on_ms,
                      int off_ms) {
    int tries;

    if (g_blink_preamble) {
        write_int(led_file, 0);
        if (settle_ms) led_wait_delay((unsigned int)settle_ms);
    }
    write_string(trigger_file, "timer");

    for (tries = 11; tries; tries--) {
        if (access(delay_off_file, F_OK) == 0 && access(delay_off_file, R_OK | W_OK) == 0) break;
        if (tries == 1) break;
        ALOGD("%s", missing_msg);
        led_wait_delay(5);
    }

    write_int(delay_off_file, off_ms);
    write_int(delay_on_file, on_ms);
}

/*
 * level 0 = off, 1 = blink, 2 = steady at full brightness.  A level that was
 * already pushed to that LED is not sent again.
 */
static int set_led(char const* led_file, char const* trigger_file, char const* delay_on_file,
                   char const* delay_off_file, char const* missing_msg, char const* blink_name,
                   int* last_level, int settle_ms, int value, int on_ms, int off_ms) {
    int level = value ? ((on_ms == 0 || off_ms == 0) ? 2 : 1) : 0;

    if (level == *last_level) return -1;

    /* The log carries the requested value, not the 0/1/2 classification. */
    ALOGD("%s level=%d, onMS=%d, offMS=%d\n", blink_name, value, on_ms, off_ms);

    if (level == 1) {
        led_blink(led_file, trigger_file, delay_on_file, delay_off_file, missing_msg, settle_ms,
                  on_ms, off_ms);
    } else if (level == 2) {
        write_string(trigger_file, "none");
        write_int(led_file, 0xff);
    } else {
        write_int(led_file, 0);
    }

    *last_level = level;
    return 0;
}

static int set_led_red(int value, int on_ms, int off_ms) {
    return set_led(RED_LED_FILE, RED_TRIGGER_FILE, RED_DELAY_ON_FILE, RED_DELAY_OFF_FILE,
                   "RED_DELAY_OFF_FILE doesn't exist or cannot write!!\n", "blink_red,",
                   &g_level_red, 300, value, on_ms, off_ms);
}

static int set_led_green(int value, int on_ms, int off_ms) {
    return set_led(GREEN_LED_FILE, GREEN_TRIGGER_FILE, GREEN_DELAY_ON_FILE, GREEN_DELAY_OFF_FILE,
                   "GREEN_DELAY_OFF_FILE doesn't exist or cannot write!!\n", "blink_green,",
                   &g_level_green, 0, value, on_ms, off_ms);
}

static int set_led_blue(int value, int on_ms, int off_ms) {
    return set_led(BLUE_LED_FILE, BLUE_TRIGGER_FILE, BLUE_DELAY_ON_FILE, BLUE_DELAY_OFF_FILE,
                   "BLUE_DELAY_OFF_FILE doesn't exist or cannot write!!\n", "blink_blue,",
                   &g_level_blue, 0, value, on_ms, off_ms);
}

/*
 * One logical colour request, one physical LED: red beats green beats blue.
 * A zero alpha byte switches every LED off whatever the RGB content is.
 */
static int set_led_state(struct light_state_t const* state) {
    unsigned int color = state->color;
    unsigned int red = 0, green = 0, blue = 0;
    int on_ms = 0, off_ms = 0;

    if (state->flashMode == LIGHT_FLASH_TIMED) {
        on_ms = (int)state->flashOnMS;
        off_ms = (int)state->flashOffMS;
    }

    ALOGD("set_led_state colorRGB=%08X, onMS=%d, offMS=%d\n", color, on_ms, off_ms);

    /* Zero alpha means "no LED" even if the RGB bytes are set. */
    if (color >> 24) {
        red = (color >> 16) & 0xff;
        green = (color >> 8) & 0xff;
        blue = color & 0xff;
    }

    if (red) {
        set_led_green(0, 0, 0);
        set_led_blue(0, 0, 0);
        set_led_red(red, on_ms, off_ms);
    } else if (green) {
        set_led_red(0, 0, 0);
        set_led_blue(0, 0, 0);
        set_led_green(green, on_ms, off_ms);
    } else if (blue) {
        set_led_red(0, 0, 0);
        set_led_green(0, 0, 0);
        set_led_blue(blue, on_ms, off_ms);
    } else {
        set_led_red(0, 0, 0);
        set_led_green(0, 0, 0);
        set_led_blue(0, 0, 0);
    }

    return 0;
}

/*
 * Jogball backlight.  Only reachable on a board that registers
 * /sys/class/leds/jogball-backlight.  The literal 7 is the
 * blob's maximum-level comparison, see SPEC.md section 7.
 */
static int set_trackball(void) {
    if (g_attention_ms == 7) {
        if (g_backlight) g_attention_ms = 0;
    } else if (g_attention_ms == -1) {
        return 0;
    }

    return write_int(TRACKBALL_FILE, g_attention_ms);
}

/*
 * A battery indicator colour wins over the notification colour.  When the
 * battery colour is empty both stored states are pushed; the order between
 * them is configurable (see g_notification_first) and the Pro 7s module
 * reversed it relative to the MT6735/37 one.  SPEC.md sections 6 and 10.2.
 */
static int update_battery_led(void) {
    int battery_wins = (g_battery_state.color & 0x00ffffff) != 0;

    if (battery_wins) {
        if (g_allen_logs) ALOGD("Allen:1\n");
    } else if (g_allen_logs) {
        ALOGD("Allen:2\n");
    }

    if (g_notification_first) {
        if (!battery_wins) set_led_state(&g_notification_state);
        return set_led_state(&g_battery_state);
    }

    set_led_state(&g_battery_state);
    if (!battery_wins) set_led_state(&g_notification_state);
    return 0;
}

static int set_light_backlight(struct light_device_t* dev, struct light_state_t const* state) {
    unsigned int color = state->color;
    int brightness = ((77 * ((color >> 16) & 0xff)) + (150 * ((color >> 8) & 0xff)) +
                      (29 * (color & 0xff))) >>
                     8;
    int err;

    (void)dev;

    pthread_mutex_lock(&g_lock);
    g_backlight = brightness;
    err = write_int(LCD_FILE, brightness);
    if (g_trackball_exists) err = set_trackball();
    pthread_mutex_unlock(&g_lock);

    return err;
}

/*
 * Second display backlight ("backlight1"), only on boards whose stock module
 * has the id (the Pro 7s drives its rear display through sub-backlight).
 * Same RGB weighting as the main backlight, written to its own node; the
 * request's flashMode is ignored and the trackball helper is not called.
 * Configured with sub_backlight_node; without it the id is rejected.
 */
static int set_light_backlight1(struct light_device_t* dev, struct light_state_t const* state) {
    unsigned int color = state->color;
    int brightness = ((77 * ((color >> 16) & 0xff)) + (150 * ((color >> 8) & 0xff)) +
                      (29 * (color & 0xff))) >>
                     8;
    int err;

    (void)dev;

    pthread_mutex_lock(&g_lock);
    err = write_int(SUB_BACKLIGHT_FILE, brightness);
    pthread_mutex_unlock(&g_lock);

    return err;
}

static int set_light_keyboard(struct light_device_t* dev, struct light_state_t const* state) {
    int onoff = (state->color & 0x00ffffff) ? 0xff : 0;
    int err;

    (void)dev;

    pthread_mutex_lock(&g_lock);
    err = write_int(KEYBOARD_FILE, onoff);
    pthread_mutex_unlock(&g_lock);

    return err;
}

static int set_light_buttons(struct light_device_t* dev, struct light_state_t const* state) {
    int onoff = (state->color & 0x00ffffff) ? 0xff : 0;
    int err;

    (void)dev;

    pthread_mutex_lock(&g_lock);
    g_button_color = state->color & 0x00ffffff;
    err = write_int(BUTTON_FILE, onoff);
    pthread_mutex_unlock(&g_lock);

    return err;
}

static int set_light_battery(struct light_device_t* dev, struct light_state_t const* state) {
    (void)dev;

    pthread_mutex_lock(&g_lock);
    g_battery_state = *state;
    if (g_trackball_exists) set_led_state(state);
    update_battery_led();
    pthread_mutex_unlock(&g_lock);

    return 0;
}

/*
 * Notification backend for boards whose stock module drives a single trigger
 * node instead of the red/green/blue LEDs (the Meizu Pro 7s writes its RT5081
 * "mx-led" trigger).  Replicates the stock module exactly, including its log
 * lines and its colour decode, which are observable in the trace:
 *
 *   on/off  = (flashMode == TIMED && (color & 0x2800)) ? 5000 : 0
 *             (0x2800 is green-byte bits 3 and 5; the stock mask, kept as is)
 *   v       = first set bit of color among bits 9..15 maps to
 *             0x1ff/0x100/0x2ff/0x200/0x4ff/0x400/0x8ff (bits 9,11,13,15 are
 *             "path A", bits 10,12,14 are "path B"); no bit set gives
 *             (color & 0x10000) ? 0x800 : (color & 0x00ffffff) ("path C")
 *   level   = path A: 0xff, path B: 0, path C: v & 0xff
 *   trigger = "timer" only on path A with on/off non-zero, else "none"
 *
 * flashOnMS/flashOffMS of the request are never read; 5000 is hardcoded.
 * The return value is always 0, even when the write fails (the failure is
 * logged at error level).  SPEC.md section 12 has the evidence.
 */
static int set_light_notifications_mxled(struct light_device_t* dev,
                                         struct light_state_t const* state) {
    unsigned int color = state->color;
    unsigned int v;
    int on = 0, off = 0, level, path_a = 0;
    char const* trigger;
    int err;

    (void)dev;

    pthread_mutex_lock(&g_lock);

    if (state->flashMode == LIGHT_FLASH_TIMED) {
        on = off = (color & 0x2800) ? 5000 : 0;
        ALOGD("flag_to_flashOnMs, flashOnMs=%d,state->color=%x", on, color);
        ALOGD("flag_to_flashOffMs, flashOffMs=%d,state->color=%x", off, color);
    }

    if (color & 0x200) {
        v = 0x1ff; path_a = 1;
    } else if (color & 0x400) {
        v = 0x100;
    } else if (color & 0x800) {
        v = 0x2ff; path_a = 1;
    } else if (color & 0x1000) {
        v = 0x200;
    } else if (color & 0x2000) {
        v = 0x4ff; path_a = 1;
    } else if (color & 0x4000) {
        v = 0x400;
    } else if (color & 0x8000) {
        v = 0x8ff; path_a = 1;
    } else {
        v = (color & 0x10000) ? 0x800 : (color & 0x00ffffff);
        level = (int)(v & 0xff);
        ALOGD("color_to_brightness, color=%x,state->color=%x", v, color);
        ALOGD("blink_notification_led, level=%d, onMS=%d, offMS=%d\n", level, on, off);
        trigger = "none";
        goto write_trigger;
    }

    ALOGD("color_to_brightness, color=%x,state->color=%x", v, color);
    level = path_a ? 0xff : 0;
    ALOGD("blink_notification_led, level=%d, onMS=%d, offMS=%d\n", level, on, off);
    trigger = (path_a && on && off) ? "timer" : "none";

write_trigger:
    err = write_string(NOTIFICATION_TRIGGER_FILE, trigger);
    if (err) ALOGE("write_int failed to write %s %s\n", NOTIFICATION_TRIGGER_FILE, trigger);
    pthread_mutex_unlock(&g_lock);

    return 0;
}

static int set_light_notifications(struct light_device_t* dev, struct light_state_t const* state) {
    if (g_notifications_mxled) return set_light_notifications_mxled(dev, state);

    (void)dev;

    pthread_mutex_lock(&g_lock);
    g_notification_state = *state;
    if (g_trackball_exists) set_trackball();
    update_battery_led();
    pthread_mutex_unlock(&g_lock);

    return 0;
}

static int set_light_attention(struct light_device_t* dev, struct light_state_t const* state) {
    (void)dev;

    pthread_mutex_lock(&g_lock);
    if (state->flashMode == LIGHT_FLASH_HARDWARE)
        g_attention_ms = (int)state->flashOnMS;
    else if (state->flashMode == LIGHT_FLASH_NONE)
        g_attention_ms = 0;
    if (g_trackball_exists) set_trackball();
    pthread_mutex_unlock(&g_lock);

    return 0;
}

static int close_lights(struct hw_device_t* device) {
    free(device);
    return 0;
}

static void init_globals(void) {
    /* W_OK, not F_OK: the stock module probes writability. */
    g_trackball_exists = (access(TRACKBALL_FILE, W_OK) == 0);
}

/* Run-time configuration, loaded once before the id dispatch so that
 * open_lights can know whether "backlight1" exists.  Reading the file is not
 * sysfs traffic, so this is invisible to the differential trace. */
static void load_config(void) {
    char const* backend;

    g_cfg = mtkoss_config_load("lights");
    LCD_FILE = mtkoss_config_str(g_cfg, "lcd_node", LCD_FILE);
    KEYBOARD_FILE = mtkoss_config_str(g_cfg, "keyboard_node", KEYBOARD_FILE);
    BUTTON_FILE = mtkoss_config_str(g_cfg, "button_node", BUTTON_FILE);
    TRACKBALL_FILE = mtkoss_config_str(g_cfg, "jogball_node", TRACKBALL_FILE);
    RED_LED_FILE = mtkoss_config_str(g_cfg, "red_node", RED_LED_FILE);
    RED_TRIGGER_FILE = mtkoss_config_str(g_cfg, "red_trigger_node", RED_TRIGGER_FILE);
    RED_DELAY_ON_FILE = mtkoss_config_str(g_cfg, "red_delay_on_node", RED_DELAY_ON_FILE);
    RED_DELAY_OFF_FILE = mtkoss_config_str(g_cfg, "red_delay_off_node", RED_DELAY_OFF_FILE);
    GREEN_LED_FILE = mtkoss_config_str(g_cfg, "green_node", GREEN_LED_FILE);
    GREEN_TRIGGER_FILE = mtkoss_config_str(g_cfg, "green_trigger_node", GREEN_TRIGGER_FILE);
    GREEN_DELAY_ON_FILE = mtkoss_config_str(g_cfg, "green_delay_on_node", GREEN_DELAY_ON_FILE);
    GREEN_DELAY_OFF_FILE = mtkoss_config_str(g_cfg, "green_delay_off_node", GREEN_DELAY_OFF_FILE);
    BLUE_LED_FILE = mtkoss_config_str(g_cfg, "blue_node", BLUE_LED_FILE);
    BLUE_TRIGGER_FILE = mtkoss_config_str(g_cfg, "blue_trigger_node", BLUE_TRIGGER_FILE);
    BLUE_DELAY_ON_FILE = mtkoss_config_str(g_cfg, "blue_delay_on_node", BLUE_DELAY_ON_FILE);
    BLUE_DELAY_OFF_FILE = mtkoss_config_str(g_cfg, "blue_delay_off_node", BLUE_DELAY_OFF_FILE);
    NOTIFICATION_TRIGGER_FILE =
        mtkoss_config_str(g_cfg, "notification_trigger_node", NOTIFICATION_TRIGGER_FILE);
    SUB_BACKLIGHT_FILE = mtkoss_config_str(g_cfg, "sub_backlight_node", SUB_BACKLIGHT_FILE);

    g_log_writes = mtkoss_config_bool(g_cfg, "log_writes", g_log_writes);
    g_blink_preamble = mtkoss_config_bool(g_cfg, "blink_preamble", g_blink_preamble);
    g_allen_logs = mtkoss_config_bool(g_cfg, "allen_logs", g_allen_logs);
    g_notification_first =
        mtkoss_config_bool(g_cfg, "notification_first", g_notification_first);

    backend = mtkoss_config_str(g_cfg, "notifications_backend", "mtk");
    g_notifications_mxled = !strcmp(backend, "mxled") && NOTIFICATION_TRIGGER_FILE[0];
}

static int open_lights(const struct hw_module_t* module, char const* name,
                       struct hw_device_t** device) {
    int (*set_fn)(struct light_device_t*, struct light_state_t const*);
    struct light_device_t* dev;

    pthread_once(&g_cfg_once, load_config);

    if (!strcmp(LIGHT_ID_BACKLIGHT, name))
        set_fn = set_light_backlight;
    else if (!strcmp(LIGHT_ID_BACKLIGHT "1", name) && SUB_BACKLIGHT_FILE[0])
        set_fn = set_light_backlight1;
    else if (!strcmp(LIGHT_ID_KEYBOARD, name))
        set_fn = set_light_keyboard;
    else if (!strcmp(LIGHT_ID_BUTTONS, name))
        set_fn = set_light_buttons;
    else if (!strcmp(LIGHT_ID_BATTERY, name))
        set_fn = set_light_battery;
    else if (!strcmp(LIGHT_ID_NOTIFICATIONS, name))
        set_fn = set_light_notifications;
    else if (!strcmp(LIGHT_ID_ATTENTION, name))
        set_fn = set_light_attention;
    else
        return -EINVAL;

    pthread_once(&g_once, init_globals);

    dev = calloc(1, sizeof(*dev));
    if (!dev) return -ENOMEM;

    dev->common.tag = HARDWARE_DEVICE_TAG;
    dev->common.version = 0;
    dev->common.module = (struct hw_module_t*)module;
    dev->common.close = (int (*)(struct hw_device_t*))close_lights;
    dev->set_light = set_fn;

    *device = (struct hw_device_t*)dev;
    return 0;
}

static struct hw_module_methods_t lights_module_methods = {
        .open = open_lights,
};

struct hw_module_t HAL_MODULE_INFO_SYM = {
        .tag = HARDWARE_MODULE_TAG,
        .module_api_version = 0,
        .hal_api_version = 0,
        .id = LIGHTS_HARDWARE_MODULE_ID,
        .name = "MTK lights Module",
        .author = "MediaTek",
        .methods = &lights_module_methods,
};
