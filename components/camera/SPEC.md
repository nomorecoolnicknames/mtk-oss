# camera — specification

What the closed camera stack of the Ctyon CT07 does with the kernel, and the smallest part of it
that this component replaces. Kernel references are `file:line` in the MediaTek 3.18 tree
(`drivers/misc/mediatek/...`); binary references are `library+0xADDR`, the address of the constant or
function the claim is about, read from the phone's own `system/lib`. Uncertain statements say so.

- The ABI values are in `platform/mt6735-k3.18/camera_sensor.h` and `camera_isp.h`, one line per
  value with its source.
- What is implemented today, and what is not, is in `NOTES.md`.
- The emulated kernel used by the tests is checked against the kernel source in `AUDIT.md`.

## 1. The board

| Fact | Evidence |
|---|---|
| Two sensors, both MIPI RAW: `sp0a09_mipi_raw` (main) and `sp0a09s_mipi_raw` (second) | kernel defconfig `arch/arm64/configs/ct07_go_defconfig:185`: `CONFIG_CUSTOM_KERNEL_IMGSENSOR="sp0a09_mipi_raw sp0a09s_mipi_raw"` |
| Chip ids `0x0a09` and `0x0a0b`, driver names `sp0a09mipiraw`, `sp0a09smipiraw` | `imgsensor/inc/kd_imgsensor.h:227-228, 370-371`; and the same pair in the phone's `libcameracustom.so` (`SensorList` at 0x4ec224, read by `tools/camera-extract.py`) |
| Both are 640x480 at 30 fps in every mode, 12 MHz pixel clock, line 806, frame 499, one MIPI lane, 24 MHz MCLK | `imgsensor/src/mt6735/sp0a09_mipi_raw/sp0a09mipi_Sensor.c:56-121, 138-146`; identical in `sp0a09s_mipi_raw/sp0a09smipi_Sensor.c` |
| No autofocus (`dummy_lens`), constant-torch flashlight only | defconfig `:269-274` |
| JPEG and CMDQ present, MDP has no device of its own | defconfig `:190, 195`; §5 |

`libcameracustom.so` on this phone carries tables for exactly these two parts and no other vendor's;
`tools/camera-extract.py` prints its `SensorList`, and `tests/run.sh` fails if the device's
`camera.conf` disagrees with it.

## 2. The path a preview needs

```
HAL                kernel                                   hardware
---                ------                                   --------
open /dev/kd_camera_hw ─────► CAMERA_HW_Open                 -
SET_DRIVER(idx)   ──────────► kdSetDriver selects sensor      -
SET_CURRENT(mask) ──────────► g_CurrentSensorIdx              -
SET_MCLK(on,freq) ──────────► CAMTG parent = UNIVPLL         sensor clock
T_OPEN            ──────────► rails, MCLK gate, i2c probe,    SP0A09 powered
                              start-up register table
CHECK_SENSOR_ID   ──────────► i2c read of the chip id         0x0a09 / 0x0a0b
X_CONTROL(preview) ─────────► sensor mode table               streaming mode loaded
GET_PERIOD/PCLK   ──────────► sensor state                    frame timing
open /dev/camera-isp ───────► ISP_open                        -
REF_CNT INC       ──────────► ISP clocked                     -
mmap 0x15000000   ──────────► ISP register window             -
(write ISP registers, enqueue buffers, wait for VS/EXP_DONE)  ISP DMA writes frames
```

The register contents are written by userspace: the stock driver layer maps the ISP block and stores
into it (`libcamdrv.so` maps `0x15000000` and exports `IspDrv::mpIspVirRegMap`, which
`libimageio_plat_drv.so` also reads). §6 is the order of the whole pipe, §7 the interrupt and dequeue
protocol, and §8 the one part of it this component does not contain.

## 3. Sensor control, `/dev/kd_camera_hw`

### 3.1 Nodes and identity

`CAMERA_HW_DRVNAME1 "kd_camera_hw"`, `CAMERA_HW_DRVNAME2 "kd_camera_hw_bus2"`
(`imgsensor/src/mt6735/kd_sensorlist.c:79-80`). Nodes are dynamic char devices created by
`device_create` under classes `sensordrv`/`sensordrv2` (`:3043, :3049, :3242, :3248`), each with its
own `cdev` (`:3005-3035`, `:3201-3234`); the `MKDEV(250,0)` initialiser at `:187` is overwritten
before use, so the major is not 250. Both nodes share the same `file_operations` bodies
(`:2986-2994`, `:3179-3188`) and therefore the same sensor state: which node a caller opens changes
only which open counter moves.

Everything is serialised by `kdCam_Mutex` (`:206`, taken at `:2807`), including the I2C bursts inside
the power-on path.

### 3.2 Ioctl dispatch

`CAMERA_HW_Ioctl` (`:2796`) copies `_IOC_SIZE(cmd)` bytes in and out around a `switch`, so every
`_IOWR` command is a structure in, a structure back. The 32-bit userspace reaches
`CAMERA_HW_Ioctl_Compat` first (`:2633`, `.compat_ioctl` at `:2992`): five commands are converted
(5, 10, 15, 20, 65), twelve are forwarded unchanged, everything else is `-ENOIOCTLCMD` → `ENOTTY`
(`:2633-2790`).

Consequences a caller must live with:

* `KDIMGSENSORIOC_X_GETRESOLUTION` (`_IOWR('i',10,ACDK_SENSOR_RESOLUTION_INFO_STRUCT)` = 0xc06c690a)
  is defined but has no case in either switch, so a 32-bit caller always gets `ENOTTY`. Use
  `X_GETRESOLUTION2` (0xc008690a) or `X_GETINFO2`.
* An unknown command that does reach the driver returns `-EPERM` (`:2901`), not `ENOTTY`.
* A feature request returns the sensor driver's own code as a **positive** value (`:2097`);
  `17` is "not implemented", `16` "no sensor answered", `7` "bad parameter".
* The compat conversion of `X_GETINFO` fills `pConfig[0..1]` from `pInfo[0..1]` (`:2460-2461`), so the
  56-byte config copy lands on top of the first bytes of the 144-byte info block. A 32-bit caller
  must not read `pInfo` below offset 0x38; `X_GETINFO2` has no such defect.

### 3.3 Order, and why it is not free

`T_OPEN` (`:2844`) calls `adopt_CAMERA_HW_Open` (`:1326`) → `kd_MultiSensorOpen` (`:707`). For each
enabled driver slot whose socket bit is in `g_CurrentSensorIdx` (`:719`) it powers the module
(`kdCISModulePowerOn`, `:723`), waits 10 ms (`:730`), selects the I2C bus (`:741-750`) and calls the
sensor's `open()` (`:757`), which probes the chip id over `i2c_addr_table` and writes the start-up
register table (`sp0a09mipi_Sensor.c:621-670`). Anything missing from that gate means `T_OPEN`
succeeds while doing nothing: `g_CurrentSensorIdx` starts at 0 (`:224`), so a caller that skips
`X_SET_CURRENT_SENSOR` gets a silent no-op and an id probe that answers `0xffffffff`.

`X_SET_DRIVER` (`kdSetDriver`, `:1065-1140`) is what maps a socket to an entry of `kdSensorList`
(`kd_sensorlist.h:124-452`, two live entries in this configuration, `:390-397`). Each `u32` is
`socket << 16 | index` (`:1086-1088`); an index past the end is silently skipped and the call returns
`-EIO` only for a NULL entry (`:1117-1127`).

The power-up sequence itself, for these sensors (`kdCISModulePowerOn`,
`camera_hw/kd_camera_hw.c:245`, SP0A09 branch at `:476-519`):

1. `ISP_MCLK1_EN(1)` — MCLK gate on (bit 29 of `ISP_ADDR+0x4200`, `camera_isp_D1.c:12258-12286`),
   for every slot (`kd_camera_hw.c:317`);
2. `CAMPDN` off, `CAMRST` off (`:481-487`);
3. `VCAMIO` 1.8 V, 10 ms (`:488-492`), then `VCAMA` 2.8 V, 10 ms (`:494-498`);
4. the other socket's `CAMPDN`/`CAMRST` held off, 5 ms (`:500-511`);
5. `CAMRST` on, then `CAMPDN` on, which is low on this board (`:512-518`, polarity table at
   `:272, :283`).

