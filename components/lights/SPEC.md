# lights.<platform>.so — specification

Blob under study: the stock `lights.mt6737t.so` from the Ctyon CT07 (MT6737T) firmware. Line references to `device-ct07` and `ct07_*defconfig` are that phone's device tree and kernel; they are evidence, not requirements.
(18052 bytes, ARM EABI5, Thumb-2, `.note.android.ident` API 23, built with
clang 3.6 + gold, DT_NEEDED: `liblog.so libc++.so libdl.so libc.so libm.so`).

A second blob is specified in §10-§12: the stock `lights.mt6757.so` from the
Meizu Pro 7s (MT6757, kernel 4.4) Flyme 6 dump. The replacement serves both
blobs from one source; the Pro 7s differences are run-time configuration
(`devices/meizu-pro7s/lights/lights.conf`, keys documented in CONFIG.md),
not a fork.

Addresses below are virtual addresses in the blob's `.text` (0xd3c..0x2e74;
the code above ~0x16ea is the linked-in libc++abi unwinder and is not part of
the HAL). `.rodata` is 0x3040..0x3b07, `.data` 0x5000..0x508c,
`.bss` 0x508c..0x50d5.

Evidence for every claim is given as `blob 0xADDR` (the function or
instruction) or `file:line` in the kernel/AOSP trees.

## 1. Exported interface

Only one symbol matters to the loader:

| symbol | address | size | note |
|---|---|---|---|
| `HMI` (`HAL_MODULE_INFO_SYM`) | `.data` 0x500c | 128 | `struct hw_module_t` |
| `open_lights` | 0xe58 (thumb bit → 0xe59) | 0x9a | via `HMI.methods->open` |
| `init_globals` | 0xe1c | 48 | exported but internal (runs under `pthread_once`) |
| `led_wait_delay` | 0x119c | 62 | exported but internal (nanosleep wrapper) |

`HMI` field by field, read from the relocated `.data` image:

| off | field | value | evidence |
|---|---|---|---|
| 0x00 | `tag` | `0x48574d54` = `HARDWARE_MODULE_TAG` | .data 0x500c |
| 0x04 | `module_api_version` / `hal_api_version` | 0 / 0 | .data 0x5010 = 0 |
| 0x08 | `id` | `"lights"` (0x30a8) | .data 0x5014 |
| 0x0c | `name` | `"MTK lights Module"` (0x342e) | .data 0x5018 |
| 0x10 | `author` | `"MediaTek"` (0x3440) | .data 0x501c |
| 0x14 | `methods` | 0x5004 → `{ open = open_lights }` | .data 0x5020, 0x5004 |
| 0x18 | `dso` | 0 | .data 0x5024 |

Both version fields are **0**, not `HARDWARE_MAKE_API_VERSION(1,0)` as in the
AOSP reference module. Nothing in the Android 11 loader reads them
(`hardware/libhardware/hardware.c` has no reference to `module_api_version` or
`hal_api_version`), so this is informational. A replacement that keeps 0/0 is
bit-identical to the blob; that is what this tree does.

## 2. Structures

### light_state_t (input to set_light) — 20 bytes

| off | type | field |
|---|---|---|
| 0x00 | `unsigned int` | `color` (ARGB; the HAL only ever uses the low 24 bits, plus the top byte in the battery/notification path) |
| 0x04 | `int` | `flashMode` (0 none, 1 timed, 2 hardware) |
| 0x08 | `unsigned int` | `flashOnMS` |
| 0x0c | `unsigned int` | `flashOffMS` |
| 0x10 | `int` | `brightnessMode` (never read by this blob) |

Evidence: read at blob 0x1544 (`[r0]` = color), 0x1546 (`[r0,#4]` = flashMode),
0x1552 (`[r0,#8]`), 0x1558 (`[r0,#0xc]`); the 20-byte copy at 0x16b6-0x16c0
(`ldm`/`stm` of 4 words + 1 word) in `set_light_battery` shows `sizeof` = 20.
`brightnessMode` is not referenced anywhere in the module.

### hw_device_t + light_device_t — 0x44 bytes

`open_lights` allocates exactly 0x44 bytes (`blob 0xd6`–`0xd8`: `movs r0,#0x44;
bl malloc`), zeroes them (`memset` 0x44), then sets:

| off | field | value | evidence |
|---|---|---|---|
| 0x00 | `common.tag` | `0x48574454` = `HARDWARE_DEVICE_TAG` | blob 0xef0 |
| 0x04 | `common.version` | 0 (from memset) | — |
| 0x08 | `common.module` | the `hw_module_t*` argument | blob 0xef2 |
| 0x3c | `common.close` | `close_lights` (0xe4c) | blob 0xeec |
| 0x40 | `set_light` | per-id function, see §3 | blob 0xef4 |

So `hw_device_t` is 0x40 here (`close` at 0x3c, 12 reserved words at 0x0c) and
`light_device_t` is 0x44. `close_lights` (0xe4c) is `free(dev); return 0;`.

## 3. `open_lights(module, id, device)` — blob 0xe58

