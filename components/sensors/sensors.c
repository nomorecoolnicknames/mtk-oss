// SPDX-License-Identifier: Apache-2.0
/*
 * Sensors HAL for MediaTek MT6735/MT6737 boards: the accelerometer of the
 * "sensor standard" kernel interface.
 *
 * A drop-in replacement for the stock sensors.<platform>.so. The advertised
 * sensor list is extracted from the phone's stock library at build/test time;
 * the control and data path uses m_acc_misc and the accelerometer's evdev
 * input device. SPEC.md has the contract and evidence for each value.
 */

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <poll.h>

#include <hardware/hardware.h>
#include <hardware/sensors.h>

#include "mtkoss_config.h"
#include "sensors_kernel.h"
#include "sensors_list.h"

#define LOG_TAG "sensors"

#include <log/log.h>

#define ACCEL_HANDLE (sensors_sensor_list[0].handle)
#define ACCEL_TYPE (sensors_sensor_list[0].type)

/* The kernel reports milli-g and accactive carries the driver divisor
 * (accel.c:337-346, mir3da_cust.c:1602); the stock module stores it in mDiv
 * (SPEC.md §6). A positive value replaces the constructor default of 1. */
static int g_div = 1;

/* The stock module drops every sample whose SYN_REPORT is processed within
 * 350 ms of enable() (SPEC.md §5, §6). CONFIG.md can tune the window. */
#define IGNORE_AFTER_ENABLE_MS_DEFAULT 350

struct accel_dev {
    /* sensors_poll_device_1 so the batch/flush entries of device API 1.1+
     * exist; the v0 prefix is layout-identical to sensors_poll_device_t. */
    struct sensors_poll_device_1 common;

    int data_fd;
    int enabled;
    int64_t ignore_until;
    int64_t ignore_ns;

    /* The last values the kernel reported. The input core drops an ABS event
     * whose value did not change (input.c:241-248), so a still phone sends no
     * axis after the first sample and the HAL republishes the saved values. */
    float x, y, z;
    int status;
    int64_t driver_ts; /* REL_HWHEEL/REL_DIAL: the driver sample timestamp */
};

