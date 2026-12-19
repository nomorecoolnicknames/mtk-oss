# Emulated-kernel audit (modem boot path)

The CCCI tests replace the phone's kernel with `tests/ccci_mdinit/shim.c` (the
`/dev/ccci*` character devices, `/sys/kernel/ccci`, the properties) and
`tests/ccci_fsd/fsddev.c` (a `/dev/ccci_fs` framed over a socket). An answer the
kernel would never give proves nothing, so every answer the boot path takes is
listed here against the kernel source, with the line it comes from.

Scope: the requests and semantics reachable from the failure this branch fixes
(`NOTES-mdboot.md`). The other entries of the two shims predate this branch and
each carries its own citation in the source; they are not re-audited here.

Kernel = the phone's 3.18 tree. "shim" = `tests/ccci_mdinit/shim.c`,
"fsddev" = `tests/ccci_fsd/fsddev.c`.

## 1. The character ports

| emulated | shim | kernel |
|---|---|---|
| one owner per port, a second `open()` gets `-EBUSY` | `open()` of a `dev` path hands out a fake descriptor | `port_char.c:76-90`: `if (atomic_read(&port->usage_cnt)) return -EBUSY;`, then the log `port %s open with flag %X by %s` at `:86` |
| the port table and names (`ccci_monitor`, `ccci_fs`, `ccci_ipc_5`, `ttyC0`, ...) | scenario `dev` directives | `port_cfg.c:18-32`; `ccci_fs` is `{CCCI_FS_TX, CCCI_FS_RX, ..., 4, &char_port_ops, 4, "ccci_fs"}` at `:22` |
| one frame per `read()`, a short count leaves the rest for the next `read()` (`PARTIAL_READ`) | fsddev's socket framing | `port_char.c:159-230`: `read_len` from `req->skb->len`, `if (count >= read_len)` ... `else { req->state = PARTIAL_READ; read_len = count; }` at `:207-219` |
| a monitor frame carries `channel = 0xf0000000`, `data[0] = 0xFFFFFFFF` | `packet /dev/ccci_monitor ffffffff 0200f5fa 000000f0 ...` | `port_char.c:184-193` rewrites `*(((u32 *)ccci_h) + 2) = CCCI_MONITOR_CH_ID`; `CCCI_MONITOR_CH_ID = 0xf0000000`, `CCCI_MAGIC_NUM = 0xFFFFFFFF` (`mt_ccci_common.h`) |
| no `mmap` on the port | fsddev: the socket's `mmap` fails with `ENODEV` | `port_char.c:976-982`: `char_dev_fops` has read/write/ioctl/open/release only |
| a frame is at most 3492 bytes; a longer write gets `-ENOMEM` | `write()` in fsddev | `port_char.c:415-421`: `header_len = sizeof(struct ccci_header) + (port->rx_ch == CCCI_FS_RX ? sizeof(unsigned int) : 0)` and `if (count > (CCCI_MTU + header_len)) return -ENOMEM`. `ccci_bm.h:9-15` states the same size from the packet side |
| the four header words are the daemon's, not the kernel's: a frame's `data[1]` is the frame length | the traced frame bytes are replayed verbatim | `port_char.c:452-457`: with `PORT_F_USER_HEADER` the kernel takes the header from the caller's buffer and overwrites `ccci_h->data[1] = actual_count`, which is what the modem's frames and the daemon's replies carry. Which code turns that flag on for `ccci_fs` is **unknown** - the stock daemon's only ioctl on the port is `0x80044322` (`fsd-stock` trace) and `port_char.c:885` is the only setter. It does not matter for the daemon: what it reads and writes is what the trace shows |
| one message may span several frames; each frame repeats the 16-byte header and the op word | `run.py` `message_frames()` splits at 3456 payload bytes, so the modem's 16280-byte write comes out as the same five frames (3476, 3476, 3476, 3476, 2476) as on the phone | not a kernel rule but the modem's: `SPEC.md` §1 and the trace. The kernel side is `port_char.c:159-230` again - it hands over one frame per `read()` and the daemon reassembles |
| `/sys/kernel/ccci/version` = `"3\n"` | scenario `file` directive | `ccci_util/ccci_util_lib_sys.c:148-161`: `static unsigned int ccci_port_ver = 3;` and `snprintf(buf, 16, "%d\n", ccci_port_ver)` |

## 2. `dev_char_ioctl`, request by request

All of them are `port_char.c`, `dev_char_ioctl()` (`:508`), except the `'P'`
ones, which are `port_ipc.c`, `port_ipc_ioctl()`.

