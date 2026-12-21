# AUDIT — misc: the emulated kernel in tests/sn_sandbox.c against the kernel source

`tests/run_sn.sh` runs the stock `bin/sn` under `run32` with
`tests/sn_sandbox.c` preloaded.  The sandbox answers six paths; every answer
is checked here against the kernel source of the running kernel
(`arch/arm64/configs/ct07_go_defconfig`: `CONFIG_MTK_PLATFORM="mt6735"`,
`CONFIG_USB_MTK_OTG=y`, `CONFIG_USB_GADGET=y`).

## /sys/class/android_usb/android0/iSerial

- Attribute exists and is writable: `DESCRIPTOR_STRING_ATTR(iSerial,
  serial_string)` at `drivers/usb/gadget/android.c:2324`, registered in the
  android0 device's attribute group at `:2340`; the macro
  (`android.c:2295-2320`) creates `DEVICE_ATTR(field, S_IRUGO | S_IWUSR, ...)`
  = mode 0644.  The device tree additionally does
  `chmod 0664` / `chown root system` (`init.mt6735.rc:559-560` in both the
  stock ramdisk and the A11 tree), which is why the stock service
  (`user system`, `group system sdcard_rw`) can write it.
- Store semantics — `android.c:2303-2315`: `if (size >= sizeof(buffer))
  return -EINVAL;` (buffer is `serial_string[256]`, `:163`); then
  `if (sscanf(buf, "%s", buffer) == 1) return size; return -1;`.  The sandbox
  implements exactly this: count >= 256 → -1/EINVAL; no whitespace-delimited
  token → -1/EPERM (the kernel's -1 reaches write(2) as errno 1); otherwise
  the first token is stored and the full count is returned.  Verified
  dynamically in scenario E (`AB CD` → state `AB`, return 5).
- Show semantics — `android.c:2299-2302`: `sprintf(buf, "%s", buffer)`; the
  sandbox answers reads the same way (sn never reads it).
- Initial content — `android.c:2477-2478`: `strncpy(serial_string,
  "0123456789ABCDEF", ...)` under "Default strings - should be updated by
  userspace".  The sandbox seeds the same value; scenario A checks it is
  still there after a run with no opensesame file.
- Empty string means no serial descriptor — `android.c:2207-2211`
  (`if (serial_string[0] == 0x0) cdev->desc.iSerialNumber = 0`).
- Zero-length write — `fs/sysfs/file.c:106-116` (`sysfs_kf_write`):
  `if (!count) return 0;` before calling the store.  The sandbox returns 0
  without touching the state; scenario H checks sn's reaction (it logs
  `Fail to write  ret=0` and retries).
- Write path in general — `fs/kernfs/file.c:265-310`
  (`kernfs_fop_write`): the buffer is NUL-terminated and
  `min(count, PAGE_SIZE)` bytes are passed on; the store's return value goes
  back to write(2) unchanged (`fs/sysfs/file.c:115`).

## /sys/devices/platform/mt_usb/cmode and /sys/class/udc/musb-hdrc/device/cmode

- One attribute, two paths.  The platform driver is named `"mt_usb"`
  (`drivers/misc/mediatek/usb20/mt6735/usb20.c:136`, again at `:1455`), built
  because `drivers/misc/mediatek/Makefile:72` adds `usb20/` under
  `CONFIG_USB_MTK_HDRC` (default y, `drivers/misc/mediatek/usb20/Kconfig:1-5`)
  and `drivers/misc/mediatek/usb20/Makefile` adds `$(CONFIG_MTK_PLATFORM)/`
  = `mt6735/`.  `DEVICE_ATTR(cmode, 0664, mt_usb_show_cmode,
  mt_usb_store_cmode)` at `usb20.c:809` is attached with
  `device_create_file(&pdev->dev, &dev_attr_cmode)` at `usb20.c:1359` →
  `/sys/devices/platform/mt_usb/cmode`.  The UDC is the musb gadget
  (`musb-hdrc`); `/sys/class/udc/musb-hdrc/device` is a symlink to that same
  platform device, so the second path resolves to the same attribute.  The
  sandbox maps both paths to one backing file and one state variable.
- Store semantics — `usb20.c:740-` (`mt_usb_store_cmode`): `kstrtol(buf, 10,
  &tmp)`; on parse failure it returns `count` with no state change; a value
  `>= CABLE_MODE_MAX` is clamped to `CABLE_MODE_NORMAL`; on a change the
  driver marks IPO off/on, calls `mt_usb_disconnect()`, updates `cable_mode`,
  `mdelay(10)` and `usb_check_connect()` (which reconnects when a cable is
  present) — i.e. writing 0 disconnects the gadget and writing 1 reconnects
  it, which is what forces the host to re-enumerate.  The sandbox implements
  the parse, the clamp and the state change; the disconnect/connect itself
  has no userspace-visible effect beyond the state, and is logged.
- Enum values — `drivers/misc/mediatek/usb20/mt6735/usb20.h:60-64`:
  `CABLE_MODE_CHRG_ONLY = 0, CABLE_MODE_NORMAL, CABLE_MODE_HOST_ONLY,
  CABLE_MODE_MAX` (3).  Initial state `cable_mode = CABLE_MODE_NORMAL`
  (`usb20.c:66`); the sandbox seeds 1.
- Show semantics — `usb20.c:733-737`: `scnprintf(buf, PAGE_SIZE, "%d\n",
  cable_mode)`; the sandbox answers reads the same way.
- Known emulation limits (not exercised by sn, which writes one byte):
  the sandbox's parse buffer is 64 bytes where the kernel passes up to
  PAGE_SIZE (`fs/kernfs/file.c:276-278`); a longer digit string would parse
  differently (kernel: -ERANGE → no change, return count).

## sleep()

Interposed to return immediately; the requested seconds are logged and
checked (10 s between retries, 2 s inside the cmode toggle).  Only wall-clock
time changes, no kernel answer is involved.

## What the sandbox does not emulate

- File permissions are the backing files' real modes (seeded 0664 for the
  sysfs files); the kernel modes are cited above.  `access()` results therefore
  depend on the seeded tree, which is the point of the scenarios.
- The xlog printer (`__xlog_buf_printf`) is interposed and logged, not
  answered: its real backend is MTK libcutils and writes to the Android log,
  which has no kernel counterpart here.  The record layout
  `{tag_str, fmt_str, prio}` matches `components/ccci`'s `struct xlog_record`
  and the 12-byte records found in sn's `.data.rel.ro.local`.
