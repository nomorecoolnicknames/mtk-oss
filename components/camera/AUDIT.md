# camera — audit of the emulated kernel

`tests/emu.c` is the world the tests run in: it answers `open`, `ioctl` and `close` on
`/dev/kd_camera_hw`, `/dev/kd_camera_hw_bus2` and `/dev/camera-isp`. This file checks every answer it
gives against the kernel source, because two programs that agree in a wrong world prove nothing.

Two kinds of value appear below:

* **kernel facts** — the same on every phone of the family, cited to `file:line`;
* **phone facts** — chip ids, line/frame length, pixel clock, resolution. These come from the
  environment (`EMU_*`, filled by `tests/build.sh` from `devices/<phone>/camera/camera.conf`) and are
  checked against the sensor driver in the kernel tree, not hard-coded in the emulator.

## Sensor device

| Answer | Emulator | Kernel source |
|---|---|---|
| node names | `CAMERA_SENSOR_NODE_MAIN`/`_SUB2` | `kd_sensorlist.c:79-80`, nodes created at `:3049`, `:3248` |
| unknown path: real `open` | passes through | n/a |
| open fails when `EMU_FAIL_SENSOR_OPEN` is set | `-1`, `ENOENT` | stands in for a node that is missing because the device-tree i2c client never probed (`:3073`, `:3268`); the kernel then has no `/dev` entry at all, i.e. `open` fails with `ENOENT` |
| `SET_DRIVER` with index > 1 | `-1`, `EIO` | `kdSetDriver` returns `-EIO` for an entry whose `SensorInit` is NULL or past the table (`:1117-1127`); the table here has two entries (`kd_sensorlist.h:390-397`) |
| `SET_DRIVER` with socket 0 | slot disabled, no error | `socket == DUAL_CAMERA_NONE_SENSOR` skips the slot (`:1090`), the loop returns 0 |
| `SET_CURRENT` | stores the mask, no error | `kdSetCurrentSensorIdx` stores without validation (`:1142-1146`) |
| `SET_MCLK` | logs `on`, `freq`; no error | `kdSetSensorMclk` (`:2187-2208`); it returns the clock API's result, which for a valid `on`/`freq` is 0 |
| `T_OPEN` with mask 0 | success, no power | the power loop is gated by `g_CurrentSensorIdx` (`:719`) and `g_CurrentSensorIdx` is 0 until set (`:224`) |
| `T_OPEN` with a selected socket | "power … VCAMIO=1800000 VCAMA=2800000", then success | `kdCISModulePowerOn` (`camera_hw/kd_camera_hw.c:245`), SP0A09 branch `:476-519`: `ISP_MCLK1_EN(1)` (`:317`), `CAMPDN`/`CAMRST` off, `VCAMIO` 1800000 + 10 ms, `VCAMA` 2800000 + 10 ms, 5 ms, `CAMRST` on, `CAMPDN` on. No VCAMD and no VCAMAF on this path |
| slot order on power | last slot first | `for (i = KDIMGSENSOR_MAX_INVOKE_DRIVERS - 1; …)` (`:717`) |
| `T_CLOSE`, then close | power off, success | `adopt_CAMERA_HW_Close` → `kd_MultiSensorClose` (`:975-1022`); `CAMERA_HW_Release` also calls `checkPowerBeforClose` (`camera_hw/kd_camera_hw.c:216-242`) |
| `CHECK_ALIVE` | power on, probe, power off, success | `:1368-1432` |
| `FEATURE` unknown id | returns `17` | the sensor driver's `ERROR_SENSOR_FEATURE_NOT_IMPLEMENT` path; `adopt_CAMERA_HW_FeatureControl` returns the driver's code unchanged (`:2097`) |
| `FEATURE` CHECK_SENSOR_ID | writes the chip id, `len=4`, returns 0 | `get_imgsensor_id` writes the 4-byte id (`sp0a09mipi_Sensor.c:575-602`); the id is `0x0a09` (`kd_imgsensor.h:227`) |
| `FEATURE` with a small length | returns `7`, no write | `adopt_CAMERA_HW_FeatureControl` `kmalloc`s the caller's length (`:1840-1845`) and the driver refuses a short buffer with `ERROR_INVALID_PARA` |
| `FEATURE` GET_PERIOD | `line` low 16 bits, `frame` high, `len=4` | `feature_control` case writes `line_length` then `frame_length` as two `u16` (`sp0a09mipi_Sensor.c:1160-1164`) |
| `FEATURE` GET_PIXEL_CLOCK | `pclk`, `len=4` | `:1165-1169` |
| `FEATURE` SET_ESHUTTER/SET_GAIN | stores the value, `len` unchanged | `:1180-1200` region: the driver writes the sensor registers, the length is not modified |
| `CONTROL` scenario > 9 | returns `4` | `control()` returns `ERROR_INVALID_SCENARIO_ID` for an unknown scenario (`sp0a09mipi_Sensor.c:965-994`) |
| `CONTROL` NULL window/config | `-1`, `EFAULT` | `adopt_CAMERA_HW_Control` NULL checks (`:1768-1771`) |
| `GETINFO2` | zeros the 192-byte info block, fills the first six `u16` of the 108-byte resolution block | `adopt_CAMERA_HW_GetInfo2` copies the driver's blocks (`:1721`, `:1735`); the resolution tail is *not* written by the driver (`sp0a09mipi_Sensor.c:841-860` fills only the mode sizes), which is why the emulator leaves it zero and the test compares only what the driver sets |
| `GETINFO2` with a NULL pointer | `-1`, `EFAULT` | `:1577-1579` for the argument, and `copy_to_user` failure for a NULL user pointer |
| `SOCKET_POS` | main → `1`, main_2 → `2`, else `0xffffffff` | hard-coded mapping at `:1150-1169`, enum at `kd_imgsensor_define.h:1065-1068` |
| `0xc06c690a` (GETRESOLUTION) | `-1`, `ENOTTY` | no case for it in either switch (`:2841-2902`, compat `:2633-2790`), so the compat layer answers `-ENOIOCTLCMD` → `ENOTTY` |
| command `0xc00469ff` | `-1`, `EPERM` | `default:` arm of `CAMERA_HW_Ioctl` returns `-EPERM` (`:2901`) |

