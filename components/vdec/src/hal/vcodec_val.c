// SPDX-License-Identifier: Apache-2.0
/*
 * The power, lock and ISR side of the stock libvcodec_utility.so: open
 * /dev/Vcodec, keep the decoder powered and its EMI (bandwidth) user counted,
 * take the hardware lock around a picture, wait for the decoder's interrupt.
 *
 * The ioctl numbers and the argument structures are the kernel's own
 * (videocodec_kernel_driver.h:14-44, val_types_private.h:126-134,
 * val_types_public.h:401-432); SPEC.md section 4 records each one and what the
 * kernel does with it (D1.c line references).
 *
 * One fd is opened here and used for every ioctl in this file and in
 * eHalCmdProc's lock/wait/unlock path.  That is what the stock code does: the
 * lock owner the kernel compares against is derived from the handle pointer the
 * caller passes, not from the fd, so a second fd would change nothing.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "vcodec_abi.h"
#include "vcodec_hal.h"

static int s_val_fd = -1;
static uint32_t s_dec_emi_users;

VAL_RESULT_T eHalHwPowerCtrl(VAL_VOID_T *a_pvHandle, VAL_POWER_T *a_prParam,
                             VAL_UINT32_T a_u4ParamSize)
{
    unsigned long req;

    if (!a_prParam || a_u4ParamSize != sizeof(*a_prParam))
        return VAL_RESULT_INVALID_PARAMETER;
    if (s_val_fd < 0)
        return VAL_RESULT_INVALID_DRIVER;
    a_prParam->pvHandle = a_pvHandle;
    a_prParam->u4HandleSize = sizeof(vc_hal_t);
    req = a_prParam->fgEnable ? VCODEC_INC_PWR_USER : VCODEC_DEC_PWR_USER;
    if (ioctl(s_val_fd, req, a_prParam) < 0)
        return VAL_RESULT_UNKNOWN_ERROR;
    return VAL_RESULT_NO_ERROR;
}

/*
 * The stock eValInit() takes a pointer whose first word is the driver type
 * (VAL_DRIVER_TYPE_T), not a handle: it logs "driver type = 0x%x" from it
 * (SPEC.md 4.1).  The kernel ignores the power structure's pvHandle.
 */
VAL_RESULT_T eValInit(VAL_HANDLE_T *a_phHalHandle)
{
    VAL_POWER_T power;
    int driver_type = a_phHalHandle ? (int)*a_phHalHandle : 0;

    if (s_val_fd >= 0)
        return VAL_RESULT_NO_ERROR;
    s_val_fd = open("/dev/Vcodec", O_RDWR);
    if (s_val_fd < 0)
        return VAL_RESULT_INVALID_DRIVER;
    memset(&power, 0, sizeof(power));
    power.pvHandle = NULL;
    power.u4HandleSize = 0;
    power.eDriverType = (VAL_DRIVER_TYPE_T)driver_type;
    power.fgEnable = 1;
    if (eHalHwPowerCtrl(power.pvHandle, &power, sizeof(power)) != VAL_RESULT_NO_ERROR) {
        close(s_val_fd);
        s_val_fd = -1;
        return VAL_RESULT_INVALID_DRIVER;
    }
    /* The decoder is now an EMI (memory bandwidth) user; DVFS keeps the
     * decoder clock up while this counter is non-zero (D1.c:1349-1394). */
    /* The kernel owns the EMI user counter and copies its new value back into
     * the word the caller passes; the stock library passes a zeroed local, so
     * the value it sends is always 0 (SPEC.md 4.1). */
    {
        uint32_t counter = 0;

        if (ioctl(s_val_fd, VCODEC_INC_DEC_EMI_USER, &counter) < 0)
            return VAL_RESULT_UNKNOWN_ERROR;
    }
    s_dec_emi_users++;
    return VAL_RESULT_NO_ERROR;
}