static int64_t now_ns(void) {
    struct timespec ts;

    clock_gettime(CLOCK_BOOTTIME, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static int write_attr(const char* path, const char* value) {
    int fd = open(path, O_RDWR);
    size_t len = strlen(value);
    ssize_t n;

    if (fd < 0) {
        ALOGD("%s: open %s failed: %d\n", __func__, path, errno);
        return -errno;
    }
    n = write(fd, value, len);
    close(fd);

    return (n == (ssize_t)len) ? 0 : -errno;
}

static int read_int_attr(const char* path, int flags) {
    char buf[32];
    int fd = open(path, flags);
    ssize_t n;

    if (fd < 0) return -1;
    n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return -1;
    buf[n] = '\0';

    return atoi(buf);
}

static int find_data_fd(int configured_event) {
    char path[64];
    int n = configured_event;

    if (n < 0) n = read_int_attr(SENSORS_DEVNUM_ATTR, O_RDONLY);
    if (n < 0) {
        ALOGE("accelerometer: cannot read %s\n", SENSORS_DEVNUM_ATTR);
        n = SENSORS_DEFAULT_ACCEL_EVENT_NUM;
    }
    snprintf(path, sizeof(path), SENSORS_INPUT_EVENT_PATH_FMT, n);

    return open(path, O_RDONLY);
}

/* True when the handle belongs to the advertised sensor list. */
static int handle_known(int handle) {
    int i;

    for (i = 0; i < SENSORS_SENSOR_LIST_COUNT; i++)
        if (sensors_sensor_list[i].handle == handle) return 1;
    return 0;
}

static int accel_activate(struct sensors_poll_device_t* dev, int handle, int enabled) {
    struct accel_dev* d = (struct accel_dev*)dev;
    char value[2];

    /* The stock module returns 0 for an unknown handle and changes nothing. */
    if (handle != ACCEL_HANDLE) return 0;

    ALOGD("Accel ACC enable: handle:%d, en:%d\n", handle, enabled);

    value[0] = enabled ? '1' : '0';
    value[1] = '\0';
    if (write_attr(SENSORS_ACTIVE_ATTR, value) < 0) {
        ALOGD("Accel no ACC enable control attr\n");
        return -1;
    }

    d->enabled = enabled;
    /* Only the window starts again; the input core does not repeat an axis
     * or status value that has not changed (input.c:241-248). */
    if (enabled) d->ignore_until = now_ns() + d->ignore_ns;
    ALOGD("Accel ACC enable(%d) done\n", enabled);

    return 0;
}

static int accel_set_delay(struct sensors_poll_device_t* dev, int handle, int64_t ns) {
    char value[32];

    (void)dev;
    /* The stock module returns 0 for a handle outside its sensor list. For
     * the other listed sensors it runs a per-sensor fallback chain this
     * replacement does not model (SPEC.md "Deliberate differences"). */
    if (!handle_known(handle)) return 0;
    if (handle != ACCEL_HANDLE) return -EINVAL;

    ALOGD("Accel setDelay: (handle=%d, ns=%lld)\n", handle, (long long)ns);
    snprintf(value, sizeof(value), "%lld", (long long)ns);

    return write_attr(SENSORS_DELAY_ATTR, value);
}

/*
 * Process one input_event. Returns 1 when the event completed a sample to
 * publish, 0 otherwise. See SPEC.md §6 for the stock module's mapping.
 */
static int process_event(struct accel_dev* d, const struct sensors_input_event* ev,
                         sensors_event_t* out) {
    switch (ev->type) {
        case SENSORS_EV_ABS:
            switch (ev->code) {
                case SENSORS_ABS_X:
                    d->x = (float)ev->value / (float)g_div;
                    break;
                case SENSORS_ABS_Y:
                    d->y = (float)ev->value / (float)g_div;
                    break;
                case SENSORS_ABS_Z:
                    d->z = (float)ev->value / (float)g_div;
                    break;
                case SENSORS_ABS_WHEEL:
                    /* acceleration.status is an int8_t; the stock code stores one
                     * byte at the corresponding event offset (SPEC.md §6). */
                    d->status = ev->value & 0xff;
                    break;
                default:
                    ALOGE("Accel: unhandled ABS code %d\n", ev->code);
                    break;
            }
            break;
        case SENSORS_EV_REL:
            switch (ev->code) {
                case SENSORS_REL_HWHEEL:
                    d->driver_ts = (d->driver_ts & 0xffffffffLL) | ((int64_t)ev->value << 32);
                    break;
                case SENSORS_REL_DIAL:
                    d->driver_ts = (d->driver_ts & ~0xffffffffLL) | (int64_t)(uint32_t)ev->value;
                    break;
                default:
                    break; /* REL_X: data ready, no payload */
            }
            break;
        case SENSORS_EV_SYN:
            if (!d->enabled) break;
            if (now_ns() < d->ignore_until) break;
            memset(out, 0, sizeof(*out));
            out->version = (int32_t)sizeof(sensors_event_t);
            out->sensor = ACCEL_HANDLE;
            out->type = ACCEL_TYPE;
            out->timestamp = d->driver_ts ? d->driver_ts : now_ns();
            out->acceleration.x = d->x;
            out->acceleration.y = d->y;
            out->acceleration.z = d->z;
            out->acceleration.status = (int8_t)d->status;
            return 1;
        default:
            break;
    }

    return 0;
}

static int accel_poll(struct sensors_poll_device_t* dev, sensors_event_t* data, int count) {
    struct accel_dev* d = (struct accel_dev*)dev;
    struct sensors_input_event ev[16];
    int produced = 0;

    if (count <= 0) return -EINVAL;
    if (d->data_fd < 0) return -ENODEV;
    if (count > (int)(sizeof(ev) / sizeof(ev[0]))) count = (int)(sizeof(ev) / sizeof(ev[0]));

    /*
     * Wait for the next sample, then take what else the device has ready.
     * The stock module reads at most one batch per fill() and returns it
     * without waiting for the caller's array to fill (SPEC.md §6). A
     * blocking read on an empty queue is how poll() waits for the next sample.
     */
    for (;;) {
        struct pollfd pfd;
        ssize_t n;
        int i, room = count - produced;

        if (produced > 0) {
            pfd.fd = d->data_fd;
            pfd.events = POLLIN;
            pfd.revents = 0;
            if (poll(&pfd, 1, 0) <= 0) return produced;
        }
        if (room <= 0) return produced;

        n = read(d->data_fd, ev, (size_t)room * sizeof(ev[0]));
        if (n < 0) return -errno;
        if (n == 0) return -ENODEV;
        if (n % (ssize_t)sizeof(ev[0])) {
            ALOGE("Accel: short read, %d bytes\n", (int)n);
            return -EINVAL;
        }
        for (i = 0; i < (int)(n / (ssize_t)sizeof(ev[0])); i++) {
            if (process_event(d, &ev[i], &data[produced])) produced++;
        }
        if (produced >= count) return produced;
    }
}

/*
 * Batch entry (device API 1.1 and later). Measured on both stock modules
 * (SPEC.md §3): with no dry-run flag and no max report latency the stock
 * context applies the sampling period through its setDelay path first; it
 * then writes accbatch "1" when a latency was requested and "0" otherwise,
 * skipping both writes for a dry run (SENSORS_BATCH_DRY_RUN); and it answers
 * -1 whenever a latency was requested, because the batch misc device that
 * would honour one is never built on this kernel line (no driver calls
 * batch_driver_add). Write results are ignored, as the stock context ignores
 * its setDelay result. Handles this replacement does not model get 0 and no
 * writes, which is what the stock module does for them in a world without
 * those sensors.
 */
static int accel_batch(struct sensors_poll_device_1* dev, int handle, int flags,
                       int64_t period_ns, int64_t latency_ns) {
    char value[32];
    int dry = flags & SENSORS_BATCH_DRY_RUN;

    (void)dev;
    if (handle != ACCEL_HANDLE) return 0;

    if (!dry && latency_ns == 0) {
        snprintf(value, sizeof(value), "%lld", (long long)period_ns);
        write_attr(SENSORS_DELAY_ATTR, value);
    }
    if (!dry) {
        snprintf(value, sizeof(value), "%d", latency_ns != 0 ? 1 : 0);
        write_attr(SENSORS_BATCH_ATTR, value);
    }

    return latency_ns != 0 ? -1 : 0;
}

/*
 * Flush entry (device API 1.1 and later). The stock module returns 0 for
 * every handle and writes nothing: its accelerometer flush only logs, the
 * common batch sensor has no control attribute on this kernel line, and the
 * kernel's accflush store handler is a no-op (accel.c, acc_store_flush). The
 * stock module also pokes its internal wake pipe; that is invisible to
 * callers and not modelled here.
 */
static int accel_flush(struct sensors_poll_device_1* dev, int handle) {
    (void)dev;
    (void)handle;
    return 0;
}

static int accel_close(struct hw_device_t* dev) {
    struct accel_dev* d = (struct accel_dev*)dev;

    if (d->data_fd >= 0) close(d->data_fd);
    free(d);

    return 0;
}

static int open_sensors(const struct hw_module_t* module, const char* name,
                        struct hw_device_t** device) {
    struct accel_dev* d;
    struct mtkoss_config* cfg;
    const char* event_str;
    int configured_event = -1;
    int div;
    long ignore_ms;
    long api_version;

    (void)name;

    d = calloc(1, sizeof(*d));
    if (!d) return -ENOMEM;

    d->common.common.tag = HARDWARE_DEVICE_TAG;
    d->common.common.module = (struct hw_module_t*)module;
    d->common.common.close = accel_close;
    d->common.activate = accel_activate;
    d->common.setDelay = accel_set_delay;
    d->common.poll = accel_poll;
    d->common.batch = accel_batch;
    d->common.flush = accel_flush;

    cfg = mtkoss_config_load("sensors");
    api_version = mtkoss_config_int(cfg, "device_api_version",
                                    SENSORS_DEVICE_API_VERSION_DEFAULT);
    if (api_version <= 0) api_version = SENSORS_DEVICE_API_VERSION_DEFAULT;
    d->common.common.version = (uint32_t)api_version;
    event_str = mtkoss_config_str(cfg, "accel_event_num", NULL);
    if (event_str) {
        long n = mtkoss_config_int(cfg, "accel_event_num", SENSORS_DEFAULT_ACCEL_EVENT_NUM);
        if (n >= 0 && n <= 1024) configured_event = (int)n;
    }
    ignore_ms = mtkoss_config_int(cfg, "enable_ignore_ms", IGNORE_AFTER_ENABLE_MS_DEFAULT);
    if (ignore_ms < 0) ignore_ms = IGNORE_AFTER_ENABLE_MS_DEFAULT;
    d->ignore_ns = (int64_t)ignore_ms * 1000000LL;
    mtkoss_config_free(cfg);

    d->data_fd = find_data_fd(configured_event);
    if (d->data_fd < 0) {
        ALOGE("accelerometer: no input device\n");
        free(d);
        return -ENODEV;
    }

    /* The stock module reads the divisor from accactive without checking it;
     * only a positive divisor is used here (SPEC.md "Deliberate differences"). */
    div = read_int_attr(SENSORS_ACTIVE_ATTR, O_RDWR);
    ALOGD("Accel read div buf(%s), mdiv %d\n", SENSORS_ACTIVE_ATTR, div);
    if (div > 0) g_div = div;

    *device = &d->common.common;

    return 0;
}

static int get_sensors_list(struct sensors_module_t* module, struct sensor_t const** list) {
    (void)module;

    *list = sensors_sensor_list;

    return SENSORS_SENSOR_LIST_COUNT;
}

static struct hw_module_methods_t sensors_module_methods = {
        .open = open_sensors,
};

struct sensors_module_t HAL_MODULE_INFO_SYM = {
        .common =
                {
                        .tag = HARDWARE_MODULE_TAG,
                        .module_api_version = 1,
                        .hal_api_version = 0,
                        .id = SENSORS_HARDWARE_MODULE_ID,
                        .name = "MTK SENSORS Module",
                        .author = "Mediatek",
                        .methods = &sensors_module_methods,
                },
        .get_sensors_list = get_sensors_list,
};