No VCAMD and no VCAMAF on this path.

There is no `SENSOR_FEATURE_OPEN`: power is a side effect of `T_OPEN` and of `T_CHECK_IS_ALIVE`
(`:1368-1432`, which powers, probes, appends the name to `/proc/driver/camera_info` and powers off).

The MCLK *rate* is not chosen by the driver: `X_SET_MCLK_PLL` (`kdSetSensorMclk`, `:2187-2208`) only
re-parents `TOP_CAMTG_SEL` to `UNIVPLL_D26` (48 MHz group) or `UNIVPLL2_D2` (52 MHz group). A caller
that wants a stable clock issues it before `T_OPEN`.

### 3.4 Failure answers

| Situation | ioctl return | errno |
|---|---|---|
| sensor open failed | `-EIO` | `EIO` |
| bad driver index / NULL entry | `-EIO` | `EIO` |
| NULL pointer in GETINFO/GETINFO2/CONTROL/FEATURE | `-EFAULT` | `EFAULT` |
| unknown command at the driver | `-EPERM` | `EPERM` |
| unknown command, 32-bit caller | `-1` | `ENOTTY` |
| sensor-level failure | positive code | untouched |

`T_CLOSE` (`:2104`) closes the sensor and switches the rails off; closing the descriptor also
force-disables the rails through `checkPowerBeforClose` (`camera_hw/kd_camera_hw.c:216-242`), which
takes them away from any other client of the same module. There is no per-client ownership anywhere in
this driver.

### 3.5 What this component does

`src/sensor.c` implements exactly the sequence above: `cam_sensor_open_dev`,
`cam_sensor_set_driver`, `cam_sensor_set_current`, `cam_sensor_set_mclk`, `cam_sensor_power_on`,
`cam_sensor_check_id`, `cam_sensor_get_info2`, `cam_sensor_get_period`, `cam_sensor_get_pclk`,
`cam_sensor_set_scenario`, `cam_sensor_set_shutter`, `cam_sensor_set_gain`, `cam_sensor_socket_position`,
`cam_sensor_power_off`.

## 4. The ISP device, `/dev/camera-isp`

### 4.1 Shape

`ISP_DEV_NAME "camera-isp"` (`cameraisp/src/mt6735/camera_isp_D1.c:115`), magic `'k'`
(`inc/camera_isp_D1.h:30`), commands `ISP_CMD_*` (`:849-887`). The built variant is D1
(`cameraisp/src/mt6735/Makefile:10-21`; `camera_isp_D2.c` is for MT6735M only).

`ISP_ioctl` (`:9746`) is a switch over the command with `copy_from_user`/`copy_to_user` per case;
`ISP_ioctl_compat` (`:10623`) converts the pointer-bearing structures and forwards the rest
(`:10930-10938`). A 32-bit caller therefore uses the small (`compat_`) sizes:

| command | value | argument |
|---|---|---|
| `ISP_RESET_CAM_P1/P2/CAMSV/CAMSV2/BUF` | 0x6b00-0x6b04 | none |
| `ISP_READ_REGISTER` / `ISP_WRITE_REGISTER` | 0xc0086b05 / 0xc0086b06 | 8-byte `{pair array, count}` |
| `ISP_HOLD_REG` | 0x40016b08 | bool |
| `ISP_WAIT_IRQ` | 0x40546b09 | 84-byte structure |
| `ISP_SET_USER_PID` | 0x40046b0d | `unsigned int` |
| `ISP_BUFFER_CTRL` | 0xc0146b0e | 20-byte structure + buffer array |
| `ISP_REF_CNT_CTRL` | 0xc00c6b0f | 12-byte structure |
| `ISP_ED_QUEBUF_CTRL` | 0xc0186b13 | 24-byte structure |
| `ISP_WAKELOCK_CTRL` | 0xc0046b1e | `unsigned int` |
| `ISP_REGISTER_IRQ_USER_KEY` | 0x80086b1f | 8-byte structure |

The stock layer sends exactly these: `libcamdrv.so` holds all of them (for example
`0xc00c6b0f` in `.text` at 0xb74c and `0xc0146b0e`, `0xc0186b13`, `0xc0086b05/06`), and
`libimageio_plat_drv.so` holds `0x40046b0d`, the user-pid command, which it sends before starting a
pipe. `tools/camera-extract.py` prints the whole set per library, and `tests/run.sh` checks that every
command the replacement sends appears in the stock code.

### 4.2 Order

`libcamdrv.so` (`IspDrvImp::init`): ION open, then `open("/dev/camera-isp", O_RDWR)` with an
`O_RDONLY` retry, then two `mmap`s of the register block, then per-pipe register writes. The reference
count is incremented before any other ISP command and decremented at teardown
(`IMemDrvImp::init`/`uninit`), which is what keeps the ISP clocked while more than one client holds it.
`ISP_open` itself refuses ioctls while `private_data` is NULL (`:9765`).

### 4.3 Buffers

`ISP_BUFFER_CTRL` carries `ISP_RT_BUF_CTRL_ENUM ctrl`, an `_isp_dma_enum_` port, and a pointer to an
array of `ISP_RT_BUF_INFO_STRUCT` (`inc/camera_isp_D1.h:554-642`). The kernel copies that structure in
for the enqueue directions and back out for dequeue (`:4700-4740`, `:5597-5640`). One buffer describes
one pass-1 DMA destination: `mem_id`, `size`, the caller's address at +8, the M4U MVA at +16, image
geometry at +36, the scaler window at +88, cropping at +112.

Memory for those buffers comes from ION on the multimedia heap (`heap_id_mask 1<<10`, cached flags) and
is mapped for the DMA engine with M4U: `m4u_alloc_mva` on the port the buffer belongs to, then
`m4u_config_port` for the port. The stock `IMemDrvImp::init` configures 20 camera ports before use
(IMGO, RRZO, AAO, ESFKO, IMGO_S, LSCI, LSCI_D, BPCI, BPCI_D, UFDI, IMGI, IMG2O, IMG3O, VIPI, VIP2I,
VIP3I, LCEI, RB, RP, WR — the names are the library's imported `M4U_PORT_*` objects; ids from
`m4u/mt6735/mt6735/m4u_port.h:8-62`). `components/media` already replaces `libm4u.so`; this component
does not.

### 4.4 What this component does

`src/isp.c`: `cam_isp_open`/`cam_isp_close`, `cam_isp_ref_cnt`, `cam_isp_set_user_pid`,
`cam_isp_reset`, `cam_isp_wakelock`, `cam_isp_read_regs`/`write_regs`, `cam_isp_buffer_ctrl`. It
deliberately contains no register values and no pipe layout: an open preview pipe needs the register
program of the ISP for the sensor's mode, which exists only inside the closed libraries (see §6).

## 5. The sensor's output, and the YUV question

**The SP0A09 on this board is a MIPI RAW sensor, and no direct-YUV path exists for it.** Three
independent statements say so:

| Claim | Evidence |
|---|---|
| MIPI, not parallel | `.sensor_interface_type = SENSOR_INTERFACE_TYPE_MIPI`, `.mipi_sensor_type = MIPI_OPHY_NCSI2` (`imgsensor/src/mt6735/sp0a09_mipi_raw/sp0a09mipi_Sensor.c:139-140`) |
| one lane | `.mipi_lane_num = SENSOR_MIPI_1_LANE` (`:144`), enum value 0 (`kd_imgsensor_define.h:256`) |
| Bayer, first pixel red | `.sensor_output_dataformat = SENSOR_OUTPUT_FORMAT_RAW_R` (`:142`), enum value 3 (`kd_imgsensor_define.h:231-243`), exported in the info block (`sp0a09mipi_Sensor.c:884`) |