Not modelled, and why they do not weaken the tests: the I2C traffic inside `T_OPEN` (the emulator has
no sensor), the `mdelay`/`msleep` timings (they change nothing observable), the per-file-descriptor
counters `g_CamHWOpend{,2}` (they gate nothing a caller can see), and `SET_I2CBUS`/`SET_GPIO`/
`GET_ISP_CLK`, whose kernel bodies are commented out or inside `#if defined CONFIG_MTK_LEGACY` which
`kd_sensorlist.c:42` `#undef`s — they return 0 and do nothing, and the replacement does not use them.

## ISP device

| Answer | Emulator | Kernel source |
|---|---|---|
| `open /dev/camera-isp` | succeeds, `O_RDWR` or `O_RDONLY` | `ISP_open` (`:10947`); ioctls are refused only when `private_data` is NULL (`:9765`) |
| `REF_CNT GET/INC/DEC` | per-client counts, value written back | `ISP_REF_CNT_CTRL_FUNC` (`:3960-4020`) with the enum at `inc/camera_isp_D1.h:647-671` |
| `REF_CNT` with `id` out of range | `-1`, `EFAULT` | `ISP_REF_CNT_CTRL_FUNC` (`:4050-4052`): `id >= ISP_REF_CNT_ID_MAX` logs and returns `-EFAULT` |
| `REF_CNT` with an unknown `ctrl` | success, count unchanged | the same switch's `default:` arm does nothing (`:4012-4018`) and the count is copied back |
| `SET_USER_PID` | stores the pid | `:10288-10302` |
| `WAKELOCK` 1/0 | stores the state | `:9775-9805`, which takes or releases the ISP wake lock |
| `RESET_CAM_P1/P2/CAMSV/CAMSV2/BUF` | logs the unit, success | `ISP_ioctl` cases at `:9858-9907`, each `ISP_Reset` under the ISP lock |
| `WRITE_REG`/`READ_REG` with `count == 0` | success, no write | `ISP_WriteReg` `kmalloc`s the caller's count and writes that many pairs (`:3804-3875`); zero is a no-op, not an error. The replacement rejects a zero count itself, before the ioctl |
| `READ_REG` of an offset inside `ISP_RANGE` | the model's value for that offset: `0xa5000000 \| offset` unless the client stored something there | `ISP_ReadReg` reads `ISP_ADDR_CAMINF + Addr` for `Addr` inside `ISP_RANGE` (`:3386-3413`, `:135`, `:225`). The real value is the hardware's; the pattern exists so that a tool reading the wrong address produces a visible mismatch instead of a plausible number |
| `READ_REG` of the value the client stored through the mapped window | the stored value | the ioctl aperture and the mapping are the same physical registers: `ISP_ADDR_CAMINF + Addr` is `IMGSYS_BASE + 0x4000 + Addr`, i.e. window offset `0x4000 + Addr` (`:225`, `:227`). A store through the mapping is what a read of that offset must return |
| `READ_REG` of an offset past `ISP_RANGE` | `Val = 0`, ioctl returns 0 | the range check logs `Wrong address` and answers 0 without failing (`:3403-3409`) |
| `READ_REG` of an interrupt status register | the same offset pattern as any other register | the model has no interrupt source, so it cannot model a read-to-clear status register. On hardware those reads may consume the event; `SPEC.md` §9.4 explains why the capture tool leaves them out and what `-I` is for. A test of the tool's rule therefore checks which offsets it asks for, not what the registers answer |
| `READ_REG` with `EMU_FAIL_READ_REG` set | `-1`, `EFAULT` | the `put_user` failure path: a pointer the kernel cannot write back to fails the ioctl with `-EFAULT` (`:3409-3412`) |
| `mmap` of a window other than the ISP block | anonymous memory filled with `0xb1000000 \| address` | the windows are registers in the same IMGSYS aperture (`:124-133`); the pattern again makes a wrong offset visible |
| `mmap` with any protection | the model maps it writable, and logs the protection asked for | a real mapping keeps the caller's `prot` and is forced uncached (`:11273`); the model must write its pattern into the mapping, so it cannot honour a read-only request. The logged number is what the tests check a read-only tool against |
| `openat` of a path that is not a modelled node | the real `openat`, mode included | n/a - harness plumbing. A dropped mode would create a tool's output file with whatever was on the argument's stack slot |
| `BUFFER_CTRL` with `ctrl > 7` | success, nothing done | `ISP_Buf_CTRL_FUNC` (`:4613-6140`) has no `default:` arm; a value past `ISP_RT_BUF_CTRL_MAX` (`inc/camera_isp_D1.h:591-608`) falls out of the switch and returns 0 (`:6130-6133`) |
| `ED_QUEBUF_CTRL` | `-1`, `EINVAL` | the replacement does not use it; the pass-2 queue is not part of a first preview, and the emulator's refusal keeps it that way rather than approving a call nobody audited |
| other commands | `-1`, `ENOTTY` | `ISP_ioctl_compat` `default:` (`:10937-10938`) returns `-ENOIOCTLCMD`, which the syscall layer turns into `ENOTTY` |

