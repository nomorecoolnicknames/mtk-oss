// SPDX-License-Identifier: Apache-2.0
/*
 * Probe the MediaTek connectivity combo chip, hand its id to the kernel and
 * let the kernel bring the connectivity drivers up.  Replaces the stock
 * wmt_loader; SPEC.md sections 1-8 give the contract and the evidence.
 *
 * The kernel side is drivers/misc/mediatek/connectivity/common/common_detect
 * (the wmtdetect detect driver).  This program does not load kernel
 * modules: the kernel is built with -DMTK_WCN_REMOVE_KERNEL_MODULE and
 * COMBO_IOCTL_DO_MODULE_INIT runs the built-in driver init instead.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <unistd.h>

#include <cutils/properties.h>
#include <log/log.h>

#include <connectivity.h>
#include <connectivity_loader_tables.h>

#ifdef LOG_TAG
#undef LOG_TAG
#endif
#define LOG_TAG "wmt_loader"

static int loader_fd = -1;

static int is_chip_id_valid(int chipid) {
    size_t i;

    for (i = 0; i < CONNECTIVITY_KNOWN_CHIP_ID_COUNT; i++) {
        if ((int)connectivity_known_chip_ids[i] == chipid) {
            ALOGI("is_chipId_vaild: %d :0x%x!", (int)i, chipid);
            return 0;
        }
    }
    return -1;
}

static int open_loader_dev(void) {
    int fd;
    int count = 0;

    for (;;) {
        fd = open(CONNECTIVITY_WMT_DETECT_DEV, O_RDWR | O_NOCTTY);
        if (fd >= 0) return fd;
        count++;
        ALOGI("Can't open device node(%s) count(%d)", CONNECTIVITY_WMT_DETECT_DEV, count);
        usleep(300000);
    }
}

/*
 * One power-on / detect / power-off round.  Returns the chip id the kernel
 * reported and sets *no_ext_chip when no external combo chip answered.
 * The stored chip id is passed to the power-on request (SPEC.md section 4.3).
 */
static int probe_once(int fd, int chip_id, int* no_ext_chip, int* link_ok) {
    int ret;

    ret = ioctl(fd, COMBO_IOCTL_EXT_CHIP_PWR_ON, chip_id);
    if (ret) {
        ALOGI("external combo chip power on failed");
        *no_ext_chip = 1;
    } else {
        ret = ioctl(fd, COMBO_IOCTL_EXT_CHIP_DETECT, 0);
        /* -1 on error, 0 when a chip answered, 1 when none did; any
         * non-zero value means absent (SPEC.md section 4.3). */
        *no_ext_chip = (ret != 0);
    }

    *link_ok = !*no_ext_chip;
    return chip_id;
}

static int do_kernel_module_init(int fd, int chip_id) {
    int ret;

    if (fd < 0) {
        ALOGI("invalid gLoaderFd: %d", fd);
        return -1;
    }
    ret = ioctl(fd, COMBO_IOCTL_MODULE_CLEANUP, chip_id);
    if (ret) {
        ALOGI("do WMT-DETECT module cleanup failed: %d", ret);
        return -2;
    }
    ret = ioctl(fd, COMBO_IOCTL_DO_MODULE_INIT, chip_id);
    if (ret) {
        ALOGI("do kernel module init failed: %d", ret);
        return -3;
    }
    ALOGI("do kernel module init succeed: %d", ret);
    return 0;
}

/* Map the reported SOC revision to the module family the kernel knows (SPEC.md
 * section 4.5); the alias table is device data. */
static int to_module_family(int chip_id) {
    size_t i;

    for (i = 0; i < sizeof(connectivity_loader_aliases) / sizeof(connectivity_loader_aliases[0]);
         i++) {
        if ((int)connectivity_loader_aliases[i].from == chip_id)
            return (int)connectivity_loader_aliases[i].to;
    }
    return chip_id;
}