A YUV sensor would set `SENSOR_OUTPUT_FORMAT_UYVY` and the kernel's YUV drivers are the parallel- or
MIPI-YUV ones (`imgsensor/src/mt6735/gc0310_mipi_yuv`, `s5k4ecgx_mipi_yuv`); neither is in this board's
`CONFIG_CUSTOM_KERNEL_IMGSENSOR`. The camera-SV blocks that write a frame straight to memory exist in
the kernel - `ISP_REG_ADDR_CAMSV_*` and the `_camsv_imgo_` ring (`camera_isp_D1.c:261-273, 4211-4214`),
and the stock sensor-interface driver programs them (`SeninfDrvImp::setSV1Cfg`,
`setSV1GrabRange`, `setSV1ViewFinderMode` in `libcam.halsensor.so`) - but they are a *format agnostic*
capture path: they would hand back the same Bayer frame without demosaicing, which is a way to get the
raw stream faster, not a way to get YUV without a tuning program. Their format register
(`CAMSV_FMT_SEL`, offset 0x9004) is one the kernel never writes and never documents, so using them
would need a capture just like pass-1. This component therefore takes the pass-1 path the stock stack
takes.

Mode timing for the preview mode, from `.pre` (`sp0a09mipi_Sensor.c:56-66`): 12 MHz pixel clock, line
length 806, frame length 499 (29.85 fps), grab window 640x480 at offset 4,4 inside a 648x488 frame
(`:168`), MIPI low-power-to-high-speed settle count 85. The kernel exports the line length, frame
length (`X_FEATURE` GET_PERIOD) and pixel clock (GET_PIXEL_CLOCK) but *not* the two offsets: `get_info`
never fills `MSDK_SENSOR_CONFIG_STRUCT` (`sp0a09mipi_Sensor.c:862-962` touches only the info block), so
the caller takes the 4,4 from the mode table it was built with. What the sensor applies itself: its
own init table (`:413-514`) and, at runtime, only the shutter (`:240-247`); `set_dummy()` is empty
(`:198-204`), so line length and frame length are never pushed to it.

## 6. The preview pipe, in order

The sequence `src/pipe.c` follows. Each step names the ioctl or register and the line it comes from;
"stock" means the same step exists in the closed libraries, with the address.

1. **Sensor up.** §3: SET_DRIVER, SET_CURRENT, SET_MCLK, `T_OPEN` (power, model id), `CONTROL(preview)`
   with the grab window. Stock: `ImgSensorDrv` in `libcam.halsensor.so`. The line length, frame length
   and pixel clock the TG would need are readable (`X_FEATURE` GET_PERIOD and GET_PIXEL_CLOCK) but this
   component does not program the timing registers: their contents are part of §8, like every other
   value the kernel does not define.
2. **ISP open and reference.** `open("/dev/camera-isp", O_RDWR)` with the `O_RDONLY` retry, then
   `ISP_REF_CNT` with `ctrl = INC` and `id = ISP_REF_CNT_ID_P1_PIPE (3)` before any other command.
   Stock: `IspDrvImp::isp_fd_open` 0xf941 and `pipeCountInc` 0xb775, whose switch maps path 0 to id 3;
   the kernel takes the count at `camera_isp_D1.c:4000-4010` and only resets a block when the count
   reaches zero (`:4020-4027`).
3. **Interrupt identity.** `ISP_REGISTER_IRQ_USER_KEY` with a name; the driver answers a key >= 1
   (`:7710-7800`). Stock: `IspDrvImp::registerIrq` 0xbd8d. Optional: `ISP_SET_USER_PID`, which the
   stock sends from `isp_trigger_signal` in `libimageio_plat_drv.so` (0x322dc) with `_IOW('k',13,u32)`.
4. **Map the register window.** `mmap(NULL, 0x10000, PROT_READ|PROT_WRITE, MAP_SHARED, fd,
   0x15000000)`; the ISP block itself starts 0x4000 into it (`:225`). The offset is a physical address
   checked against a whitelist (`:11261-11336`), and the sensor node cannot be used at all:
   `kd_camera_hw` has no `mmap` (`kd_sensorlist.c:2986-2994`), so the ISP device is the only way to
   reach these windows. Stock: `IspDrvImp::init` 0xeae5 maps 0xa000 bytes at 0x15000000 plus a second,
   debug-only window at pgoff 16; `SeninfDrvImp::init` 0x1b7dd maps the same block and then SENINF,
   the PLL and the MIPI RX analogue window. The replacement maps only the ISP block: it programs
   nothing in the others, because their fields are undocumented (§11).
5. **Program the TG for the mode.** The stock writes three registers per TG from
   `SeninfDrvImp` in `libcam.halsensor.so`, and `tools/camera-extract.py` re-extracts the offsets from
   the phone's own library so the test can compare them with what the replacement writes:

   | Register (window offset) | What the stock does | Stock address |
   |---|---|---|
   | 0x4418, 0x441c | grab range: `(last << 16) | first` per axis | `setTg1GrabRange` 0x18ec4 |
   | 0x4410 | enable bits 0 and 2 | `setTg1ViewFinderMode` 0x1902c |
   | 0x4414 | viewfinder enable (bit 0 = "streaming", which the kernel tests) | `:4739-4744`, `setTg1ViewFinderMode` |
   | 0x4028, 0x4420 | input format and data width | `setTg1Cfg` 0x18588 |

   The replacement writes the two grab registers from the mode and the two enable bits; the format
   registers are part of the register program (§8), because their values are mode encodings the kernel
   does not define.
6. **Activate the port.** `ISP_BUFFER_CTRL` with `ctrl = ISP_RT_BUF_CTRL_DMA_EN (4)` and an array of
   one byte per DMA port in `pExtend`. A port that is not activated refuses buffers
   (`:5292-5306`). Stock: `ISP_BUF_CTRL::enqueueHwBuf` in `libimageio_plat_drv.so` 0x323c5; the control
   value only exists because `_rtbc_buf_que_2_0_` is defined (`inc/camera_isp_D1.h:343`).
7. **Enqueue the ring.** `ISP_BUFFER_CTRL ctrl = ENQUE` with one `ISP_RT_BUF_INFO_STRUCT` per buffer:
   `mem_id = _imgo_ (4)`, the size, the caller's address, the M4U address, and the image geometry.
   Enqueue before the viewfinder starts: that is the path where the driver writes the DMA base address
   immediately (`:4195-4214`). The ring holds 16 (`:482`), and enqueueing an address that is already in
   the ring only marks that slot empty again (`:4133-4160`).
8. **Start.** Set bit 0 of `TG_VF_CON` (0x4414): the driver reads that bit to decide whether the pipe is
   streaming (`:4739-4744`) and clears it when the last client closes (`:11157-11164`). Nothing in the
   kernel does this for you: no code path in the driver ever *sets* it.
9. **Wait, then dequeue.** `ISP_WAIT_IRQ` with `type = ISP_IRQ_TYPE_INT_P1_ST`, `status =
   ISP_IRQ_P1_STATUS_PASS1_DON_ST (1<<10)`, `user_number = ISP_IRQ_USER_MW (1)`, a timeout in
   milliseconds. Then `ISP_BUFFER_CTRL ctrl = DEQUE`, whose answer is written to `pExtend` as
   `ISP_DEQUE_BUF_INFO_STRUCT` (152 bytes). §7 has the semantics.
10. **Stop.** Clear bit 0 of `TG_VF_CON`, deactivate the port (`DMA_EN` with zeros), then
    `ISP_RESET_CAM_P1`. The order matters: the reset register is the block's own
    (`ISP_Reset`, `:3262-3293`) and resetting while the TG runs would race a frame being written.
11. **Close.** Decrement the reference count, close the descriptor, power the sensor off (`T_CLOSE`).

`libcamdrv.so` additionally maps a second window at pgoff 16 (`mmap_kmem`, `:11229`) - the driver's own
ring-buffer table. It is a debug view: the fields are copied in and out through the ioctls, and no frame
data crosses that mapping. This component does not use it.

## 7. The interrupt and the dequeue

* **Status bits.** Pass-1 done is `ISP_IRQ_P1_STATUS_PASS1_DON_ST = 1<<10` and start of frame is
  `SOF1_INT_ST = 1<<12`, both read from `INT_P1_ST` at `ISP_ADDR+0x4C` (`inc/camera_isp_D1.h:45,47`;
  register at `camera_isp_D1.c:235`).