VAL_RESULT_T eValDeInit(VAL_HANDLE_T *a_phHalHandle)
{
    VAL_POWER_T power;
    int driver_type = a_phHalHandle ? (int)*a_phHalHandle : 0;

    if (s_val_fd < 0)
        return VAL_RESULT_NO_ERROR;
    if (s_dec_emi_users > 0) {
        uint32_t counter = 0;

        if (ioctl(s_val_fd, VCODEC_DEC_DEC_EMI_USER, &counter) == 0)
            s_dec_emi_users--;
    }
    memset(&power, 0, sizeof(power));
    power.pvHandle = NULL;
    power.u4HandleSize = 0;
    power.eDriverType = (VAL_DRIVER_TYPE_T)driver_type;
    power.fgEnable = 0;
    (void)eHalHwPowerCtrl(power.pvHandle, &power, sizeof(power));
    close(s_val_fd);
    s_val_fd = -1;
    return VAL_RESULT_NO_ERROR;
}

VAL_RESULT_T eVideoLockHW(VAL_HW_LOCK_T *a_prParam, VAL_UINT32_T a_u4ParamSize)
{
    if (!a_prParam || a_u4ParamSize != sizeof(*a_prParam) || s_val_fd < 0)
        return VAL_RESULT_UNKNOWN_ERROR;
    if (ioctl(s_val_fd, VCODEC_LOCKHW, a_prParam) < 0)
        return VAL_RESULT_UNKNOWN_ERROR;
    return VAL_RESULT_NO_ERROR;
}

VAL_RESULT_T eVideoUnLockHW(VAL_HW_LOCK_T *a_prParam, VAL_UINT32_T a_u4ParamSize)
{
    if (!a_prParam || a_u4ParamSize != sizeof(*a_prParam) || s_val_fd < 0)
        return VAL_RESULT_NO_ERROR;
    /* The stock function returns 0 on every path, including failure. */
    (void)ioctl(s_val_fd, VCODEC_UNLOCKHW, a_prParam);
    return VAL_RESULT_NO_ERROR;
}

VAL_RESULT_T WaitISR(VAL_HW_LOCK_T *a_prParam, VAL_UINT32_T a_u4ParamSize)
{
    if (!a_prParam || a_u4ParamSize != sizeof(VAL_ISR_T) || s_val_fd < 0)
        return VAL_RESULT_UNKNOWN_ERROR;
    if (ioctl(s_val_fd, VCODEC_WAITISR, a_prParam) < 0)
        /* The kernel reports a timeout as -2 and a signal as -ERESTARTSYS; the
         * stock wrapper maps every failure to ISR_TIMEOUT (SPEC.md 4.3). */
        return VAL_RESULT_ISR_TIMEOUT;
    return VAL_RESULT_NO_ERROR;
}

VAL_RESULT_T eVideoMMAP(VAL_MMAP_T *a_prParam, VAL_UINT32_T a_u4ParamSize)
{
    void *va;

    if (!a_prParam || a_u4ParamSize != sizeof(*a_prParam) || s_val_fd < 0)
        return VAL_RESULT_INVALID_PARAMETER;
    va = mmap(NULL, (size_t)a_prParam->u4MemSize, PROT_READ | PROT_WRITE, MAP_SHARED, s_val_fd,
              (off_t)(uintptr_t)a_prParam->pvMemPa);
    if (va == MAP_FAILED)
        return VAL_RESULT_INVALID_MEMORY;
    a_prParam->pvMemVa = va;
    return VAL_RESULT_NO_ERROR;
}

VAL_RESULT_T eVideoUnMMAP(VAL_MMAP_T *a_prParam, VAL_UINT32_T a_u4ParamSize)
{
    if (!a_prParam || a_u4ParamSize != sizeof(*a_prParam))
        return VAL_RESULT_INVALID_PARAMETER;
    if (a_prParam->pvMemVa)
        munmap(a_prParam->pvMemVa, (size_t)a_prParam->u4MemSize);
    a_prParam->pvMemVa = NULL;
    return VAL_RESULT_NO_ERROR;
}
