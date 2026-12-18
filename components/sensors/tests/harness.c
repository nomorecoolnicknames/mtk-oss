// SPDX-License-Identifier: Apache-2.0
/*
 * Differential harness for a sensors HAL module.
 *
 *   harness <module.so> <activate> <delay_us> <settle_ms> <count> <polls>
 *
 * Dumps the module, sensor list and device, drives activate/setDelay/poll and
 * prints every event field by field and every return value. The emulator
 * records all kernel I/O. SPEC.md has the module and event contract; the
 * alarm bounds a run whose poll() blocks waiting for the next sample.
 */

#include <dlfcn.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <unistd.h>

#include <hardware/hardware.h>
#include <hardware/sensors.h>

/* Sleep without going through the intercepted libc entry points. */
static void settle_ms(int ms) {
    struct timeval tv;

    if (ms <= 0) return;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    select(0, NULL, NULL, NULL, &tv);
}

static void print_data_hex(const sensors_event_t* e) {
    const unsigned char* p = (const unsigned char*)&e->data[0];
    int i;

    for (i = 0; i < 16; i++) printf("%02x", p[i]);
}

int main(int argc, char** argv) {
    void* h;
    struct sensors_module_t* mod;
    struct hw_device_t* hwdev = NULL;
    int (*get_list)(struct sensors_module_t*, struct sensor_t const**);
    int activate, delay_us, wait_ms, count, polls, ret, i, j, handle = 1;

    setvbuf(stdout, NULL, _IONBF, 0);

    if (argc < 7) {
        fprintf(stderr, "usage: %s <module.so> <activate> <delay_us> <settle_ms> <count> <polls>\n",
                argv[0]);
        return 2;
    }
    activate = atoi(argv[2]);
    delay_us = atoi(argv[3]);
    wait_ms = atoi(argv[4]);
    count = atoi(argv[5]);
    polls = atoi(argv[6]);

    if (getenv("PROBE_ALARM")) alarm((unsigned)atoi(getenv("PROBE_ALARM")));

    h = dlopen(argv[1], RTLD_NOW);
    if (!h) {
        printf("RESULT dlopen: %s\n", dlerror());
        return 1;
    }

    mod = (struct sensors_module_t*)dlsym(h, HAL_MODULE_INFO_SYM_AS_STR);
    if (!mod) {
        printf("RESULT no HMI\n");
        return 1;
    }

    printf("MODULE tag=%08x api=%u/%u id=%s name=%s author=%s\n", mod->common.tag,
           mod->common.module_api_version, mod->common.hal_api_version,
           mod->common.id ? mod->common.id : "(null)",
           mod->common.name ? mod->common.name : "(null)",
           mod->common.author ? mod->common.author : "(null)");

    get_list = mod->get_sensors_list;
    if (!get_list) {
        printf("RESULT no get_sensors_list\n");
        return 1;
    }

    {
        struct sensor_t const* list = NULL;
        int n = get_list(mod, &list);

        printf("LIST count=%d ptr=%s\n", n, list ? "set" : "null");
        if (n > 0 && list) handle = list[0].handle;
        for (i = 0; i < n && list; i++) {
            printf("SENSOR %d name=\"%s\" vendor=\"%s\" version=%d handle=%d type=%d "
                   "maxRange=%g resolution=%g power=%g minDelay=%d fifoRes=%u fifoMax=%u "
                   "stringType=\"%s\" perm=\"%s\" maxDelay=%d flags=%u reserved=%u,%u\n",
                   i, list[i].name ? list[i].name : "(null)",
                   list[i].vendor ? list[i].vendor : "(null)", list[i].version, list[i].handle,
                   list[i].type, list[i].maxRange, list[i].resolution, list[i].power,
                   list[i].minDelay, list[i].fifoReservedEventCount, list[i].fifoMaxEventCount,
                   list[i].stringType ? list[i].stringType : "(null)",
                   list[i].requiredPermission ? list[i].requiredPermission : "(null)",
                   (int)list[i].maxDelay, list[i].flags, (unsigned)list[i].reserved[0],
                   (unsigned)list[i].reserved[1]);
        }
    }

    ret = mod->common.methods->open(&mod->common, SENSORS_HARDWARE_POLL, &hwdev);
    printf("OPEN ret=%d dev=%s\n", ret, hwdev ? "set" : "null");
    if (ret != 0 || !hwdev) return 0;

    printf("DEV tag=%08x version=%08x module_ok=%d close=%d activate=%d setDelay=%d poll=%d\n",
           hwdev->tag, hwdev->version, hwdev->module == &mod->common, hwdev->close != NULL,
           ((struct sensors_poll_device_t*)hwdev)->activate != NULL,
           ((struct sensors_poll_device_t*)hwdev)->setDelay != NULL,
           ((struct sensors_poll_device_t*)hwdev)->poll != NULL);

    {
        struct sensors_poll_device_t* d0 = (struct sensors_poll_device_t*)hwdev;
        sensors_event_t buf[16];

        ret = d0->activate(d0, 99, activate);
        printf("ACTIVATE handle=99 enable=%d ret=%d\n", activate, ret);
        ret = d0->activate(d0, handle, activate);
        printf("ACTIVATE handle=%d enable=%d ret=%d\n", handle, activate, ret);
        ret = d0->setDelay(d0, handle, (int64_t)delay_us * 1000);
        printf("SET_DELAY handle=%d ns=%d ret=%d\n", handle, delay_us * 1000, ret);

        settle_ms(wait_ms);

        for (i = 0; i < polls; i++) {
            memset(buf, 0xaa, sizeof(buf));
            ret = d0->poll(d0, buf, count);
            printf("POLL %d ret=%d\n", i, ret);
            if (i == 0 && getenv("PROBE_REENABLE")) {
                int off = d0->activate(d0, handle, 0);
                int on = d0->activate(d0, handle, 1);
                printf("REENABLE ret=%d,%d\n", off, on);
                settle_ms(wait_ms);
            }
            if (ret < 0) break;
            for (j = 0; j < ret && j < count && j < 16; j++) {
                printf("EVENT %d %d version=%d sensor=%d type=%d reserved0=%d ts=%lld "
                       "accel_x=%g accel_y=%g accel_z=%g status_int8=%d data=",
                       i, j, buf[j].version, buf[j].sensor, buf[j].type, buf[j].reserved0,
                       (long long)buf[j].timestamp, buf[j].data[0], buf[j].data[1], buf[j].data[2],
                       (int)((const signed char*)&buf[j].data[3])[0]);
                print_data_hex(&buf[j]);
                printf("\n");
            }
        }

        if (activate) {
            ret = d0->activate(d0, handle, 0);
            printf("ACTIVATE handle=%d enable=0 ret=%d\n", handle, ret);
        }
    }

    ret = hwdev->close(hwdev);
    printf("CLOSE ret=%d\n", ret);
    return 0;
}