* **Who is woken.** The handler ORs the masked hardware status into *every* user slot
  (`Status[user][type] |= ...`, `:9641-9644`) and wakes the queue; a waiter matches on its own slot and
  the bits it asked for (`:8068-8086`). Each user number is independent, which is how the ISP driver,
  3A and the middleware coexist.
* **Timeout and interruption.** The timeout is milliseconds (`:8106`); expiry answers `-EFAULT` after
  optionally dumping registers (`:8118-8133`), and a signal answers `-ERESTARTSYS` (`:8108-8115`). The
  replacement reports both as `EAGAIN`: a frame that did not arrive is not a broken pipe.
* **v1 or v3.** `user_number == 0` switches the ioctl to the v3 structure, which uses a user key
  (`:9961-9988`). A v1 client must pass a non-zero user number; this component uses
  `ISP_IRQ_USER_MW`.
* **Clear.** `CLEAR_WAIT` clears the requested bits before waiting, `CLEAR_ALL` clears the slot,
  `CLEAR_STATUS` clears and returns without waiting (`:8078-8099`); after a successful wait the
  requested bits are cleared anyway (`:8211`). A client that does not clear and does not re-wait
  promptly can see a stale status and return a frame early - the dequeue does not check freshness when
  the viewfinder is running (`:5625-5632`).
* **Deque.** While the TG runs, `count` is `P1_DEQUE_CNT = 1` and the slot is taken in ring order
  whatever the hardware did; with the TG stopped the driver only hands out a *filled* buffer and answers
  `-EFAULT` otherwise (`:5619-5620, 5829-5849`). The answer carries the timestamps the interrupt
  recorded and the image geometry, so the caller learns what the hardware actually wrote. The
  `_MAGIC_NUM_ERR_HANDLING_` path may set bit 30 of `image.m_num_0` when the sensor's frame counter
  looked wrong; the frame is still returned (`:5720-5780`).

## 8. The register program: the one thing this component does not contain

Pass-1 does not work with the TG alone. Between the sensor interface and the DMA port sit the ISP
modules - OB, BPC, LSC, shading, AWB gain, CCM, gamma, edge enhancement, noise reduction - and each
needs its registers. On this platform those register writes come from three places, none of which is the
kernel:

* **A descriptor table of every module: which registers, how many.** `IspDrv::mIspCQModuleInfo` is an
  exported object: 134 records of 12 bytes, `{u32 module, u32 cq_offset, u32 dwords}`
  (`libcamdrv.so` 0x34514, 1608 bytes). `IspDrvVirImp::getIspCQModuleInfo` 0x79c9 reads record
  `module` at `base + 12*module`; `IspDrv::cqAddModule` 0xcc79 turns a record into one 8-byte command
  queue entry `{addr = register_window + cq_offset, cmd = (cq_offset & 0xffff) | ((dwords-1) << 16)}`.
  Record 0 is `{0, 0x4004, 2}` - `CAM_CTL_EN1`, two registers - which is exactly the kernel's
  `ISP_REG_ADDR_EN1 = ISP_ADDR + 4` (`camera_isp_D1.c:234`) seen through the 0x4000 shift, and record
  130 is `0x4094`, the kernel's `ISP_REG_ADDR_RRZ_W` (`:296`). So the table is the register map of the
  ISP, and it is data.
* **The values.** They are staged into a *virtual register image* - the 0xa000 mapping of 0x15000000 -
  by `IspDrv_B::cam_isp_<module>_cfg()` functions in `libimageio_plat_drv.so` (for example
  `cam_isp_c02_cfg` 0x1a739 writes the two halves of one register at +0x4950/+0x4954), out of an
  `IspTuningPackage`/`IspImageioPackage` produced above all five libraries. The per-sensor tuning tables
  behind it are in `libcameracustom.so` (its `refine_*` hooks and 3.3 MB of tables are its exported
  surface), and they are the phone's own measured data.
* **The command queue itself.** The ISP has a hardware CQ engine that reads those 8-byte descriptors
  from memory; the kernel knows nothing about it (`grep CAM_MODULE_ENUM` over
  `drivers/misc/mediatek` finds nothing), so its ring and trigger mode are userspace's too. The
  `NSCam::NSIoPipe` wrappers in `libcam.iopipe.so` (`NormalPipe_FrmB`, `HalPipeWrapper::enque`) are
  what fill that ring one frame ahead of the hardware, which is why their timing is part of the tuning
  data as well.

A replacement that invented those values would be inventing measurements. So the pipe takes them as
**data**: a text program file (`offset value`, `delay microseconds`) that `src/program.c` loads and
applies to the mapped window, with three rules:

