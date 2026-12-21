# nvram: audit of the emulated kernel answers

The differential tests run the stock binaries and the replacements inside
`qemu-arm` with an emulated kernel preloaded.  None of the device nodes exist
in this environment, so every answer the emulator gives is a claim about a
kernel — and a harness that answers what the kernel would never answer proves
nothing.  This file checks each answer against the kernel source the phone
runs (3.18, `$MTKOSS_KERNEL_SRC`).

Two emulated kernels exist in this component:

- `tests/sandbox.c`, used by the libnvram/daemon/agent tests.  Its answers are
  audited in `SPEC.md` under "Test world audit" and asserted by
  `tests/run.sh`.
- `tests/hwm_sandbox.c`, the libhwm differential test's own shim
  (`tests/run_hwm.sh`).  Its answers are audited here.

## hwm_sandbox.c (libhwm test)

| emulator does | kernel does | verdict |
|---|---|---|
| `open("/dev/gsensor", O_RDONLY)` succeeds | the mir3da driver is built (`arch/arm64/configs/ct07_go_defconfig:225-226`) and registers the misc device named `"gsensor"` (`drivers/misc/mediatek/accelerometer/mir3da/mir3da_cust.c:81`, `:816-818`) | matches |
| ioctl `0x400c8506` (SET_CALI) on that fd: logs the 12 argument bytes, returns 0 | the number is `GSENSOR_IOCTL_SET_CALI` = `_IOW(0x85, 0x06, struct SENSOR_DATA)` (`drivers/misc/mediatek/hwmon/include/sensors_io.h:36`); the handler `mir3da_misc_ioctl` (`:608`) copies 12 bytes from user (`:750`, `sizeof(struct SENSOR_DATA)` = 12, `sensors_io.h:22-27`), rejects the call in suspend (`:756-760`, -EINVAL) and otherwise returns `mir3da_writeCalibration`'s result (`:766`) | matches on the probed, non-suspended, I2C-healthy path. **Not modelled:** -ENODEV when the chip never probed (`:618-622`), -EFAULT on a bad user pointer (`:635-640`, `:750-753`), -EINVAL in suspend, an I2C failure. Whether the chip probes on the owner's phone is unknown (SPEC.md "libhwm" Unknown) |
| ioctl `0x400c8507` (GET_CALI) on that fd: fills the buffer with `{1000, -1000, 12345}`, returns 0 | the number is `GSENSOR_IOCTL_GET_CALI` = `_IOW(0x85, 0x07, struct SENSOR_DATA)` (`sensors_io.h:37` — `_IOW`, not `_IOR`); the handler case is at `mir3da_cust.c:775`, calls `mir3da_readCalibration` (`:783`), scales by `GRAVITY_EARTH_1000 / sensitivity` (`:785-791`) and copies 12 bytes to user (`:792`) | the number and the 12-byte shape match. The **values** are an emulated success-path pattern, not a claim about real calibration data; both libraries convert the same bytes, so the comparison stays differential. Real values depend on the chip's calibration store, which no emulator here models |
| any other ioctl number on the gsensor fd returns -EINVAL | `mir3da_misc_ioctl` default case returns -EINVAL (`mir3da_cust.c:804-805`) | matches. The kernel's `access_ok` check per `_IOC_DIR` (`:626-640`) is not modelled; every pointer the test passes is valid, so no divergence |
| ioctl on any other fd returns -ENOTTY | `vfs_ioctl` returns -ENOTTY when the file has no `unlocked_ioctl` handler (`fs/ioctl.c:38-45`) | matches |
| `open("/dev/gyroscope")` and `open("/dev/als_ps")` fail with ENOENT | `CONFIG_CUSTOM_KERNEL_GYROSCOPE` and `CONFIG_CUSTOM_KERNEL_ALSPS` are not set (`ct07_go_defconfig:227,229`), so no driver registers those misc device names | matches |
| record files (`HWMON_ACC`/`HWMON_GYRO`/`HWMON_PS`) are real files in the redirected tree; the shim only redirects paths and logs | the record file format (12 data bytes + 0xAA marker + checksum) and the APRDCL layout are audited in `SPEC.md` "The record table and the file format"; the bytes come from the real filesystem, not from the emulator | matches; nothing about file contents is emulated |
| `HWM_FAULT=read` makes `__read_chk` on a HWMON fd fail with EIO; `HWM_FAULT=write` makes `write` on a HWMON fd fail with ENOSPC | fault injection, not a kernel answer: the same fault is applied to the stock blob and the replacement in the same run, so the comparison remains fair. The fault lives in `__read_chk`, not `read()`, because libnvram's own checksum loop uses plain `read()` and faulting it would fail `NVM_GetFileDesc` before libhwm's read is reached | fair by construction; no kernel claim |
| `FileOp_BackupToBinRegion_All()` is interposed with a fixed `false`, logged | libfile_op is still a stock blob; interposing it isolates this test to libhwm only. Its real behaviour (backup to the bin region) is out of scope here and listed as unknown in `SPEC.md` "libfile_op" | deliberate isolation, not a kernel claim; both sides get the same interposition |
| `sync()` is a logged no-op | `sync(2)` schedules writeback; the compared outputs (file contents after close, stdout, log) are unaffected | no observable divergence |
| `property_get("ro.hardware", …)` is answered from `$HWM_HARDWARE` (the device's `nvram.conf` value) | on the phone `ro.hardware` comes from the build; the stock libnvram uses it to find `/data/nvram/fstab.<hw>`. Both sides get the same answer | not a kernel answer; determinism only |
| `__android_log_print` is interposed to record priority, tag and message | on the phone these go to the log buffer; comparing priority/tag/format between the two libraries is the point of the test | not a kernel answer |
| `time()` is pinned via `$HWM_PIN_TIME` | determinism only, so two runs write identical bytes wherever a timestamp lands | not a kernel answer |

## k4.9 platform (Meizu M5c, `platform/mt6735-k4.9`)

The same tests run against the M5c stock blobs with
`MTKOSS_PLATFORM=mt6737m`; `tests/run.sh` then takes its k4.9 audit branch
and asserts the answers below against the M5c kernel tree.  The hwm_sandbox
model is selected by the platform header's `NVRAM_GSENSOR_MODEL_MC3410`.

| emulator does | kernel does | verdict |
|---|---|---|
| `open("/dev/gsensor")` succeeds, `open("/dev/gyroscope")` fails ENOENT, `open("/dev/als_ps")` succeeds | `CONFIG_MTK_MC3410_NEW=y` (`arch/arm64/configs/m5c_defconfig:1450`) registers misc device `"gsensor"` (`drivers/misc/mediatek/accelerometer/mc3410-new/mc3410.c:3257-3259`); `CONFIG_MTK_STK3X1X=y` (`:1452`) registers `"als_ps"` (`drivers/misc/mediatek/alsps/stk3x1x/stk3x1x.c:4867`); no gyroscope driver is built (`# CONFIG_CUSTOM_KERNEL_GYROSCOPE is not set`, `:1404`) | matches |
| ioctl SET_CALI logs the 12 argument bytes and accumulates them into a software calibration; GET_CALI returns the accumulated value | `mc3410.c:2914-2916` (`obj->cali_sw[...] += sensor_data...`), `:2943-2945` (GET_CALI reads `cali_sw`), storage zeroed at `:1391` | matches on the probed path. **Not modelled:** the -EINVAL cases (NULL argument, suspend state, `:2903`, `:2911-2912`, `:2939`), the hardware calibration write (`MC3XXX_WriteCalibration`, `:2923`) and its I2C failures |
| any other ioctl number on the gsensor fd returns ENOTTY | `mc3410.c:3101-3104` returns -ENOIOCTLCMD for unknown commands; the vfs reports that as ENOTTY (`fs/ioctl.c:44-45`) | matches |
| `MEMGETINFO`/`MEMERASE` on the NVRAM block partitions answer with the 3.18 dum-char geometry and 0xFF-fill | **no driver in the 4.9 tree answers these ioctls for those partitions**: the dum-char driver is absent, only `drivers/mtd/mtdchar.c:712,726` implements them, and no MTD chip or char driver is enabled (`m5c_defconfig:1097-1161`) | **modeled superset, not kernel-verified.** The test world keeps the 3.18 emulation so stock and replacement see identical answers and the differential comparison stays valid; `tests/run.sh` prints NOTE lines instead of PASSes for these two. On the phone the ioctls would fail; what the stock blob does then is unknown and would be settled by an on-phone adb run |

The k4.9 `sandbox.c` answers that are unchanged from 3.18 (AUXADC node and
ioctls, boot_mode sysfs, `/data/nvram` symlink) are cited in
`platform/mt6735-k4.9/nvram_kernel.h` and asserted by the same k4.9 audit
branch; the AUXADC driver moved from `mt_auxadc.c` to
`drivers/misc/mediatek/auxadc/mtk_auxadc.c` and the boot driver from
`mt_boot_common.c` to `drivers/misc/mediatek/boot/mtk_boot_common.c`.

## What this audit does not cover

- The gyroscope and ALSPS ioctl numbers (`sensors_io.h:245-247`, `:283-284`)
  are verified against the header only: no driver for them is built in this
  kernel, so no live handler could be checked.  Their entry points are
  exercised only through the ENOENT open path.
- The mir3da success path assumes the chip probed and answers I2C.  On a phone
  where it did not, every gsensor ioctl returns -ENODEV
  (`mir3da_cust.c:618-622`); the replacement handles that identically to the
  blob because the error path is in the shared code, but it was not
  differentially tested against a live -ENODEV answer.