`strcmp` chain against `.rodata`, in this order, then a `pthread_once` and the
allocation above:

| id string | `.rodata` | set_light | function |
|---|---|---|---|
| `"backlight"` | 0x306d | 0x10c8 | `set_light_backlight` |
| `"keyboard"` | 0x3077 | 0x1008 | `set_light_keyboard` |
| `"buttons"` | 0x3080 | 0xfc4 | `set_light_buttons` |
| `"battery"` | 0x3088 | 0x16a4 | `set_light_battery` |
| `"notifications"` | 0x3090 | 0x1660 | `set_light_notifications` |
| `"attention"` | 0x309e | 0x1074 | `set_light_attention` |
| anything else | — | — | `return -EINVAL` (blob 0xefa: `mvn r0,#0x15` = 0xffffffea) |

`"bluetooth"` and `"wifi"` (present in the Android 11 `lights.h`) are rejected
with `-EINVAL`, exactly like the blob.

## 4. Global state and start-up order

`init_globals` (0xe1c) runs once under `pthread_once` from the first successful
`open_lights`:

1. `pthread_mutex_init(&g_lock, NULL)` — mutex at `.bss` 0x50ac.
2. `g_trackball_exists = (access("/sys/class/leds/jogball-backlight/brightness", W_OK) == 0)`
   — flag at `.bss` 0x50a8; the blob computes it branch-free: `clz(access()) >> 5`.
   The access mode is **2 (`W_OK`)**, not `F_OK` (blob 0xe2a: `movs r1, #2`), so the
   flag means "the jogball brightness node is writable".

Other statics, all written only while `g_lock` is held except where noted:

| `.bss`/`.data` | type | meaning |
|---|---|---|
| 0x50ac | `pthread_mutex_t` | `g_lock` |
| 0x50a8 | `int` | `g_trackball_exists` |
| 0x5094 | `light_state_t` (20 B) | `g_battery_state`, copied from `set_light_battery` |
| 0x50bc | `light_state_t` (20 B) | `g_notification_state` |
| 0x50b0 | `int` | `g_attention_ms`: `flashOnMS` when `flashMode==2`, 0 when `flashMode==0` |
| 0x50d0 | `int` | last `buttons` colour (`color & 0x00ffffff`), written, never read |
| 0x5090 | `int` | last level pushed to the green LED (0 off / 1 blink / 2 steady) |
| 0x50b4 | `int` | same, blue |
| 0x50b8 | `int` | same, red |
| 0x5008 (`.data`) | `int`, initialised to `0xff000000` | last LCD brightness written, read by the trackball helper |

The `.bss` layout falls out of those addresses without gaps:
`0x508c` `pthread_once` control, `0x5090` green cache, `0x5094` battery state
(20 B), `0x50a8` trackball flag, `0x50ac` mutex, `0x50b0` attention ms,
`0x50b4` blue cache, `0x50b8` red cache, `0x50bc` notification state (20 B),
`0x50d0` buttons colour, end `0x50d5` = `__bss_start + 0x49`.

## 5. Sysfs interface — the only I/O the module performs

Two tiny writers, both `open` → `snprintf` → `write` → `close`:

`write_int(path, value)` (0xf40):
```
fd = open(path, O_RDWR)                       /* 2 */
ALOGD("write_int open fd=%d\n", fd)
if (fd < 0) return -errno
snprintf(buf, 20, "%d\n", value)
amt = write(fd, buf, strlen(buf))
close(fd)
return (amt == -1) ? -errno : 0
```
Evidence: flag 2 at blob 0xf48, log at 0xf66, `%d\n` at 0x30c5, size 20 at
0xf78, `adds r5,#1; beq` (== -1) at 0xf92.

`write_string(path, value)` (0x1134): identical but `open(path, O_WRONLY)` (1)
and `snprintf(buf, 20, "%s", value)` (`"%s"` at .rodata 0x314c). It does **not**
log — there is no `__android_log_print` call in it (blob 0x1134-0x1192); the
`"write_int open fd=%d"` string is used only by `write_int`.

`led_wait_delay(ms)` (0x119c): `tv_sec = 0`, `tv_nsec = ms * 1000000`, then
`while (nanosleep(&ts, &ts) == -1 && errno == EINTR)`. On any other error it
calls `perror("nanosleep")` and returns `errno`; on success returns 0.

The complete file list, from `.data.rel.ro.local` (0x4dcc..0x4e08, 16
`char*` objects, all `R_ARM_RELATIVE` to `.rodata`):

| symbol | path |
|---|---|
| `LCD_FILE` | `/sys/class/leds/lcd-backlight/brightness` |
| `KEYBOARD_FILE` | `/sys/class/leds/keyboard-backlight/brightness` |
| `BUTTON_FILE` | `/sys/class/leds/button-backlight/brightness` |
| `TRACKBALL_FILE` | `/sys/class/leds/jogball-backlight/brightness` |
| `RED_LED_FILE` | `/sys/class/leds/red/brightness` |
| `RED_TRIGGER_FILE` | `/sys/class/leds/red/trigger` |
| `RED_DELAY_ON_FILE` | `/sys/class/leds/red/delay_on` |
| `RED_DELAY_OFF_FILE` | `/sys/class/leds/red/delay_off` |
| `GREEN_*` | same four under `/sys/class/leds/green/` |
| `BLUE_*` | same four under `/sys/class/leds/blue/` |