* the kernel's own registers are refused and counted - the DMA base addresses, the frame counters, the
  software reset and the viewfinder enables (`src/program.c`, each with the line that makes it the
  kernel's);
* nothing below 0x4000 is accepted: that is the IMGSYS block, not the ISP;
* a program is never committed. `tests/fixtures/program.txt` is synthetic and says so.

Where a program comes from: a register capture of the working stock stack on the phone - either the
stock HAL's writes recorded through an interposed `mmap`/store harness, or `ISP_DUMP_REG`-style dumps of
the mapped block while the stock preview runs. `NOTES.md` states that this is the one open step.

## 9. Reading the registers back

The register program of §8 has to come from the phone, and the only way to read the phone's ISP
registers from userspace is `ISP_READ_REGISTER` or a mapping of the same aperture. Both were checked
against the driver, because a capture tool that changes what it measures is worse than none.

### 9.1 What `ISP_READ_REGISTER` does

`ISP_ReadReg` (`camera_isp_D1.c:3386-3413`) is a loop over the caller's array: it `get_user`s a
32-bit address, reads `ISP_ADDR_CAMINF + addr` when that sum is inside `ISP_RANGE`, and writes the
value back with `put_user`. Two properties matter for a capture:

* the accepted range is `ISP_ADDR + 0 .. ISP_ADDR + 0x10000` (`ISP_RANGE`, `:135`; `ISP_ADDR` is
  `IMGSYS_BASE + 0x4000`, `:225`, so addresses `0x15004000-0x15014000`). In the numbering the mapping
  and `src/program.c` use, that is window offset `0x4000` to `0x14000`: an ioctl offset of `n` reads
  window offset `0x4000 + n`;
* an address outside it is logged and answered with **0**, and the ioctl still returns 0
  (`:3403-3409`). A capture cannot tell "the register is zero" from "the address was wrong" without
  checking the range itself, which is why the tool only asks for offsets it computed.

The read takes no spinlock and no reference; it is a bare `readl` of the register block.

### 9.2 A second client is safe while the stock stack streams

This is the question a capture tool has to answer before it touches the node, and the answer is in
`ISP_open`/`ISP_release`:

* `ISP_open` (`:10947-10984`) counts the user and, when `UserCount > 0` already, jumps straight to
  `EXIT` (`:10976-10984`). All the state reset - the interrupt tables, the ring bookkeeping, the
  read buffer, the reference counters - happens only for the first user. What every open does is
  `ISP_EnableClock(MTRUE)` (`:11105`), and the clock is refcounted by `G_u4EnableClockCount`
  (`:3189-3215`);
* `ISP_release` (`:11125`) decrements `UserCount` and, while other users remain, jumps to `EXIT`
  (`:11141-11146`) - so no viewfinder bit is cleared, no buffer freed, no MCLK reset, none of which
  the last-user path does (`:11157-11186`). It then calls `ISP_EnableClock(MFALSE)` (`:11218`) like
  every release, which decrements the same counter and only touches the clocks at zero.

Open and close are therefore balanced, and a tool that opens the node, reads and closes while the
stock HAL holds it leaves the stock stack's view of the device unchanged. What the tool must *not*
do is anything that is only meant for a single client: `ISP_DUMP_REG` looks like a dump but writes
registers first (`:2552-2560`) and is not used; a reset, an enqueue or an interrupt wait would change
state the stock pipe owns.

### 9.3 Which addresses are decoded

Reading an address the block does not decode is a bus error, and on this SoC that is a kernel oops
with a preview running underneath. Three sources say which ranges are safe:

* the driver's own register definitions reach `ISP_ADDR + 0xF308` (`:328-343`), so the ISP block's
  first 16 KB is decoded;
* the vendor's own register dump reads, among others, `ISP_ADDR + 0x0-0x1AC` (top),
  `0x200-0x3D8` (DMA), `0x400-0x4EC` (TG), `0xB00-0xDE0` (CDP/EIS) and, in the same loop,
  `ISP_ADDR + 0x4000-0x40C0`, `0x4100-0x41BC`, `0x4200-0x4208`, `0x4300-0x4310`, `0x43A0-0x43B0`,
  `0x4400-0x4424`, `0x4500-0x4520`, `0x4600-0x4608`, `0x4A00-0x4A08` and `0x4F00-0x4F38`
  (`ISP_DumpRegToProc`, `:11990-12034`; the function is behind a disabled `#if`, but the ranges are
  the vendor's own);
* the MIPI receiver analog window is read by the driver too, at `+0x830` and `+0xc30`
  (`:2583-2590`, addresses `0x10215830` and `0x10215c30`).

The capturing tool in `tools/isp-dump.c` reads exactly those ranges by default and offers the whole
aperture only behind an explicit flag, with the risk written down.

### 9.4 The registers a read may clear

One class of registers is left out of a capture, and the reason is a property of the driver rather
than of the ISP: the interrupt status registers.

`ISP_REG_ADDR_INT_P1_ST` and its neighbours (`:235-242`), the two TG interrupt-status registers
(`:249-251`), `SENINF1_INT` (`:257`) and `CAMSV_INT` (`:262`) are read by the interrupt handler once
per interrupt into a software copy - `IrqStatus[ISP_IRQ_TYPE_INT_P1_ST] = ISP_RD32(...)`
(`:9087-9121`) - and **no write to any of those addresses exists anywhere in the file**. A status
register the driver only ever reads, whose event is consumed by reading it, is a read-to-clear
register; that is the reading the source supports. The source does not say it outright, so this is one
of the two statements in this document marked as a reading rather than a fact.

If it holds, a capture that read those registers while the stock stack streams would swallow the
stock HAL's pass-1-done or SOF interrupt, and the stock HAL would then wait for a frame it had already
been told about. `tools/isp-dump.c` therefore skips them by default, prints a comment in place of each
line, and reads them only with `-I` - which is what a session should use when no preview is running, or
when losing one frame is acceptable. Nothing in the register program needs them: they are status, not
configuration.

### 9.5 The mapped windows

`ISP_mmap` (`:11261-11336`) takes the mapping offset as a physical address, admits six windows each
with a length limit (`:120-136`), forces the mapping uncached (`:11273`) and answers `-EAGAIN` for
anything else (`:11325-11327`). The mapping is how a client reaches the windows outside the read
aperture - the PLL at `0x10000000`, the MIPI analog block at `0x10215000`, the GPIO block at
`0x10211000` - and, for the two IMGSYS windows, a second way to read the same registers the ioctl
path reads. `libcam.halsensor.so` holds `0x15008000` (SENINF), `0x10215000` and `0x10211000`, so the
stock sensor-interface layer maps the SENINF and MIPI analog windows itself; `libcamdrv.so` holds
`0x15000000` only.

### 9.6 What a capture looks like

`tools/isp-dump.c` writes lines `offset value`, the format `src/program.c` loads, with comments after
`#`. Offsets are window offsets in the `0x15000000` numbering, except the MIPI analog lines, which
are physical addresses and are dropped by the converter because a program cannot reach them.
`tools/dump2program.py` turns one capture, or several tagged `--stable`, into a program;
`tools/phone-capture.sh` runs the whole session on the phone.

## 10. The other options

* **JPEG.** `/dev/mtk_jpeg` with magic `'x'` and a five-command set; the encoder library opens
  `/proc/mtk_jpeg` and sends `_IO('x',11)` (init), `_IOW('x',12)` with a 64-byte configuration,
  `_IO('x',15)` (start), `_IOWR('x',13)` with a 16-byte result block and `_IO('x',14)` (deinit)
  (`jpeg/v2/jpeg_drv.h:594-643`, handler `jpeg/v2/jpeg_drv.c:698-1167`). The 16-byte result block is the
  *compat* size; a 32-bit caller must keep it. A photo can also be produced from the raw pass-1 frame in
  userspace, which is the smaller step and needs no closed code at all.
* **MDP / DP framework.** There is no MDP device in this kernel: `libdpframework.so` opens
  `/proc/mtk_cmdq` and issues `CMDQ_IOCTL_*` (`cmdq/v2/cmdq_driver.h:48-57`) for hardware assisted
  format conversion, rotation and tiling. A pass-1 frame reaches a surface without it.
* **Calibration.** The customisation library reads calibration from `/dev/CAM_CAL_DRV` with
  `_IOWR('i',5,stCAM_CAL_INFO_STRUCT)` (compat size 12) and falls back to its compiled-in defaults when
  the node is missing. A fresh install ships no calibration file; `NOTES.md` says what that means for
  the first photo.

## 11. What is still closed, and the split this component proposes

Open source, because the kernel defines it: device opening and ordering, sensor power/identity/mode,
ISP reference counting, resets, the register-window mappings, the buffer ring and its protocol, the
interrupt wait, the TG enable bits and grab window, error paths - §§3, 4, 6, 7, and `src/sensor.c`,
`src/isp.c`, `src/pipe.c`.

Still closed, and not attempted here: the ISP module register values and the sensor tuning tables
(§8), the SENINF and MIPI-receiver register fields (the kernel has no definitions for them at all: it
maps the windows and nothing else), and the whole pass-2/3A stack. The split is the same one
`NOTES.md` records for each blob.

Deliberate differences from the stock layer:

* no `X_GETINFO` is issued anywhere, only `X_GETINFO2`, because of the compat defect in §3.2;
* `cam_isp_reset` sends the reset the caller asked for and does not consult the reference count itself:
  the caller holds the count, and a library that silently refuses an ioctl would make a failing pipe
  harder to read. The rule "do not reset a block another client is streaming" is written here and in
  `NOTES.md`, not enforced in code;
* the pipe refuses to write the registers the driver owns (§8) instead of letting a captured program
  overwrite the buffer ring's own base address;
* a wait that times out is reported as `EAGAIN`, not as a frame.

## 12. The open 3A: what it writes to the sensor, and what it deliberately does not copy

`src/threea.c` is a small auto-exposure / auto-white-balance implementation over the pass-1 Bayer
frame. It is **not** a replacement for `lib3a.so` / `libcam.hal3a.v3.so`: those carry tuning tables
(in `libcameracustom.so`) that nobody can recompute without the vendor, and this component copies
none of them. What it matches is the *interface* the stock 3A writes through, so the ranges agree.

**What the stock 3A writes to the sensor** (the sensor HAL forwards these feature requests to the
kernel's imgsensor driver, which calls the sensor driver's own functions):

| what | feature id | payload | accepted range | evidence |
|---|---|---|---|---|
| exposure | `SENSOR_FEATURE_SET_ESHUTTER` = 3004 | u32, exposure in **lines** | clamped to [7, 0xffff] | `sp0a09mipi_Sensor.c:266-279` (`set_shutter`), min 7 at `:123` |
| analogue gain | `SENSOR_FEATURE_SET_GAIN` = 3006 | u16 gain code, **0x40 = 1x** | [0x40, 15*0x40], anything else is logged and ignored | `sp0a09mipi_Sensor.c:308-340` (`set_gain`), `kd_imgsensor_define.h:40` (`BASEGAIN`) |
| frame length (read) | `SENSOR_FEATURE_GET_PERIOD` = 3002 | out: u16 line, u16 frame | preview: line 806, frame 499 | `sp0a09mipi_Sensor.c:57-60`, enum at `kd_imgsensor_define.h:100-108` |

The physical exposure maximum is the frame length of the current mode (499 lines in preview): a
shutter longer than the frame length cannot be exposed. The sensor reports
`SENSOR_OUTPUT_FORMAT_RAW_R` — first pixel red, i.e. an RGGB arrangement
(`sp0a09mipi_Sensor.c:142`, enum `kd_imgsensor_define.h:231-243`).

**AE control law** (`cam_3a_ae_mean_luma`): the mean sample value of the frame is compared with a
target, and the total exposure is scaled by target/mean — on a linear sensor this converges in one
step. The desired exposure is spent on shutter lines first (at 1x gain, up to the frame length);
only what the shutter cannot carry goes to analogue gain (up to 15x), because gain costs
signal-to-noise. Clamps: shutter [7, frame length], gain [0x40, 0x3c0]. A frame with no measurable
signal leaves the state unchanged. The result is written through `cam_sensor_set_shutter` /
`cam_sensor_set_gain`, i.e. feature 3004/3006 exactly as the stock path sends them.

**AWB** (`cam_3a_awb_gray_world`): gray world — the mean of each colour channel is computed by CFA
position, and the gains that equalise red and blue to the green mean are returned, clamped to
[0.25, 4.0]. Green is the reference because it has twice the samples of either other channel in
every Bayer arrangement. A channel with no measurable signal keeps gain 1.0. The gains are
*computed* here and *applied* by the caller (the open HAL multiplies the Bayer channels before
demosaic); the stock stack applies them in the ISP, whose gain registers are part of the captured
register program (§8), not of this component.

**Evidence status**: the ranges and feature ids above are from the kernel source (table above); the
control law and the gray-world algorithm are this component's own design, not a reversal of
`lib3a.so` — the stock 3A's per-scene behaviour (its convergence speed, its metering regions, its
tuning tables) is **unknown** and would have to be captured on the phone to be matched. The
differential test therefore compares the *sensor writes* (feature ids, payloads, ranges) against
the kernel contract, not against the stock 3A's decisions.

## 13. The open camera HAL (src/hal.c)

**Why HAL1.** The device tree loads the stock `camera.mt6737t.so` as a legacy HAL 1.0 module, and
Android 11 still serves such modules: `hardware/interfaces/camera/provider/2.4/default/
LegacyCameraProviderImpl_2_4.cpp` finds the module with `hw_get_module(CAMERA_HARDWARE_MODULE_ID)`,
opens it directly or through `open_legacy(..., CAMERA_DEVICE_API_VERSION_1_0, ...)`, and
`hardware/interfaces/camera/device/1.0/default/CameraDevice.cpp` serves it as
`android.hardware.camera.device@1.0`. A replacement module therefore drops into the existing slot
with no metadata plumbing; a HAL3 device would additionally need static metadata, request/result
queues and a 3A thread (§12 has the 3A, the metadata does not exist). The interface is
`hardware/libhardware/include/hardware/camera.h` (A11): `camera_module_t` with module API 1.0,
`camera_device_ops_t`, and `preview_stream_ops_t` for the preview window — note that
`dequeue_buffer` hands out a `buffer_handle_t *` (a pointer to a stored handle, as
`CameraDevice.cpp::sDequeueBuffer` does), and that the window's `lock_buffer` is a no-op in the
HIDL wrapper, so the HAL maps buffers itself through the gralloc module's `lock_ycbcr`.

**What the module reports.** One camera (the main sensor; the sub sensor is not wired into the open
pipe), `CAMERA_FACING_BACK`, device version 1.0, no static metadata, no vendor tags (module API 1.0:
the framework may not call `get_vendor_tag_ops`). The orientation is a placeholder constant
(`CAM_HAL_ORIENTATION`, 0) — what the stock HAL reports is **unknown** and listed in NOTES.md.

**Preview.** `start_preview` sets the window geometry to the requested preview size (default
240x320, the panel) in `HAL_PIXEL_FORMAT_YV12`, opens the pipe (§6) with the register program from
`find_program()` (below), initialises the 3A (§12) on the pipe's own sensor descriptor
(`cam_pipe_sensor_fd` — a second open of `/dev/kd_camera_hw` would be the second-client hazard of
§3.4), and starts a thread that per frame: waits for the pass-1 frame, invalidates the ring
buffer's CPU copy through the buffer source (§14, matched by MVA the way pipe.c matches its ring),
runs gray-world AWB and mean-luma AE on it (the AE writes go to the sensor as feature 3004/3006),
converts the frame with `src/hal_convert.c` into a dequeued window buffer (mapped with
`lock_ycbcr`, usage `GRALLOC_USAGE_SW_WRITE_RARELY`), and enqueues it.

**Still capture.** `take_picture` sets a flag; the preview thread picks it up on the next frame,
converts the full-size frame to NV21 **in a buffer from the same DMA buffer source** (§14), so the
hardware JPEG encoder can be handed the source and destination MVAs (the software fallback uses
the CPU mappings), flushes the source before the encode and the destination before and after it
(§14.2: FLUSH_BY_RANGE is clean+invalidate, which is correct for both the hardware and the
software path), inserts a minimal EXIF APP1 (`src/hal_exif.c`: IFD0 with only the ExifIFD pointer,
PixelXDimension/PixelYDimension; no orientation — a guessed value would launder the placeholder
into every picture — and no GPS), and delivers the JPEG through the HAL1 `get_memory`/`data`
callbacks as `CAMERA_MSG_COMPRESSED_IMAGE`, with a `CAMERA_MSG_SHUTTER` notify first. Capture
requires a running preview (the open pipe has one sensor mode); `take_picture` without preview
returns `-EINVAL`.

**The register program file.** `find_program()` tries, in order: the `MTKOSS_CAMERA_PROGRAM`
environment variable (tests and bring-up), `/vendor/etc/mtkoss/camera_program.txt`,
`/system/etc/mtkoss/camera_program.txt`, `/data/misc/mtkoss/camera_program.txt`. The file is
produced on the phone from a stock-camera capture (`tools/phone-capture.sh` + `tools/dump2program.py`,
§8/§9); NOTES.md gives the owner the exact steps. Without it the pipe runs but the ISP modules are
unconfigured — on the phone that means no usable picture, which is why the capture comes first.

**Parameters.** `set_parameters`/`get_parameters` keep a small key-value store. Known keys:
`preview-size` (even, at most the sensor mode's 640x480), `picture-size` (must be 640x480 — the
pipe's one mode), `jpeg-quality` (1-100, mapped to a `JPEG_ENC_QUALITY_*` index by
`mtkoss_jpeg_quality_index`), `preview-format` (`yv12` only). Anything else is stored and returned
verbatim; invalid values return `-EINVAL`.

**Not implemented:** recording, auto focus, preview-frame callbacks, and the sub sensor. The DMA
buffer source is the device one (§14); the test-only malloc source that earlier rounds used for
bring-up was removed once the emulated kernel could model `/dev/ion` and `/proc/m4u` — on the
phone a placeholder MVA means the ISP DMAs to addresses nothing maps, so no placeholder source may
be reachable from a ROM build.

**Evidence status.** The module interface, the provider's wrapping of HAL1 modules and the
`preview_stream_ops` pointer conventions are from the Android 11 source named above. The behaviour
is tested end to end in emulation (tests/run.sh section 2c) **on the device buffer source**:
module facts and error paths, parameter round trips, preview frames converted to a hand-computed
uniform grey through a fake window and fake gralloc with the ring buffers allocated from the
emulated ION heap, the per-frame cache invalidation and the 3A's sensor writes in the emulated
kernel's trace, the program file being found and passed to the pipe, and a still JPEG — encoded
from ION buffers with their MVAs handed to the encoder — that carries the minimal EXIF (parsed
back by an independent implementation in the test driver) and decodes to the same grey. The buffer
source's kernel-visible sequence is additionally compared command for command with the stock
`libcamdrv.so` (§14.3). Nothing has run on the phone.

## 14. The DMA buffer source: ION + M4U, the way `libcamdrv.so` does it

The pipe (§6) needs buffers with two addresses: the CPU mapping (`vaddr`) and the address the
ISP's DMA engine writes to (`mva`, an M4U IOVA). This section specifies where the stock stack gets
them and what the open HAL's device buffer source (`src/hal_bufsrc_ion.c`) does. All binary
references are into the phone's `system/lib/libcamdrv.so` (its `IMemDrvImp`, from
`vendor/.../mtkcam/legacy/platform/mt6735/core/drv/imem/imem_drv.cpp` per the library's own log
strings); kernel references are `file:line` in the 3.18 tree.