### The register window, the ring and the interrupt

| Answer | Emulator | Kernel source |
|---|---|---|
| `mmap` of `0x15000000`, `0x15008000`, `0x10000000`, `0x1500c000`, `0x10215000`, `0x10211000` | anonymous memory of the requested length, recorded so the model can read back what the client stored; the ISP block's mapping is the one it keeps | `ISP_mmap` takes the offset as a *physical address* and admits exactly those six, each with its own length limit (`camera_isp_D1.c:11261-11336`, constants `:120-136`); everything else is `-EAGAIN` (`:11325-11327`) |
| `mmap` length past the window's limit | `-EAGAIN` | the same switch returns `-EAGAIN` when `length > <range>` (`:11280-11324`) |
| `mmap` on the sensor node | `-ENODEV` | `g_stCAMERA_HW_fops` has `open`, `release` and the two ioctl entries and no `mmap` (`kd_sensorlist.c:2986-2994`), so the kernel answers `-ENODEV` |
| `mmap` offset `0x10000` (the ring-buffer table) | not modelled; the replacement never asks for it | served by `mmap_kmem` (`:11229`, `:11267`) and it is the driver's own bookkeeping, not a frame channel (`:11250`) |
| `BUFFER_CTRL` `DMA_EN` | copies `_rt_dma_max_` = 22 bytes from `pExtend` and stores one activation flag per port | `:6094-6135`, `_rt_dma_max_` in `inc/camera_isp_D1.h:496-521` |
| `ENQUE` on a port that is not active | `-EFAULT` | `:5292-5306` |
| `ENQUE` when the ring holds 16 | `-EFAULT` | `:4134-4140`, `ISP_RT_BUF_SIZE` at `inc/camera_isp_D1.h:482` |
| `ENQUE` of an address already in the ring | the existing slot is marked empty, no new slot | `:4133-4160` |
| `ENQUE` with one empty buffer | the model writes `base_paddr` into the port's base register (0x7300 for IMGO) | `:4193-4214` |
| `DEQUE` while the viewfinder runs | `count = 1`, the slot at `read_idx`, timestamps from the frame counter | `:5625-5632`, `P1_DEQUE_CNT` at `inc/camera_isp_D1.h:480` |
| `DEQUE` with the viewfinder stopped and nothing filled | `-EFAULT` | `:5619-5620`, `:5829-5849` |
| `DEQUE` answer | written to `pExtend`, not `data_ptr` | `copy_to_user(rt_buf_ctrl.pExtend, ...)` (`:5837-5839`) |
| `DEQUE` with a NULL answer pointer | `-EFAULT` | the same `copy_to_user` fails |
| `WAIT_IRQ` with `user_number == 0` | `-ENOSYS`, and the trace says why | zero selects the v3 argument, which needs a user key (`:9961-9988`); the model refuses rather than pretend |
| `WAIT_IRQ` while the viewfinder is stopped | `-EFAULT` | a status bit that only the TG raises never arrives, so the wait times out (`:8118-8133`) |
| `WAIT_IRQ` for a status bit the model never raises | `-EFAULT` | same timeout path |
| `WAIT_IRQ` that succeeds | the model marks the buffer at `read_idx` filled and stamps it, then returns 0 | pass-1 done fills the ring slot (`ISP_DONE_Buf_Time`, `:6953-6958`, called from the handler at `:9213-9240`) |
| `WAIT_IRQ` when `EMU_NO_IRQ` is set | `-EFAULT` | the timeout path, forced |
| `REGISTER_IRQ_KEY` | answers key 1 | keys start at 1 because slot 0 belongs to the driver (`:7710-7800`) |
| what the client left in the window | printed at `munmap`: `TG_VF_CON`, `TG_GRAB_W/H`, `IMGO_BASE`, `IMGO_FBC`, `CAM_SW_CTL`, `TG1_CTL`, `EN1`, `TG1_DATA` | the first six are the kernel's own registers (`camera_isp.h`, §6-§7); the rest are the client's |
| a client that writes a kernel-owned register | visible in the digest: the model has no way to trap a store into ordinary memory | the rule is enforced by `src/program.c` before the store, and the test checks it there; a real kernel would take the register back at the next enqueue (`:4195`) |

The emulator models no register reset values: every register answers the offset pattern until
something is stored into it, so a capture in the model is stable frame to frame and a capture on the
phone will not be. That is the difference the `--stable` option of `tools/dump2program.py` exists for,
and it is why the tests check the addressing of a dump rather than its contents.

The emulator does not model the interrupt timeline (no timer, no SOF cadence), the `_MAGIC_NUM_ERR_HANDLING_`
counter checks, or the dual/`_D_` and CAMSV rings. A frame "arrives" whenever the client waits, which is
enough to test the protocol and not enough to test timing; `NOTES.md` says so.

## What the tests can and cannot conclude

* They can conclude that the replacement sends the kernel the commands the kernel defines, with the
  argument sizes and orders the kernel expects, and that its error paths agree with the driver's
  return values.
* They can conclude that the commands it sends exist in the phone's own libraries.
* They cannot conclude that a sensor answers on this phone: no I2C exists here, and the stock library
  side of the comparison does not run on this host (see `NOTES.md`).
* The emulated world is the family's kernel, not the phone: a phone whose kernel differs from this
  tree must re-run the audit against its own sources.