int main(void) {
    char chip_id_str[PROPERTY_VALUE_MAX] = {0};
    char ready[PROPERTY_VALUE_MAX] = {0};
    int chip_id;
    int no_ext_chip = -1;
    int prop_len;
    int ret;

    loader_fd = open_loader_dev();

    prop_len = property_get(CONNECTIVITY_PROP_CHIP_ID, chip_id_str, NULL);
    chip_id = (int)strtoul(chip_id_str, NULL, 16);

    if (prop_len != 0 && is_chip_id_valid(chip_id) == 0) {
        ALOGI("key:(%s)-value:(%s),chipId:0x%04x,iRet(%d)", CONNECTIVITY_PROP_CHIP_ID, chip_id_str,
              chip_id, prop_len);

        if (chip_id == CONNECTIVITY_EXT_COMBO_CHIP_ID) {
            /* An external combo chip was recorded by a previous run.  Re-run
             * the probe up to ten times in case the last attempt was cut short
             * by an abnormal power off, so the link is powered and autok'd at
             * least once.  The stored id is never replaced here: if the chip
             * has gone away the loader keeps asking the kernel for 0x6630
             * (SPEC.md section 4.4).
             */
            int retry = 10;
            int link_ok;

            do {
                no_ext_chip = -1;
                probe_once(loader_fd, chip_id, &no_ext_chip, &link_ok);

                if (no_ext_chip) {
                    ALOGI("no external combo chip detected");
                } else {
                    ALOGI("external combo chip detected");
                    chip_id = ioctl(loader_fd, COMBO_IOCTL_GET_CHIP_ID, 0);
                    ALOGI("chipid (0x%x) detected", chip_id);
                }

                if (link_ok) {
                    ret = ioctl(loader_fd, COMBO_IOCTL_DO_SDIO_AUDOK, chip_id);
                    if (ret)
                        ALOGI("do SDIO3.0 autok failed");
                    else
                        ALOGI("do SDIO3.0 autok succeed");
                }

                ret = ioctl(loader_fd, COMBO_IOCTL_EXT_CHIP_PWR_OFF, 0);
                if (ret)
                    ALOGI("external combo chip power off failed");
                else
                    ALOGI("external combo chip power off succeed");

                if (!no_ext_chip && chip_id == -1) {
                    retry--;
                    ALOGI("chipId detect failed, retrying, left retryCounter:%d", retry);
                    usleep(500000);
                } else {
                    break;
                }
            } while (retry > 0);
        }
    } else {
        int link_ok = 0;

        chip_id = probe_once(loader_fd, chip_id, &no_ext_chip, &link_ok);

        if (no_ext_chip) {
            ALOGI("no external combo chip detected, get current soc chipid");
            chip_id = ioctl(loader_fd, COMBO_IOCTL_GET_SOC_CHIP_ID, 0);
            ALOGI("soc chipid (0x%x) detected", chip_id);
        } else {
            ALOGI("external combo chip detected");
            chip_id = ioctl(loader_fd, COMBO_IOCTL_GET_CHIP_ID, 0);
            ALOGI("chipid (0x%x) detected", chip_id);
        }

        snprintf(chip_id_str, sizeof(chip_id_str), "0x%04x", chip_id);
        ret = property_set(CONNECTIVITY_PROP_CHIP_ID, chip_id_str);
        if (ret)
            ALOGI("set property(%s) to %s failed,iRet:%d, errno:%d", CONNECTIVITY_PROP_CHIP_ID,
                  chip_id_str, ret, errno);
        else
            ALOGI("set property(%s) to %s succeed.", CONNECTIVITY_PROP_CHIP_ID, chip_id_str);

        if (link_ok) {
            if (ioctl(loader_fd, COMBO_IOCTL_DO_SDIO_AUDOK, chip_id))
                ALOGI("do SDIO3.0 autok failed");
            else
                ALOGI("do SDIO3.0 autok succeed");
        }
        /* The power-off result decides the message (SPEC.md section 4.5). */
        if (ioctl(loader_fd, COMBO_IOCTL_EXT_CHIP_PWR_OFF, 0))
            ALOGI("external combo chip power off failed");
        else
            ALOGI("external combo chip power off succeed");
    }

    ioctl(loader_fd, COMBO_IOCTL_SET_CHIP_ID, chip_id);

    ret = unlink(CONNECTIVITY_STP_WIFI_DEV);
    ALOGI("remove wmtWifi returns:%d, errno:%d", ret, errno);

    ret = do_kernel_module_init(loader_fd, to_module_family(chip_id));
    if (loader_fd >= 0) {
        close(loader_fd);
        loader_fd = -1;
    }
    (void)ret;

    /* The connectivity driver and thermal manager create these procfs entries;
     * missing entries are normal on Android 11. */
    if (chown(CONNECTIVITY_PROC_WMT_DBG, CONNECTIVITY_AID_SHELL, CONNECTIVITY_AID_SYSTEM) == -1 ||
        chown(CONNECTIVITY_PROC_WMT_AEE, CONNECTIVITY_AID_SHELL, CONNECTIVITY_AID_SYSTEM) == -1)
        ALOGI("chown wmt_dbg or wmt_aee fail:%s", strerror(errno));
    if (chown(CONNECTIVITY_PROC_WMT_TM, 0, CONNECTIVITY_AID_SYSTEM) == -1)
        ALOGI("chown wmt_tm fail:%s", strerror(errno));

    prop_len = property_get(CONNECTIVITY_PROP_DRIVER_READY, ready, NULL);
    if (prop_len <= 0 || strcmp(ready, "yes") == 0)
        ALOGI("get property(%s) failed iRet:%d or property is %s", CONNECTIVITY_PROP_DRIVER_READY,
              prop_len, ready);

    snprintf(ready, sizeof(ready), "%s", "yes");
    ret = property_set(CONNECTIVITY_PROP_DRIVER_READY, ready);
    if (ret)
        ALOGI("set property(%s) to %s failed iRet:%d", CONNECTIVITY_PROP_DRIVER_READY, ready, ret);
    else
        ALOGI("set property(%s) to %s succeed", CONNECTIVITY_PROP_DRIVER_READY, ready);

    return ret;
}