No sockets, no properties, no other files, no child processes, no threads
(the mutex is taken, nothing is spawned). Log tag is `"lights"`, all messages
at `ANDROID_LOG_DEBUG` (priority 3).

### Which of these files exist on CT07

`drivers/misc/mediatek/leds/leds_drv.c:643-668` registers one `led_classdev`
per DTS child whose `led_mode` is not `MT65XX_LED_MODE_NONE`
(`leds_drv.c:644`, `continue` at `:646`), with `led_classdev_register` at
`leds_drv.c:668`. Mode 0 is `NONE`, 3 is `PMIC`, 5 is `CUST_BLS_PWM`
(`drivers/misc/mediatek/leds/mt6735/leds_sw.h:20-25`). The platform device is
registered unconditionally when `CONFIG_OF` is set (`leds_drv.c:816-831`), so the
class devices appear under `/sys/devices/platform/leds-mt65xx/leds/` (the path
`device-ct07/rootdir/ueventd.mt6735.rc:85-90` assumes).

The project this kernel is configured for is `vz6737t_35g_a_m0`
(`arch/arm64/configs/ct07_go_defconfig:179`, `arch/arm/configs/ct07_defconfig:182`),
and in `arch/arm64/boot/dts/vz6737t_35g_a_m0.dts:3346-3394` (the DTS of the
running arm64 kernel; `arch/arm/boot/dts/vz6737t_35g_a_m0.dts:3344-3392` is the
same block in the arm tree, which differs only in clock and enable-method
properties):

| node | `led_mode` | registered | channel |
|---|---|---|---|
| `mediatek,red` | 0 (dts:3348) | **no** | data 1 |
| `mediatek,green` | 0 (dts:3355) | **no** | data 1 |
| `mediatek,blue` | 0 (dts:3362) | **no** | data 1 |
| `mediatek,jogball-backlight` | 0 (dts:3369) | **no** | data 1 |
| `mediatek,keyboard-backlight` | 3 (dts:3376) | yes | PMIC, data 1 = ISINK1 |
| `mediatek,button-backlight` | 3 (dts:3383) | yes | PMIC, data 2 = ISINK2 |
| `mediatek,lcd-backlight` | 5 (dts:3390) | yes | CUST_BLS_PWM, data 1 |

Consequence, and it drives the test matrix: on this phone only
`lcd-backlight`, `keyboard-backlight` and `button-backlight` exist. Every write
to `red/`, `green/`, `blue/`, `jogball-backlight/` fails with `ENOENT`, and
`g_trackball_exists` is 0, so the trackball helper (§7) is dead code here. The
LED blink paths still run: they burn their 11×`access` probe with 5 ms sleeps
and log, then fail every `write_int`. They are kept in the replacement because
the framework does call `battery`/`notifications`/`attention`, and because a DTS
change could light the LEDs up.

### Who may write them, and by which process

The LED attributes are created by the LED class core with mode `0644` and owner
`root:root`: `brightness` is `DEVICE_ATTR_RW` = `S_IWUSR|S_IRUGO`
(`drivers/leds/led-class.c:54`, `include/linux/sysfs.h:96`), `trigger` is
created 0644 (`led-class.c:67`), and `delay_on`/`delay_off` are created 0644 by
the timer trigger (`drivers/leds/trigger/ledtrig-timer.c:73-74`, and only while
that trigger is active: `timer_trig_activate` at `:74-93` creates them,
`timer_trig_deactivate` at `:97-107` removes them). The nodes come from
`__kernfs_create_file` (`fs/sysfs/file.c:256`) on a zeroed kernfs node
(`fs/kernfs/dir.c:515`), so uid and gid are 0; nothing in this driver sets
another owner.

The module is loaded by the Android 11 light HAL service, not by
system_server: `LightsService` falls back to the JNI `setLight_native`
(`frameworks/base/services/core/java/com/android/server/lights/LightsService.java:443`),
the JNI talks HIDL `android.hardware.light@2.0::ILight`
(`frameworks/base/services/core/jni/com_android_server_lights_LightsService.cpp:161,166`),
and that service's passthrough implementation opens the legacy module with
`hw_get_module("lights")` and one `open` per logical light
(`hardware/interfaces/light/2.0/default/Light.cpp:134-152`, `:157-176`;
`set_light` at `:67`). Its rc runs it as `user system / group system`
(`hardware/interfaces/light/2.0/default/android.hardware.light@2.0-service.rc:4-5`),
and `hw_get_module` searches `/vendor/lib/hw`, then `/odm/lib/hw`, then
`/system/lib/hw` (`hardware/libhardware/hardware.c:39-45,183-190`).

So the writer is uid system, and the platform's own init script already gives it
the nodes it needs:

| node | attribute | owner and mode when the HAL runs | writable by uid system? |
|---|---|---|---|
| `lcd-backlight` | `brightness` | `system:system`, 0644 - `chown system system` in the framework's `init.rc:912` (in `on boot`, `:836`); the device tree also `chmod 0664`s it (`init.mt6735.rc:595`) | **yes** |
| `keyboard-backlight` | `brightness` | `system:system` (`init.rc:911`) | **yes** |
| `button-backlight` | `brightness` | `system:system` (`init.rc:913`) | **yes** |
| `jogball-backlight`, `red`, `green`, `blue` | `brightness` | `system:system` (`init.rc:914,915,916,917`) | yes, but the nodes do not exist (§5.1) |
| `lcd/keyboard/button/jogball/red/green/blue` | `trigger` | `system:system` (`init.mt6735.rc:607-613`) | yes |
| `red/green/blue` | `delay_on`, `delay_off` | rule in `ueventd.mt6735.rc:85-90`; the nodes only exist while the timer trigger is active and the devices do not exist | n/a |

SELinux is not a blocker either: `sysfs_leds` is labelled
(`system/sepolicy/private/genfs_contexts:115`) and `hal_light` has `file` write
on it (`system/sepolicy/prebuilts/api/26.0/nonplat_sepolicy.cil:3155`).

Round 4 first concluded the opposite (that all three brightness writes would fail
with `EACCES`, from the attribute mode and `init.mt6735.rc:595` alone) and
carried a device-tree patch for it. **That was wrong**: the platform `init.rc`
chowns the nodes to system in `on boot`, so the answer on the phone is the
`ct07` fixture's - writable - and the patch is gone. The `denied` fixture keeps
the refused answer, as the answer the kernel gives *if* that chown is ever
missing.

### What the keypad light needs

1. a `keyboard-backlight` class device - the kernel has one (DTS `led@4`, PMIC
   ISINK1, registered at `leds_drv.c:668`); the keypad driver does not touch it
   itself (no reference to the led driver or to a backlight in
   `drivers/input/keyboard/mediatek/kpd.c`);
2. a brightness node the writer may write - **not** the case today, see above;
3. a `set_light("keyboard", ...)` with a non-zero level. In Android 11 that
   comes from `PowerManagerService` only:
   `mKeyboardLight.setBrightness(mKeyboardVisible ? keyboardBrightness : OFF)`
   (`PowerManagerService.java:2473-2485`), with `keyboardBrightness` valid only
   if `mKeyboardBrightness` (read from
   `config_keyboardBrightnessSettingDefaultFloat`, `:1040`) or a window-manager
   override is valid; `mKeyboardVisible` comes from the input device's keyboard
   state (`:5540`). `DisplayPowerController.java:902-917` only ever turns the
   keypad light **off** (and the second of those two branches calls
   `buttonsLight`, a framework copy-paste bug, so it does not even do that).
   The default of `config_keyboardBrightnessSettingDefaultFloat` is **unknown**:
   the Android 11 tree at `$T` is a partial checkout and the resource is not in
   it. `grep config_keyboardBrightnessSettingDefaultFloat` in `$T` returns only
   the reference in `PowerManagerService.java`.

### What the notification light needs

1. a registered `led_classdev` for a colour: `red`, `green` and `blue` are all
   `led_mode 0` in the DTS (`:3348`, `:3355`, `:3362`), so the kernel creates no
   such class device and nothing can light them from userspace on this board.
   `init.mt6735.rc:611-613` chowning their `trigger` nodes is a template leftover;
   it succeeds only for the nodes that exist;
2. even with a DTS change, the module's own sequence removes it again: on
   `notifications` the blob pushes the notification colour and then the stored
   battery state, and with an empty battery colour that last call switches all
   three LEDs off (blob 0x162a-0x1644: `set_led_state(&g_notification_state)`
   for `Allen:2` then the tail call `set_led_state(&g_battery_state)`). Verified
   by reading the disassembly, and the replacement does the same - this is the
   stock behaviour, not a defect of ours;
3. the framework side exists (`PowerManagerService` `mAttentionLight`,
   `NotificationManagerService` -> `LightsService`), but with no class device it
   ends at the `ENOENT` writes above.

## 6. Behaviour of each `set_light`

All functions take `g_lock` for their whole body except the two writers.

### backlight — 0x10c8
```
color = state->color
brightness = ((77 * ((color>>16)&0xff)) + (150 * ((color>>8)&0xff)) + (29 * (color&0xff))) >> 8   /* arithmetic shift */
g_backlight = brightness                      /* .data 0x5008 */
err = write_int(LCD_FILE, brightness)
if (g_trackball_exists) err = set_trackball();        /* 0x1040, §7 */
return err
```
Evidence: constants 0x96=150, 0x4d=77, 0x1d=29 at blob 0x10ca/0x10e0/0x10da;
the `>>8` is `asrs` at 0x10ec; `str r4,[0x5008]` at 0x10fe; the conditional call
at 0x1106-0x110e. `flashMode` and `brightnessMode` are ignored: `LIGHT_FLASH_TIMED`
on the backlight does **not** blink, and `BRIGHTNESS_MODE_LOW_PERSISTENCE` is
never rejected with `-ENOSYS` (the device reports `version = 0`, so the
framework never sends it).