| request | shim answer | kernel |
|---|---|---|
| `CCCI_IOC_GET_CFG_SETTING` `0x40044327` | copies three `int`s, 12 bytes | `:832-839` `copy_to_user(arg, ccci_get_common_setting(md), sizeof(struct ccci_setting))`; the struct is `sim_mode, slot1_mode, slot2_mode` (`ccci_support.h:7-11`), so 12 bytes although the request declares `u32` |
| `CCCI_IOC_SIM_SWITCH_TYPE` `0x80044316` | stores and returns `md->sim_type`, logs `sim type(0x%x)` | `:683-687` `put_user(md->sim_type, arg)` and the log |
| `CCCI_IOC_STORE_SIM_MODE` `0x40044317` | stores into the fake setting, no reply bytes | `:817-826` `copy_from_user(&sim_mode, arg, 4)` then `exec_ccci_kern_func_by_md_id(0, ID_STORE_SIM_SWITCH_MODE, ...)` |
| `CCCI_IOC_UPDATE_SIM_SLOT_CFG` `0x40044326` | copies 16 bytes, logs `get s0..s3`, pushes `CCCI_MD_MSG_CFG_UPDATE` with word 0 | `:796-815` `copy_from_user(&sim_slot_cfg, arg, sizeof(sim_slot_cfg))` (`unsigned int[4]`), the log at `:804`, the setting write at `:806-808`, `ccci_send_virtual_md_msg(..., CCCI_MD_MSG_CFG_UPDATE, need_update)` at `:813` |
| `CCCI_IOC_GET_MD_SBP_CFG` `0x40044329` | `put_user(md->sbp_code_default)`, value `0`, return `0` | `:840-873`: with `CONFIG_MTK_MD_SBP_CUSTOM_VALUE` unset the source string is `""` (`:849-852`), `kstrtouint("")` fails with `-EINVAL`, so `sbp_code_default` keeps its `0` and `put_user` returns 0. The phone's stock run logged `get config sbp code:0!` (`stock-blobs.dmesg.txt`) |
| `CCCI_IOC_SEND_SIGNAL_TO_USER` `0x4004432b` | return 0, no signal sent | `:891-906` `copy_from_user(&sig_pid)`, `kill_proc_info(SIGUSR2, &sig_info, pid)`; the shim stops short of signalling, which the test cannot observe anyway |
| `CCCI_IOC_MD_RESET` `0x4300` | optional queued `CCCI_MD_MSG_RESET` | `:568-584` `md->ops->reset(md)`, then `ccci_send_virtual_md_msg(..., CCCI_MD_MSG_RESET, 0)` |
| `CCCI_IOC_SEND_RUN_TIME_DATA` `0x4307` | 0 for the monitor port | `:593-601` only `ch == CCCI_MONITOR_CH` reaches `md->ops->send_runtime_data()`; any other opener is refused with `-1` |
| `CCCI_IOC_GET_MD_INFO` `0x80044308` | returns the fake image version | `:602-605` `put_user(md->img_info[IMG_MD].img_info.version, arg)` |
| `CCCI_IOC_GET_MD_TYPE` `0x8004431f` | returns the fake `md->config.load_type` | `:736-739` |
| `CCCI_IOC_SET_MD_IMG_EXIST` `0x4004431d` | accepts 13 words | `:725-726` `copy_from_user(tmp_md_img_list, arg, MAX_IMG_NUM * 4)`; `MAX_IMG_NUM = 13` (`mt_ccci_common.h:53`) |
| `CCCI_IOC_DO_START_MD` `0x430d` | calls the fake start, return per scenario | `:632-635` `md->ops->start(md, 0)` |
| `CCCI_IOC_DO_STOP_MD` `0x430c` | return per scenario | `:636-639` `md->ops->stop(md, 1)` |
| `CCCI_IOC_RELOAD_MD_TYPE` `0x4319` | return per scenario | `:709-724` reloads the md type from NVRAM and re-reads the image list |
| `CCCI_IOC_SEND_BATTERY_INFO` `0x4315` | return 0 | `:704-708` |
| `CCCI_IPC_UPDATE_TIMEZONE` `0x5006` | journals the argument as `kern ipc timezone tz=%u`, return 0 | `port_ipc.c:180-183`: `CCCI_INF_MSG(..., "CCCI_IPC_UPDATE_TIMEZONE keep 0x%x\n", arg); current_time_zone = (int)arg;`. `current_time_zone` is `modem_cldma.c:3178`'s `feature_6_val[2]`, i.e. what the modem reads as its time zone |
| `CCCI_IPC_UPDATE_TIME` `0x5004` | journals once, return 0 | `port_ipc.c:164-168` `current_time_zone = (int)arg; send_new_time_to_md((int)arg);` under `FEATURE_MD_GET_CLIB_TIME` (`eccci/mt6735/ccci_config.h`) |
| `CCCI_IPC_WAIT_TIME_UPDATE` `0x5005` | returns 0 at once, logged once | `port_ipc.c:174-178` `wait_time_update_notify()` blocks until the modem asks |
| `CCCI_IOC_GET_EXT_MD_POST_FIX` `0x80044322` | with `CCCI_FS_POSTFIX` set, `fsddev` writes that string and 15 more bytes of zero into the caller's buffer and returns 0; without it, `-ENOTTY` | `port_char.c:771-777`: `copy_to_user((void __user *)arg, md->post_fix, IMG_POSTFIX_LEN)`, `ret = -EFAULT` on failure. The request is declared `_IOR(CCCI_IOC_MAGIC, 34, unsigned int)` (`mt_ccci_common.h:363`) but copies `IMG_POSTFIX_LEN` = 16 bytes (`:780`), so the shim copies 16 and the daemon reads a 16-byte buffer. The string is `md->post_fix`, set from `ccci_util_lib_load_img.c:936` `snprintf(active_post_fix, IMG_POSTFIX_LEN, "%d_%s_n", md_id + 1, type_str[i])`; the phone's stock run opened `/system/etc/firmware/dsp_1_lwg_n.bin` right after this ioctl (`fsd-stock` trace), which is the `"1_lwg_n"` in the test (`DSP_POSTFIX`). The shim's buffer is the caller's, not `md->post_fix`: it does not model `mb->post_fix` being empty before the image is loaded |
| anything else on these ports | `port_char.c:913-915` `default: ret = -ENOTTY`, journalled as `kern ioctl not implemented req=0x...` | same lines. This covers `0x4040432f` and `CCCI_IOC_DO_MD_RST` `0x4306`; `mt_ccci_common.h:328-377` defines 0..43 and 45 only |

