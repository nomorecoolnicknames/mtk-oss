// SPDX-License-Identifier: Apache-2.0
/*
 * muxreport - drive the MediaTek CCCI modem state machine.
 *
 * One ioctl on a CCCI character device per invocation.  The device, request
 * and argument depend on the case number, the MD enable properties and the
 * CCCI port version.  See SPEC.md, "muxreport".
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cutils/properties.h>
#include <log/log.h>

#include <ccci_abi.h>
#include <ccci_framework.h>
#include <ccci_ports.h>
#include <ccci_sysfs.h>
#include "ccci_port_table_generated.h"

#define TAG "RIL_Mux"

static int md_type(void) {
    char buf[4];
    int fd;
    int n;

    fd = open(CCCI_SYSFS_VERSION, O_RDONLY);
    if (fd < 0) return 1;
    n = read(fd, buf, 2);
    close(fd);
    if (n <= 0) return 0;
    return buf[0] - '0';
}

static int md_enable(const char* prop) {
    char buf[PROP_VALUE_MAX];

    memset(buf, 0, sizeof(buf));
    property_get(prop, buf, "0");
    return atoi(buf) == 1;
}

static int md1_enable(void) {
    return md_enable(CCCI_PROP_MD1_ENABLE);
}

static int md2_enable(void) {
    return md_enable(CCCI_PROP_MD2_ENABLE);
}

static int md5_enable(void) {
    return md_enable(CCCI_PROP_MD5_ENABLE);
}

static const char* md5_dev(void) {
    return md_type() == 5 ? CCCI_PORT_MD5_EMD_CTL1 : CCCI_PORT_MD5_EEMCS_MUXRP;
}

static int md_id_for_index(int index) {
    switch (index) {
        case 9:
        case 14:
            return 3;
        case 10:
        case 15:
            return 4;
        case 11:
        case 16:
            return 5;
        case 12:
        case 17:
            return 6;
        case 13:
        case 18:
            return 7;
    }
    return -1;
}

static int md_ioctl(unsigned int request, int index) {
    const char* dev;
    const char* what = NULL;
    char path[32];
    int id = -1;
    unsigned int bit;
    int fd;
    int ret;

    memset(path, 0, sizeof(path));

    if ((unsigned int)(index - 1) > 17) goto not_supported;

    bit = 1u << (index - 1);
    if (bit & 0x3ff0fu) {
        if (md1_enable()) {
            switch (md_type()) {
                case 1:
                    dev = CCCI_PORT_MD1_UEM_TX;
                    break;
                case 2:
                    dev = CCCI_PORT_MD1_IOCTL0_SYS1;
                    break;
                case 3:
                case 5:
                    dev = CCCI_PORT_MD1_IOCTL0_SYS2;
                    break;
                default:
                    dev = NULL;
                    break;
            }
            what = "MD1 IOCTL [%s, %d, %d]";
        } else if (md5_enable()) {
            dev = md5_dev();
            what = "MD5 IOCTL [%s, %d, %d]";
        } else {
            LOG_PRI(ANDROID_LOG_DEBUG, TAG, "Invalid MD option! request: %d, index: %d", request,
                    index);
            return -1;
        }
    } else if (bit & 0xf0u) {
        if (md2_enable()) {
            dev = CCCI_PORT_MD2_IOCTL0;
            what = "MD2 IOCTL [%s, %d, %d]";
        } else if (md5_enable()) {
            dev = md5_dev();
            what = "MD5 IOCTL [%s, %d, %d]";
        } else {
            LOG_PRI(ANDROID_LOG_DEBUG, TAG, "Invalid MD option! request: %d, index: %d", request,
                    index);
            return -1;
        }
    } else {
    not_supported:
        LOG_PRI(ANDROID_LOG_DEBUG, TAG, "Not supported request and index [%d, %d]", request, index);
        goto open_node;
    }

    if (dev && !strcmp(dev, CCCI_DEV_NULL)) dev = NULL;
    snprintf(path, sizeof(path), "%s", dev);
    LOG_PRI(ANDROID_LOG_DEBUG, TAG, what, path, request, index);

open_node:
    fd = open(path, O_RDWR | O_NONBLOCK);
    if (fd < 0) {
        LOG_PRI(ANDROID_LOG_DEBUG, TAG, "id=%d with index=%d", fd, index);
        __android_log_assert(NULL, TAG, "ASSERT!!!!");
    }

    id = md_id_for_index(index);
    ret = ioctl(fd, request, &id);
    LOG_PRI(ANDROID_LOG_DEBUG, TAG, "ret_val=%d with index=%d", ret, index);
    close(fd);
    return ret;
}

static void stop_modem(int index) {
    puts("Stop modem");
    md_ioctl(CCCI_IOC_SEND_STOP_MD_REQUEST, index);
}

static void start_modem(int index) {
    puts("Start modem");
    md_ioctl(CCCI_IOC_SEND_START_MD_REQUEST, index);
}

static void switch_modem(int ccci_case) {
    LOG_PRI(ANDROID_LOG_DEBUG, TAG, "Switch modem, case=%d\n", ccci_case);
    if (md_ioctl(CCCI_IOC_RELOAD_MD_TYPE, ccci_case)) {
        LOG_PRI(ANDROID_LOG_DEBUG, TAG, "Reload modem fail\n");
        return;
    }
    property_set(CCCI_PROP_MUX_REPORT_CASE, CCCI_MUX_REPORT_CASE_RESET);
    if (md_ioctl(CCCI_IOC_MD_RESET, 2))
        LOG_PRI(ANDROID_LOG_DEBUG, TAG, "Switch modem fail\n");
    else
        LOG_PRI(ANDROID_LOG_DEBUG, TAG, "Switch modem success\n");
}

static void reload_modem(int ccci_case) {
    LOG_PRI(ANDROID_LOG_DEBUG, TAG, "Reload modem image, case=%d\n", ccci_case);
    if (md_ioctl(CCCI_IOC_RELOAD_MD_TYPE, ccci_case))
        LOG_PRI(ANDROID_LOG_DEBUG, TAG, "Reload modem fail\n");
    else
        LOG_PRI(ANDROID_LOG_DEBUG, TAG, "Reload modem success\n");
}

int main(int argc, char** argv) {
    char prop[PROP_VALUE_MAX];
    int ccci_case;
    int md1, md2, md5;

    if (argc > 1) {
        ccci_case = atoi(argv[1]);
    } else {
        memset(prop, 0, sizeof(prop));
        property_get(CCCI_PROP_MUX_REPORT_CASE, prop, "");
        ccci_case = atoi(prop);
    }

    LOG_PRI(ANDROID_LOG_DEBUG, TAG, "Invoke mux app mechanism with case=%d\n", ccci_case);
    printf("Invoke mux app mechanism with case=%d\n", ccci_case);

    md1 = md1_enable();
    md2 = md2_enable();
    md5 = md5_enable();
    LOG_PRI(ANDROID_LOG_DEBUG, TAG, "MD info: MD1:%d MD2:%d MD5:%d\n", md1, md2, md5);

    if (!md1_enable() && !md2_enable() && !md5_enable()) {
        LOG_PRI(ANDROID_LOG_DEBUG, TAG,
                "Invoke mux app mechanism not supported due for WIFI only projects");
        return 0;
    }

    if (ccci_case < 1 || ccci_case > 18) {
        if (argc > 1) printf("Invalid muxreport with case=%d", ccci_case);
        LOG_PRI(ANDROID_LOG_DEBUG, TAG, "Invalid muxreport with case=%d", ccci_case);
        return 0;
    }

    switch (ccci_case) {
        case 1:
            md_ioctl(CCCI_IOC_FORCE_MD_ASSERT, 1);
            break;
        case 2:
            md_ioctl(CCCI_IOC_MD_RESET, 2);
            break;
        case 3:
        case 7:
            stop_modem(ccci_case);
            break;
        case 4:
        case 8:
            start_modem(ccci_case);
            break;
        case 5:
            if (md2_enable() || md5_enable()) {
                md_ioctl(CCCI_IOC_FORCE_MD_ASSERT, 5);
            } else {
                LOG_PRI(ANDROID_LOG_DEBUG, TAG, "Not support mux app mechanism with case=%d\n", 5);
                printf("Not support mux app mechanism with case=%d\n", 5);
            }
            break;
        case 6:
            property_set(CCCI_PROP_MUX_REPORT_CASE, CCCI_MUX_REPORT_CASE_SWITCH);
            md_ioctl(CCCI_IOC_MD_RESET, 6);
            break;
        case 9:
        case 10:
        case 11:
        case 12:
        case 13:
            switch_modem(ccci_case);
            break;
        default:
            reload_modem(ccci_case);
            break;
    }

    return 0;
}