### 14.1 The stock sequence

**Init** (`IMemDrvImp::init` 0x24cc0), once per process, under a mutex:

1. `new MTKM4UDrv` (0x24d26) — the constructor opens `/proc/m4u` (the open replacement in
   components/media/src/m4u.cpp does exactly this).
2. `mt_ion_open("imem_drv.cpp")` (0x24d32; the name string is at 0x30a6a) — opens `/dev/ion` and
   names the client (components/graphics/ion_mtk/ion_mtk.c `mt_ion_open`).
3. `open("/dev/camera-isp", O_RDONLY)` (0x24d8c) and `ioctl(fd, 0xc00c6b0f, {ctrl=1, id=0,
   value=&count})` (0x24e00) — `CAMERA_ISP_IOCTL_REF_CNT` with `ISP_REF_CNT_INC` /
   `ISP_REF_CNT_ID_IMEM` (platform `camera_isp.h`:218-233); the ISP stays clocked while a client
   holds the reference.
4. On the first user only (refcount 0→1, the `ldrex/strex` at 0x24e50): twenty
   `m4u_config_port` calls (0x24e90-0x24fe0), each with a 24-byte `M4U_PORT_STRUCT`
   `{ePortID, Virtuality=1, Security=0, domain=3, Distance=1, Direction=0}` built at
   0x24e6e-0x24e8a, in this order (each load resolved through its GOT relocation):

   | # | Port | Call site | # | Port | Call site |
   |---|---|---|---|---|---|
   | 1 | IMGO (14) | 0x24e88 | 11 | IMGI (25) | 0x24f42 |
   | 2 | RRZO (15) | 0x24e9a | 12 | IMG2O (26) | 0x24f52 |
   | 3 | AAO (16) | 0x24eac | 13 | IMG3O (27) | 0x24f66 |
   | 4 | ESFKO (18) | 0x24eba | 14 | VIPI (28) | 0x24f76 |
   | 5 | IMGO_S (19) | 0x24ed6 | 15 | VIP2I (29) | 0x24f8a |
   | 6 | LSCI (20) | 0x24ee6 | 16 | VIP3I (30) | 0x24f9a |
   | 7 | LSCI_D (21) | 0x24efa | 17 | LCEI (31) | 0x24fae |
   | 8 | BPCI (22) | 0x24f0a | 18 | RB (32) | 0x24fbe |
   | 9 | BPCI_D (23) | 0x24f1e | 19 | RP (33) | 0x24fd2 |
   | 10 | UFDI (24) | 0x24f2e | 20 | WR (34) | 0x24fe0 |

   (LCSO/17 is the one camera port not in the list.) The port values are the ones the stock
   `libm4u.so` exports (read from its data: IMGO=14, IMGI=25, ...; they match
   `platform/mt6735-k3.18/media_m4u.h`).