### keyboard — 0x1008
```
onoff = (state->color & 0x00ffffff) ? 0xff : 0
return write_int(KEYBOARD_FILE, onoff)
```
### buttons — 0xfc4
```
onoff = (state->color & 0x00ffffff) ? 0xff : 0
g_button_color = state->color & 0x00ffffff      /* .bss 0x50d0 */
return write_int(BUTTON_FILE, onoff)
```
Both ignore `flashMode`. Note the value is a 0/255 switch, not the colour.

### battery — 0x16a4
```
lock
g_battery_state = *state                       /* 20-byte copy */
if (g_trackball_exists) set_led_state(state)   /* 0x1540 */
update_battery_led()                           /* 0x160c */
unlock
return 0
```
### notifications — 0x1660
```
lock
g_notification_state = *state
if (g_trackball_exists) set_trackball()        /* 0x1040, no arguments */
update_battery_led()                           /* 0x160c */
unlock
return 0
```
### attention — 0x1074
```
lock
if (state->flashMode == 2) g_attention_ms = state->flashOnMS
else if (state->flashMode == 0) g_attention_ms = 0
else /* flashMode == 1 */ leave it alone
if (g_trackball_exists) set_trackball()
unlock
return 0
```
`attention` never writes to sysfs on this device; the colour is ignored.

### update_battery_led — 0x160c
```
if (g_battery_state.color & 0x00ffffff) {
    ALOGD("Allen:1\n")
} else {
    ALOGD("Allen:2\n")
    set_led_state(&g_notification_state)
}
return set_led_state(&g_battery_state)
```
This is the blob's priority rule: a battery colour with any RGB component wins,
otherwise the notification state is pushed **and then** the (empty) battery
state is pushed again, which switches every LED off. That second call is not a
transcription error — it is a tail call at blob 0x1644 that both paths reach.
The practical effect on a phone that has no red/green/blue LED is only the log
line.

### set_led_state — 0x1540
```
color = state->color
if (state->flashMode == 1) { onMS = state->flashOnMS; offMS = state->flashOffMS; }
else                       { onMS = 0;               offMS = 0; }
ALOGD("set_led_state colorRGB=%08X, onMS=%d, offMS=%d\n", color, onMS, offMS)
if ((color >> 24) == 0) goto all_off
red = (color>>16)&0xff; green = (color>>8)&0xff; blue = color&0xff
if (red)        { set_led_green(0); set_led_blue(0); set_led_red(red, onMS, offMS); }
else if (green) { set_led_red(0);   set_led_blue(0); set_led_green(green, onMS, offMS); }
else if (blue)  { set_led_red(0);   set_led_green(0); set_led_blue(blue, onMS, offMS); }
else all_off:   { set_led_red(0);   set_led_green(0); set_led_blue(0); }
return 0
```
Precisely, from 0x159a/0x15bc/0x1578: red>0 → red only; red==0 && green>0 →
green only; red==0 && green==0 && blue>0 → blue only; else all off. In every
branch the other two colours are switched off first, in the order the branch
shows above (red branch: green then blue; green and blue branches: red first;
all-off: red, green, blue). A colour whose
top byte (`color >> 24`) is zero skips straight to "all off" — i.e. the ALPHA
byte acts as an "LEDs enabled" flag, independent of the RGB content.

### set_led_red / set_led_green / set_led_blue — 0x11e4 / 0x1308 / 0x1424
Identical apart from the paths, the log string and the per-colour cache:
```
level = (value == 0) ? 0 : ((onMS == 0 || offMS == 0) ? 2 : 1)
if (level == cache) return -1
ALOGD("blink_<c>, level=%d, onMS=%d, offMS=%d\n", value, onMS, offMS)
switch (level) {
case 0:  write_int(<C>_LED_FILE, 0); break;
case 1:  write_int(<C>_LED_FILE, 0);
         if (<c> == red) led_wait_delay(300);     /* only the red path waits */
         write_string(<C>_TRIGGER_FILE, "timer");
         for (i = 11; i; ) {                        /* 11 probes, 10 log lines */
             if (access(<C>_DELAY_OFF_FILE, F_OK) != 0) { i--; if (!i) break;
                 ALOGD("<C>_DELAY_OFF_FILE doesn't exist or cannot write!!\n");
                 led_wait_delay(5); continue; }
             if (access(<C>_DELAY_OFF_FILE, R_OK|W_OK) != 0) { i--; if (!i) break;
                 ALOGD(...); led_wait_delay(5); continue; }
             break;
         }
         write_int(<C>_DELAY_OFF_FILE, offMS);
         write_int(<C>_DELAY_ON_FILE,  onMS);
         break;
case 2:  write_string(<C>_TRIGGER_FILE, "none");
         write_int(<C>_LED_FILE, 0xff);
         break;
}
cache = level;
return 0
```
Two details here are easy to get wrong and were caught by the differential
test rather than by reading:

* the `level=` field of the log line is the requested **value** (0 or the colour
  byte, e.g. 255), not the 0/1/2 classification that drives the state machine
  (blob 0x11e8 copies the argument into `r3`, which is the first vararg);
* only the **red** path sleeps 300 ms between `brightness = 0` and
  `trigger = timer` (blob 0x1244). Green (0x1368) and blue (0x1484) go straight
  from the brightness write to the trigger write.

The early `return -1` on an unchanged level is what makes repeated identical
`set_light` calls cheap, and it is observable: the second identical call
produces no sysfs traffic and no log line.

## 7. Trackball helper — 0x1040 (dead on CT07)

```
if (g_attention_ms == 7) { if (g_backlight) g_attention_ms = 0; }
else if (g_attention_ms == -1) return 0;
return write_int(TRACKBALL_FILE, g_attention_ms)
```
`7` is compared literally; what it means in MTK's design is **a guess** (most
likely "max level" of the jogball LED) and cannot be settled without the MTK
source. It never executes on this phone because `g_trackball_exists == 0`.

## 8. Error paths

* Unknown module id → `-EINVAL` from `open`.
* `malloc` result is not checked (a NULL `dev` would fault on the first store;
  the blob does the same).
* Every sysfs failure is swallowed into the return value of `write_int`
  (`-errno`), which the framework logs and ignores. A missing LED is not an
  error condition.
* `close` always frees and returns 0.

## 9. What is *not* in this blob

No `/dev` nodes, no ioctls, no `property_get`, no binder, no threads, no
`epoll`. Anybody adding those to a replacement would be adding behaviour the
stock module does not have.

## 10. Second blob: the Meizu Pro 7s `lights.mt6757.so`

Source: `system/vendor/lib/hw/lights.mt6757.so` in the Pro 7s stock dump
(Flyme 6 / Android 7.0), 18076 bytes, ELF32 ARM EABI5. The LOS 20 device
tree does not ship this blob (it has an open AIDL lights service instead);
the dump is the only source. Addresses below are virtual addresses in its
`.text` (0xd48..0x2f98); `HMI` is at `.data` 0x5008, `open_lights` at 0xedc
(read from `HMI.methods`), `init_globals` 0xea9, `led_wait_delay` 0xe29.

Method: both blobs were run under the same harness
(`tests/harness.c` + `tests/sysfs_sim.so`) over the same fixtures and their
traces diffed; every difference below was also read in the disassembly
(capstone, Thumb). Function addresses are from the id->handler literal pools
at 0xfb4..0xfe8.

Id dispatch (pro7s): `backlight`→0xff8, `backlight1`→0x105c, `keyboard`→0x10a4,
`buttons`→0x10d8, `battery`→0x110c, `notifications`→0x1178, `attention`→0x1342;
anything else → `-EINVAL` (`mvn r0,#0x15` at 0xf36). The CT07 blob rejects
`backlight1`; the pro7s blob accepts it (§10.4).

### 10.1 D1 — per-write log lines

pro7s `write_int` (0x13a4) logs `ALOGD("write %d to %s", value, path)`
**before** `open`, then keeps the CT07 `ALOGD("write_int open fd=%d\n")`.
pro7s `write_string` (0x18b4) logs `ALOGD("write %s to %s", value, path)`
before `open` (O_WRONLY); the CT07 `write_string` logs nothing. Neither log
line ends with `\n`. Evidence: every `WRITE` in the pro7s traces is preceded
by its `LOG` line; the CT07 traces have no such line. Config key:
`log_writes`.

### 10.2 D2 — battery handler: no Allen logs, no blink preamble, reversed push order

`set_light_battery` (0x110c) is structurally identical to CT07's (state copy,
`if (g_trackball_exists) set_led_state(state)`, `update_battery_led()` — the
guard was verified by counting `set_led_state` log lines with the jogball node
present vs absent: 2 vs 1), but:

* no `Allen:1`/`Allen:2` log lines anywhere in the pro7s traces;
* the RGB blink path (`set_led_*`) drops the `<led>/brightness 0` preamble
  write and the red-only 300 ms `led_wait_delay` before `trigger "timer"`:
  pro7s goes straight to the trigger write. Evidence: differential traces for
  timed red/green battery cases; CT07 has the preamble write + `NANOSLEEP
  0.3`, pro7s has neither. Config keys: `allen_logs`, `blink_preamble`;
* `update_battery_led` pushes the two stored states in the **opposite
  order** when the battery colour is empty: the battery state first, the
  notification state after it (CT07: notification state, then the battery
  state as a tail call). Evidence: a battery call with an RGB-zero colour
  logs the battery colour before the (zero) notification colour in the
  stock trace, where CT07 logs them the other way round; a directed probe
  (notifications `ff00ff00` timed, then battery `0`) shows three
  `set_led_state` lines with the jogball node present — the guarded first
  call, the battery state, the notification state — all `00000000`, which
  also proves the mx-led notification handler (§12) does **not** store the
  notification state anywhere a later battery call can see it. Config key:
  `notification_first`.

The steady path (trigger `none` + brightness 0xff) is unchanged.

### 10.3 D3 — notifications: complete rewrite to the mx-led trigger

