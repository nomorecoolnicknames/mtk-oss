// SPDX-License-Identifier: Apache-2.0
/*
 * Runs the phone's own sensor library in the same emulated kernel as the replacement, so the two
 * traces can be compared. It uses only exported symbols: ImgSensorDrv is a singleton with
 * getInstance(), open(), featureControl(), setScenario() and close() (the mangled names come from
 * the library's .dynsym).
 *
 * The library needs a few symbols the Android 11 platform no longer has; they are provided by the
 * stub built beside this file, which aborts if anything really calls them. If the library cannot be
 * loaded at all, this program says so and exits 3, and tests/run.sh reports the stock side as not
 * run rather than pretending it matched.
 */
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void *(*get_instance_fn)(void);
typedef int (*open_fn)(int);
typedef int (*close_fn)(int);
typedef int (*feature_fn)(int /*socket*/, int /*feature id*/, unsigned char *, unsigned int *);
typedef int (*scenario_fn)(int /*scenario*/);

int main(void)
{
    void *lib;
    get_instance_fn get_instance;
    open_fn sensor_open;
    close_fn sensor_close;
    feature_fn feature_control;
    scenario_fn set_scenario;
    void *instance;
    unsigned int chip = 0xffffffffu;
    unsigned int len = sizeof(chip);

    lib = dlopen("libcam.halsensor.so", RTLD_NOW);
    if (lib == NULL) {
        printf("stock: dlopen failed: %s\n", dlerror());
        return 3;
    }
    get_instance = (get_instance_fn)dlsym(lib, "_ZN12ImgSensorDrv11getInstanceEv");
    sensor_open = (open_fn)dlsym(lib, "_ZN12ImgSensorDrv4openEi");
    sensor_close = (close_fn)dlsym(lib, "_ZN12ImgSensorDrv5closeEi");
    feature_control = (feature_fn)dlsym(
        lib, "_ZN12ImgSensorDrv14featureControlE30CAMERA_DUAL_CAMERA_SENSOR_ENUM24ACDK_"
             "SENSOR_FEATURE_ENUMPhPj");
    set_scenario =
        (scenario_fn)dlsym(lib, "_ZN12ImgSensorDrv11setScenarioE24SENSOR_DRIVER_SCENARIO_T");
    if (get_instance == NULL || sensor_open == NULL || feature_control == NULL ||
        sensor_close == NULL) {
        printf("stock: exported interface not found: %s\n", dlerror());
        return 3;
    }
    instance = get_instance();
    printf("stock: instance=%s\n", instance ? "yes" : "no");
    printf("stock: open(0) ret=%d\n", sensor_open(0));
    printf("stock: check_id ret=%d\n",
           feature_control(1 /* main socket */, 3040, (unsigned char *)&chip, &len));
    printf("stock: chip_id=0x%04x len=%u\n", chip, len);
    if (set_scenario)
        printf("stock: scenario ret=%d\n", set_scenario(0));
    printf("stock: close ret=%d\n", sensor_close(0));
    return 0;
}