**Allocation** (`IMemDrvImp::allocVirtBuf` 0x245ec, for an `IMEM_BUF_INFO` {+0 size, +4 memID,
+8 virtAddr, +0xc phyAddr, +0x10 security, +0x14 coherent, +0x18 uncached-flag}):

1. `ion_alloc(ionfd, size, align=0, heap_mask=0x400, flags, &handle)` (0x24680) — heap mask 0x400
   is `ION_HEAP_MULTIMEDIA_MASK` (heap id 10, platform `graphics_ion.h`:50-53), i.e. the
   multimedia heap; `flags` is 3 (`ION_FLAG_CACHED|ION_FLAG_CACHED_NEEDS_SYNC`) when the info's
   +0x18 field is 0, else 0 (0x24666-0x24678).
2. `ion_share(ionfd, handle, &share_fd)` (0x246ba); the share fd becomes `info->memID`.
3. `ion_mmap(ionfd, NULL, size, prot=3 (READ|WRITE), flags=1 (MAP_SHARED), share_fd, offset=0)`
   (0x246fe) → `info->virtAddr`.

**MVA** (`IMemDrvImp::mapPhyAddr` 0x25234). Two paths, chosen by `info->memID`:

- `memID >= 0` (a share fd — including the one `allocVirtBuf` just stored): `ion_import(ionfd,
  memID, &h)` (0x2538e); `ion_custom_ioctl(ionfd, cmd=1 (ION_CMD_MULTIMEDIA), {mm_cmd=0
  (ION_MM_CONFIG_BUFFER), handle=h, eModuleID=25 (M4U_PORT_IMGI, loaded at 0x253d6),
  security=info+0x10, coherent=info+0x14})` (0x253e2); `ion_custom_ioctl(ionfd, cmd=0
  (ION_CMD_SYSTEM), {sys_cmd=1 (ION_SYS_GET_PHYS), handle=h, &phys})` (0x2543c);
  `info->phyAddr = phys` (0x25472); `ion_free(ionfd, h)` (0x25476). A second config of the same
  buffer answers `-0x10000` and is logged, not fatal (0x253e6-0x25402).
- `memID < 0` (no share fd): a virtual call to `allocM4UMemory` (vtable+0x34 = 0x339c4, called at
   0x25382) → `m4u_alloc_mva(port=IMGI, va=info->virtAddr, size=info->size, prot=3
   (M4U_PROT_READ|WRITE), flags=1 (M4U_FLAGS_SEQ_ACCESS), &mva)` (0x2448c), then
   `m4u_cache_sync(IMGI, sync=2 (M4U_CACHE_FLUSH_BY_RANGE), va, size, mva)` (0x24510).
   `allocM4UMemory`'s fourth argument (an int, the memID) is only logged.

**Cache maintenance** (`IMemDrvImp::cacheSyncbyRange` 0x24168; ctrl 0 = flush, 1 = invalidate):

- `memID < 0`: `m4u_cache_sync(IMGI, ctrl ? ctrl : 2, va, size, mva)` (0x24230) — ctrl 0 maps to
  `M4U_CACHE_FLUSH_BY_RANGE` (2), ctrl 1 to `M4U_CACHE_INVALID_BY_RANGE` (1).
- `memID >= 0`: `ion_import` (0x2426a), `ion_custom_ioctl(ionfd, 0, {sys_cmd=0
  (ION_SYS_CACHE_SYNC), handle, va, size, sync_type})` (0x242e2) with sync_type 2 for flush and
  ctrl for invalidate, then `ion_free` (0x24318/0x24344).
- ctrl 0 with `size >= 0x3200000`: `m4u_cache_flush_all` instead (0x2419a) — a whole-cache flush
  for very large buffers.