See §12. Config keys: `notifications_backend=mxled`,
`notification_trigger_node`.

### 10.4 D4 — new id `backlight1` (sub-backlight)

`set_light_backlight1` (0x105c): same RGB weighting as `backlight`
(`muls 0x1d` on B, `mla 0x96` on G, `mla 0x4d` on R, `lsrs 8` — verified
values: red 76, green 149, blue 28, white 255, 0xabcdef 198, 0x808080 128),
written with `write_int` to `/sys/class/leds/sub-backlight/brightness`.
`flashMode` and alpha are ignored (0xff000000 → 0), the trackball helper is
not called, `g_backlight` is not stored, and the write's error is returned
(-2 on ENOENT, verified with the node absent). The lock is held. Config key:
`sub_backlight_node` (without it the id is rejected with -EINVAL, like CT07).

### 10.5 Identical between the two blobs

backlight/keyboard/buttons/attention device operations; the once-per-process
`access(jogball-backlight/brightness, W_OK)` probe in `init_globals` (runs
only after a successful open); all return values except `backlight1`; the
battery steady path; the level-cache early return in `set_led_*`.

## 11. Pro 7s kernel: which LED nodes exist

Citations are against the pristine kernel drop (`pro7s-kernel-4.4-base`) and
the decompiled stock boot DTB (`stock-boot-dtb.dts` in the dump); the
`los20/kernel/meizu/pro7s` tree is a shared working tree other streams
modify and was not used as evidence.

* `drivers/misc/mediatek/leds/mt6757/mtk_leds.c:95-101` — class names
  `red, green, blue, jogball-backlight, keyboard-backlight, button-backlight,
  lcd-backlight` (same names as CT07).
* `drivers/misc/mediatek/leds/mtk_leds_drv.c:631-633` — `mt65xx_leds_probe`
  skips any DTS child whose `led_mode` is `MT65XX_LED_MODE_NONE` (0;
  enum at `mt6757/mtk_leds_sw.h:32-38`).
* Stock DTB `led@0..5` (red, green, blue, jogball, keyboard, button) all have
  `led_mode = <0x00>` → **not registered**. `led@6` lcd-backlight has
  `led_mode = <0x04>` (CUST_LCM) → registered. `led@7` has
  `compatible = "mediatek,sub-backlight"`, `led_mode = <0x04>`.
* `sub-backlight`: the string is present in the stock boot kernel binary, so
  the stock kernel registers the node, but the registering driver is **not in
  the released kernel source** (Meizu source drop is incomplete here) —
  marked as binary evidence, not source evidence.
* `mx-led`, `rt5081_pmu_led2/3/4`: registered by the RT5081 PMIC rgbled
  driver, which takes the class names from the DT `rt,led_name` property
  (`drivers/misc/mediatek/pmic/rt5081/rt5081_pmu_rgbled.c:1229`, registered
  at `:1306-1313`); stock DTB `rgbled` node sets
  `rt,led_name = "mx-led\0rt5081_pmu_led2\0rt5081_pmu_led3\0rt5081_pmu_led4"`.
* `CONFIG_LEDS_TRIGGERS=y`, `CONFIG_LEDS_TRIGGER_TIMER=y`
  (`arch/arm64/configs/N1_defconfig:461-462`), so every node has a `trigger`
  attribute accepting `none`/`timer`; `delay_on`/`delay_off` exist only while
  the timer trigger is active (`drivers/leds/trigger/ledtrig-timer.c`).

Consequence for the fixtures: on the phone as it boots only `lcd-backlight`,
`sub-backlight`, `mx-led` and `rt5081_pmu_led2/3/4` exist; every stock write
to `red/green/blue/jogball/keyboard/button` fails ENOENT, and
`g_trackball_exists` is 0. `devices/meizu-pro7s/lights/fixtures/` models
exactly that world (`backlights.txt`), plus the EACCES world (`denied.txt`),
a everything-present world (`all.txt`) and a mixed one (`readonly.txt`).

## 12. The mx-led notification decode (pro7s)

`set_light_notifications` (0x1178) in the pro7s blob, verified against the
differential traces (every value below was produced by the stock blob under
the harness; the bit chain was additionally swept one bit at a time):

```
lock
on = off = (flashMode == TIMED && (color & 0x2800)) ? 5000 : 0
if (flashMode == TIMED) {
    ALOGD("flag_to_flashOnMs, flashOnMs=%d,state->color=%x", on, color)
    ALOGD("flag_to_flashOffMs, flashOffMs=%d,state->color=%x", off, color)
}
/* first set bit of color among bits 9..15 wins: */
bit9  0x0200 -> v = 0x1ff  (path A)     bit10 0x0400 -> v = 0x100  (path B)
bit11 0x0800 -> v = 0x2ff  (path A)     bit12 0x1000 -> v = 0x200  (path B)
bit13 0x2000 -> v = 0x4ff  (path A)     bit14 0x4000 -> v = 0x400  (path B)
bit15 0x8000 -> v = 0x8ff  (path A)
none set -> v = (color & 0x10000) ? 0x800 : (color & 0x00ffffff)   (path C)
ALOGD("color_to_brightness, color=%x,state->color=%x", v, color)
level = path A ? 0xff : (path B ? 0 : (v & 0xff))
ALOGD("blink_notification_led, level=%d, onMS=%d, offMS=%d", level, on, off)
write_string("/sys/class/leds/mx-led/trigger",
             (path A && on && off) ? "timer" : "none")
on failure: ALOGE("write_int failed to write %s none\n" / "...timer\n")
            (the path is the %s argument), still return 0
unlock; return 0 always
```

