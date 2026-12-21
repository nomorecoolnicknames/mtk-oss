// SPDX-License-Identifier: Apache-2.0
/*
 * Differential probe for the device API 1.1+ entries (batch, flush) and the
 * setDelay paths the poll scenarios do not reach. Runs one fixed call matrix
 * against a module and prints one line per call; tests/run.sh runs it against
 * the stock module and the replacement in the same emulated world and
 * compares the returned values and the kernel writes.
 *
 * The expected stock behaviour is recorded in SPEC.md §3; the matrix covers
 * the accelerometer handle, handles outside the sensor list, a listed but
 * unmodelled handle, dry-run and wake-up flags, zero and negative periods and
 * latencies, and flush before and after enable.
 */

#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>

#include <hardware/hardware.h>
#include <hardware/sensors.h>

#define UNKNOWN_HANDLE 99 /* outside every supported phone's sensor list */

static struct sensors_poll_device_1* open_device(const char* path) {
    void* h;
    struct sensors_module_t* mod;
    struct hw_device_t* dev = NULL;

    h = dlopen(path, RTLD_NOW);
    if (!h) {
        printf("RESULT dlopen: %s\n", dlerror());
        return NULL;
    }
    mod = (struct sensors_module_t*)dlsym(h, HAL_MODULE_INFO_SYM_AS_STR);
    if (!mod) {
        printf("RESULT no HMI\n");
        return NULL;
    }
    if (mod->common.methods->open(&mod->common, SENSORS_HARDWARE_POLL, &dev) != 0 || !dev) {
        printf("RESULT open failed\n");
        return NULL;
    }
    printf("DEV version=%08x batch=%d flush=%d\n", dev->version,
           ((struct sensors_poll_device_1*)dev)->batch != NULL,
           ((struct sensors_poll_device_1*)dev)->flush != NULL);
    return (struct sensors_poll_device_1*)dev;
}

int main(int argc, char** argv) {
    struct sensors_poll_device_1* d1;
    struct sensors_poll_device_t* d0;
    struct sensors_module_t* mod;
    struct sensor_t const* list = NULL;
    int count, accel, other;
    void* h;

    if (argc < 2) {
        printf("usage: batchprobe <module.so>\n");
        return 2;
    }
    h = dlopen(argv[1], RTLD_NOW);
    if (!h) {
        printf("RESULT dlopen: %s\n", dlerror());
        return 1;
    }
    mod = (struct sensors_module_t*)dlsym(h, HAL_MODULE_INFO_SYM_AS_STR);
    if (!mod || !mod->get_sensors_list) {
        printf("RESULT no HMI\n");
        return 1;
    }
    count = mod->get_sensors_list(mod, &list);
    if (count < 1 || !list) {
        printf("RESULT empty sensor list\n");
        return 1;
    }
    accel = list[0].handle;
    /* A listed handle this replacement does not model (the magnetic sensor
     * on the reference phones); falls back to an unlisted one. */
    other = count > 1 ? list[1].handle : UNKNOWN_HANDLE;
    printf("LIST count=%d accel=%d other=%d\n", count, accel, other);

    d1 = open_device(argv[1]);
    if (!d1) return 1;
    d0 = &d1->v0;

    printf("ACTIVATE h=%d en=1 ret=%d\n", accel, d0->activate(d0, accel, 1));
    printf("BATCH h=%d f=0 p=20000000 l=0 ret=%d\n", accel,
           d1->batch(d1, accel, 0, 20000000, 0));
    printf("BATCH h=%d f=0 p=20000000 l=100000000 ret=%d\n", accel,
           d1->batch(d1, accel, 0, 20000000, 100000000));
    printf("BATCH h=%d f=1 p=20000000 l=0 ret=%d\n", accel,
           d1->batch(d1, accel, SENSORS_BATCH_DRY_RUN, 20000000, 0));
    printf("BATCH h=%d f=1 p=20000000 l=100000000 ret=%d\n", accel,
           d1->batch(d1, accel, SENSORS_BATCH_DRY_RUN, 20000000, 100000000));
    printf("BATCH h=%d f=2 p=20000000 l=0 ret=%d\n", accel,
           d1->batch(d1, accel, SENSORS_BATCH_WAKE_UPON_FIFO_FULL, 20000000, 0));
    printf("BATCH h=%d f=0 p=0 l=0 ret=%d\n", accel,
           d1->batch(d1, accel, 0, 0, 0));
    printf("BATCH h=%d f=0 p=-5 l=0 ret=%d\n", accel,
           d1->batch(d1, accel, 0, -5, 0));
    printf("BATCH h=%d f=0 p=20000000 l=-5 ret=%d\n", accel,
           d1->batch(d1, accel, 0, 20000000, -5));
    printf("BATCH h=%d f=0 p=20000000 l=0 ret=%d\n", UNKNOWN_HANDLE,
           d1->batch(d1, UNKNOWN_HANDLE, 0, 20000000, 0));
    printf("BATCH h=0 f=0 p=20000000 l=0 ret=%d\n",
           d1->batch(d1, 0, 0, 20000000, 0));
    printf("BATCH h=%d f=0 p=20000000 l=0 ret=%d\n", other,
           d1->batch(d1, other, 0, 20000000, 0));
    printf("BATCH h=%d f=0 p=20000000 l=100000000 ret=%d\n", other,
           d1->batch(d1, other, 0, 20000000, 100000000));
    printf("FLUSH h=%d ret=%d\n", accel, d1->flush(d1, accel));
    printf("FLUSH h=%d ret=%d\n", UNKNOWN_HANDLE, d1->flush(d1, UNKNOWN_HANDLE));
    printf("FLUSH h=0 ret=%d\n", d1->flush(d1, 0));
    printf("FLUSH h=%d ret=%d\n", other, d1->flush(d1, other));
    printf("SETDELAY h=%d ns=20000000 ret=%d\n", UNKNOWN_HANDLE,
           d0->setDelay(d0, UNKNOWN_HANDLE, 20000000));
    printf("SETDELAY h=%d ns=10000000 ret=%d\n", accel, d0->setDelay(d0, accel, 10000000));
    printf("ACTIVATE h=%d en=0 ret=%d\n", accel, d0->activate(d0, accel, 0));
    printf("FLUSH h=%d ret=%d\n", accel, d1->flush(d1, accel));

    d0->common.close(&d0->common);
    return 0;
}