## 3. The boot handshake the run is judged against

| what the world does | kernel |
|---|---|
| the modem's first message is `MD_INIT_START_BOOT` `0x0` with `reserved = MD_INIT_CHK_ID` `0x5555FFFF`, which moves `boot_stage` 0 -> 1 | `port_kernel.c:483-500`; constants `mt_ccci_common.h:692,702` |
| a `struct ccci_header`-only message logs `get old handshake message` | `port_kernel.c:492-493` |
| `MD_NORMAL_BOOT` `0x0` at stage 1 moves 1 -> 2, dumps the PMIC/initflow registers and broadcasts `READY` | `port_kernel.c:501-506` |
| `md_state` 1 -> 2 -> 3 shows up as `MD state N, M` on the monitor | `port_char.c:537-562` (`CCCI_IOC_GET_MD_STATE` logging) |
| the exclusion the fix rests on: the modem needs the file service between those two messages | `NOTES-mdboot.md` §2.3; the file service itself is only reachable through an opener of `/dev/ccci_fs` (`port_cfg.c:22`, `port_char.c:76-90`) |

## 4. What the emulated kernels do not model

Stated so nobody reads more into a passing run than is there:

* **No timing.** `sleep`/`usleep` in the mdinit shim are virtual and return at
  once, and the fsd case uses a 20 s deadline for a 600 x 10 ms real loop. A
  passing run says the daemon reaches the right states, not that it reaches
  them in the modem's window on hardware.
* **No modem.** No scenario plays the modem's own behaviour: the shim only
  replays the packets a scenario lists. Whether the modem really asserts when
  the file service is absent cannot be shown here (`NOTES-mdboot.md` §7).
* **`/dev/otp`.** The mdinit shim has no such node; the fsd shim maps it only
  far enough to be opened. No fuse access is modelled, deliberately.
* **`gettimeofday`.** The stock blob's swapped call (`0x9f9c`) lands on the
  build machine's libc through the shim, so the value it sends is whatever the
  stack held there; that is why the value is compared for the replacement only
  (`tests/ccci_mdinit/scenarios/20-fresh-boot.scn`).
* **Properties** are plain names and values with no `property_set` fan-out: a
  `pset` in the mdinit shim journals the write and stores it in the fake world,
  and it is the fsd case's status file, not the property service, that moves
  `mtk.md1.status` while the daemon runs.