Details that are easy to get wrong, each pinned by a trace:

* `0x2800` is green-byte bits 3 and 5 (colour bits 11 and 13). The on/off
  mask is evaluated over the **whole colour**, independent of which bit wins
  the chain: `ff000a00` (bits 9+11) gives on=off=5000, v=0x1ff (bit 9 wins)
  and writes `timer`.
* `flashOnMS`/`flashOffMS` of the request are **never read**; 5000 is
  hardcoded. With `flashMode != TIMED`, on=off=0 and no `flag_to_flash*`
  lines are logged.
* path C level is `v & 0xff` directly (`ff000042` → level 66), not a
  normalised 0/255.
* the alpha byte is ignored entirely (`00000800` still writes `timer`).
* path B wins over the mask: `ff000c00` (bits 10+11) → v=0x100, level 0,
  trigger `none`, even though the mask bit 11 is set.
* bit 15 is path A but not in the mask: `ff008000` → v=0x8ff, level 255,
  on=off=0, trigger `none`.
* only the trigger is written — never `mx-led/brightness`, never
  `delay_on`/`delay_off`.
* the failure log says `write_int` even though `write_string` was used
  (stock quirk, kept).
* log line termination is observable in the trace and kept exactly: the
  `flag_to_flash*` and `color_to_brightness` lines have no trailing `\n`
  (they glue to the next log line), `blink_notification_led` **does** end
  with `\n`, and the `write <value> to <path>` line of `write_string` has
  none (it glues to the following `OPEN`).
* the handler does not store the request in `g_notification_state`: a
  directed probe (notifications `ff00ff00` timed 300/700, then battery with
  an RGB-zero colour) shows the battery path pushing a zero notification
  state (§10.2).

The replacement implements this as `set_light_notifications_mxled`
(`lights.c`), selected by `notifications_backend=mxled`; the CT07 RGB path
stays the default. `devices/meizu-pro7s/lights/fixtures/extra-states` carries
the colour cases that exercise every branch above.

## 13. Third blob: the M5c `lights` is a different implementation is a different implementation (mt6735-k4.9 port)

The Meizu M5c ships `lights.mt6737m.so` (18052 bytes, ELF32 ARM, same size as
the CT07 blob by coincidence).  It is **not** the same program: the
differential run (`tests/run.sh` with `MTKOSS_PLATFORM=mt6737m`) shows the
backlight writes match but the attention-light behaviour and the logging
differ.  Evidence, all from the M5c blob's own `.rodata`:

| M5c blob string | file offset | CT07 blob |
|---|---|---|
| `write %d to %s` (logged before every brightness write) | 0x2c98 | absent — the CT07 blob logs nothing per write |
| `/sys/class/leds/mx-led` (Meizu home-button LED) | 0x2def | absent |
| `color_to_brightness, color=%x,state->color=%x` | 0x2db8 | absent |
| `flag_to_flashOnMs, flashOnMs=%d,state->color=%x` / `...OffMs...` | 0x2d56 / 0x2d86 | absent |
| `blink_home, level=%d, onMS=%d, offMS=%d` | 0x2e06 | absent |
| `set_led_state colorRGB=%08X, onMS=%d, offMS=%d`, `Allen:1`, `Allen:2` | — | 0x33ec, 0x341c, 0x3425; absent from the M5c blob |

Observed in the differential traces (fixture `all`, which provides lcd,
keyboard, button, red/green/blue and jogball nodes):

- **Backlights** (lcd/keyboard/button): both sides write the same values to
  the same nodes; the only difference is the M5c blob's extra
  `write %d to %s` log line per write.
- **Attention/notification**: the M5c blob maps colors to the jogball
  brightness (`color_to_brightness`) and blinks through
  `/sys/class/leds/mx-led/blink`; it never writes the red/green/blue nodes in
  this fixture (54 jogball writes, 4 `mx-led/blink` opens).  The CT07-matched
  replacement writes the red/green/blue nodes and the jogball in the CT07
  pattern (81 jogball writes, 30 RGB writes).

**State: not yet ported.**  The replacement in `lights.c` implements the CT07
behaviour only.  Making it match the M5c blob means implementing the M5c
attention mapping (`color_to_brightness`, `flag_to_flashOnMs/OffMs`,
`blink_home`, the `mx-led` node) behind a device config key, per
`docs/PORTING.md` — that reverse-engineering has not been done; the M5c
attention path above is known from strings and traces, not from a full
disassembly.  Until then the M5c verdict for this component is **partly**:
backlights identical modulo one log line, attention differs.