**Teardown.** `freeVirtBuf` (0x23e18): `memID < 0` → plain `free(virtAddr)` (0x23e7c); otherwise
`ion_import` (0x23eac), `ion_free` (0x23ee2), `ion_munmap(ionfd, virtAddr, size)` (0x23f14),
`ion_share_close(ionfd, memID)` (0x23f1c), `ion_free` again (0x23f24). The two `ion_free` calls
are not a double free: the kernel's `ion_import_dma_buf` returns the *same* handle when the
buffer is already imported in this client ("if a handle exists for this buffer just take a
reference to it", `drivers/staging/android/ion/ion.c`, `ion_import_dma_buf`), so the first frees
the import reference and the second the original allocation reference.
`uninit` (0x248d4): `ioctl(REF_CNT, {ctrl=2 (DEC), ...})` (0x24954), `close(isp fd)` (0x249c8),
`ion_close` (0x24a14), `delete MTKM4UDrv` (0x24a1e).

### 14.2 What the kernel does with these calls

- `ION_MM_CONFIG_BUFFER` only *records* `{eModuleID, security, coherent}` on the multimedia-heap
  buffer (`drivers/staging/android/ion/mtk/ion_mm_heap.c:764-801`); a second config with
  different security/coherent is refused with `-ION_ERROR_CONFIG_LOCKED`.
- `ION_SYS_GET_PHYS` reaches `ion_mm_heap_phys` (`ion_mm_heap.c:340-366`), which lazily calls
  `m4u_alloc_mva_sg(eModuleID, sg_table, size, security, coherent, &MVA)` and returns the MVA.
  `m4u_alloc_mva_sg` (`drivers/misc/mediatek/m4u/2.0/m4u.c:719-740`) builds
  `prot = M4U_PROT_READ|M4U_PROT_WRITE | (coherent ? M4U_PROT_SHARE|M4U_PROT_CACHE : 0) |
  (security ? M4U_PROT_SEC : 0)` and maps the buffer's pages into
  `m4u_get_domain_by_port(port)` (`m4u.c:655`).
- **There is exactly one M4U domain on this platform**: `m4u_get_domain_by_port` returns
  `&gM4uDomain` unconditionally and `m4u_get_domain_nr()` returns 1
  (`drivers/misc/mediatek/m4u/mt6735/m4u_hw.c:1974-1988`). An MVA allocated under *any* port is
  therefore valid for *every* port — which is why the stock can hardcode `M4U_PORT_IMGI` as the
  eModuleID for buffers the IMGO port writes, and why the open HAL can do the same. The port
  number only matters for bookkeeping and TLB operations.
- Port translation is **not** on by default: `_m4u_config_port`
  (`drivers/misc/mediatek/m4u/mt6735/m4u_hw.c:1147-1197`) writes the `SMI_LARB_MMU_EN` bit for
  the port from `Virtuality`. Without the config calls of §14.1 step 4 the ISP would treat the
  MVA as a physical address. The `domain` field is not written by the kernel (the write is
  commented out at `m4u_hw.c:1183-1186`, with the comment "multimedia engines will should set
  domain as 3" — where the stock's domain=3 comes from).
- `MTK_M4U_T_CONFIG_PORT` copies `sizeof(M4U_PORT_STRUCT)` = 24 bytes from userspace
  (`drivers/misc/mediatek/m4u/2.0/m4u.c:2073-2083`).
- Cache sync **by handle**: `ion_sys_cache_sync` (`drivers/staging/android/ion/mtk/ion_drv.c:120-`
  ) resolves the handle, walks the buffer's sg_table and maintains each page through a kernel
  mapping. The `_USE_VA` sync types take the user-VA path instead — the variants that crashed
  this phone's kernel in the venc stream (components/venc/NOTES.md); the open code never uses
  them.
- When the last handle of a configured buffer dies, the kernel deallocates the MVA itself
  (`ion_mm_heap.c:279-280`, `ion_mm_heap_free_bufferInfo` → `m4u_dealloc_mva_sg`), so userspace
  teardown is only munmap + share_close + free.

### 14.3 What the open HAL implements

`src/hal_bufsrc_ion.c` implements `struct cam_hal_bufsrc` (§13) with the stock sequence, minus
the parts that exist only because the stock `IMEM_BUF_INFO` keeps a share fd instead of a handle:

- **Open** (first `alloc`): `mt_ion_open("imem_drv.cpp")` — the same client name as the stock,
  so the ION debugfs looks the same; `open("/proc/m4u", O_RDONLY)`; the twenty
  `m4u_config_port` calls of §14.1 in the same order with the same 24-byte structs.
- **alloc(size, count)**: per buffer `ion_alloc_mm(fd, size, 0, 3, &handle)` → `ion_share` →
  `ion_mmap(NULL, size, READ|WRITE, MAP_SHARED, share_fd, 0)` →
  `ion_custom_ioctl(ION_CMD_MULTIMEDIA, {ION_MM_CONFIG_BUFFER, handle, eModuleID=M4U_PORT_IMGI,
  security=0, coherent=0})` → `ion_custom_ioctl(ION_CMD_SYSTEM, {ION_SYS_GET_PHYS, handle,
  &mva})`. security=0/coherent=0 give `prot = READ|WRITE` (non-secure, non-coherent DMA with
  explicit cache maintenance — the same combination components/venc runs on the phone).
  eModuleID is `M4U_PORT_IMGI` exactly as the stock hardcodes it (libcamdrv.so+0x253d6); §14.2
  says why that is valid for the IMGO writer.
- **invalidate(buf)** (new `cam_hal_bufsrc` op): `ion_custom_ioctl(ION_CMD_SYSTEM,
  {ION_SYS_CACHE_SYNC, handle, va, size, ION_CACHE_INVALID_BY_RANGE})` — by handle, never the
  `_USE_VA` forms. The HAL calls it after `cam_pipe_wait_frame` and before any CPU read of the
  frame (the 3A and the converter).
- **flush(buf)** (new op): the same ioctl with `ION_CACHE_FLUSH_BY_RANGE` — clean+invalidate
  (`__ion_cache_sync_kernel` maps it to `dmac_flush_range`, `ion_drv.c:77-84`). The HAL calls it
  before a CPU-written buffer is handed to hardware (the still-capture NV21 source), on the JPEG
  destination before the encode (a recycled buffer can hold dirty CPU lines that would clobber
  the hardware's DMA), and after the encode before the CPU reads the destination — the one
  operation that is correct for both encode paths: hardware-written data is fetched from memory,
  software-written data is written back from the CPU's dirty lines and re-fetched
  (`ION_CACHE_INVALID_BY_RANGE` alone would discard the software encoder's work).
- **release**: `ion_munmap` → `ion_share_close` → `ion_free`; the kernel drops the MVA with the
  buffer (§14.2).

The malloc source that earlier rounds used for bring-up is **removed**: the emulated kernel now
models `/dev/ion` and `/proc/m4u` (AUDIT.md), so every test — including the HAL's — runs on the
device source, and no placeholder-MVA code is reachable from a ROM build.

**What is not implemented:** the `m4u_alloc_mva` path of §14.1 (pinning a VA range the HAL does
not own — the stock uses it for buffers with no share fd; the open HAL allocates every buffer
itself, so it never needs it), the `size >= 0x3200000` whole-cache flush (the HAL's buffers are
under 1 MB), and `IMemDrvImp`'s ISP reference count (the pipe takes its own reference, §6).

**Findings from driving the stock library** (tests/stock_imem.c, this round):

- The stock's by-handle `cacheSyncbyRange` **never writes the va/size fields** of the
  `ION_SYS_CACHE_SYNC` parameter — they stay stack garbage (disassembly: the only stores to the
  parameter are sys_cmd, handle and sync_type, at 0x2429e-0x242b0). This is harmless because the
  kernel ignores va/size for the by-handle sync types and walks the buffer's pages itself
  (`ion_drv.c:137-199`); the open source sets them explicitly, which is deterministic and no
  less correct. The differential comparison normalizes the two fields away.
- The stock's `unmapPhyAddr` on the ION path (memID >= 0) issues **no kernel calls at all**: it
  only unlinks the stock's internal bookkeeping record (0x2575e-0x257c4). The MVA's lifetime is
  the kernel's, tied to the last handle — which is exactly what the open source relies on.
- The stock `libion.so` imports bionic's fortify wrapper `__open_2` rather than `open`, so an
  LD_PRELOAD that interposes only `open`/`openat` never sees its `/dev/ion` open; the emulated
  kernel interposes `__open_2` as well (tests/emu.c).

**Evidence status.** Every address in §14.1 was read in the disassembly of the phone's
`libcamdrv.so`; the kernel behaviour is cited line by line. The differential test (tests/run.sh
section 2d) drives the stock library's own `IMemDrvImp` interface under `run32` against the
emulated `/dev/ion` + `/proc/m4u` + `/dev/camera-isp` with the same call shape as the open source
and compares the normalized kernel-visible commands: **34 commands, identical** — the twenty port
configs in stock order with the same 24-byte arguments, `ALLOC len/align heap=0x400 flags=0x3`,
`mmap prot=3`, `CONFIG_BUFFER module=25 (IMGI) sec=0 coh=0`, `GET_PHYS`, and `CACHE_SYNC` flush
(2) / invalidate (1). Normalized away, per the list above: the stock's import/free reference
dance, its ISP reference count, handle/fd/MVA/VA values, and the cache-sync va/size garbage.
Nothing has run on the phone.
