# AUDIT — does the emulated kernel answer like the real one?

The differential test only proves the replacement matches the stock blob
**inside the world the fixture describes**. This file checks that world
against the kernel source, so a shared wrong assumption cannot pass.

CT07 fixture answers are audited in SPEC.md §5 ("Which of these files exist
on CT07", "Who may write them") against `leds_drv.c`, the CT07 DTS and
`init.rc`; that audit is unchanged by the Pro 7s port (the CT07 traces are
byte-identical before and after it). This file audits the Pro 7s fixtures in
`devices/meizu-pro7s/lights/fixtures/`.

Kernel citations are against the pristine drop `pro7s-kernel-4.4-base` and
the decompiled stock boot DTB `stock-boot-dtb.dts` (both read-only material);
the `los20/kernel/meizu/pro7s` tree is a shared working tree other streams
modify and is not evidence.

## backlights.txt — the phone as it boots

| fixture answer | kernel evidence | verdict |
|---|---|---|
| `lcd-backlight/brightness` exists, writable | stock DTB `led@6` `compatible = "mediatek,lcd-backlight"`, `led_mode = <0x04>`; `mtk_leds_drv.c:631-633` skips only `MT65XX_LED_MODE_NONE` (0), so mode 4 registers; `led_classdev_register` at `mtk_leds_drv.c:655` | ok |
| `sub-backlight/brightness` exists, writable | stock DTB `led@7` `compatible = "mediatek,sub-backlight"`; the string `sub-backlight` is present in the stock boot kernel binary (`stock-boot-Image`), so the stock kernel registers the node. **The registering driver is not in the released kernel source** — binary evidence only, marked as such | ok, source gap noted |
| `mx-led/trigger`, `mx-led/brightness` exist | stock DTB `rgbled` node `rt,led_name = "mx-led\0rt5081_pmu_led2\0..."`; `rt5081_pmu_rgbled.c:1229` reads the names, `:1306-1313` registers the classdevs | ok |
| `rt5081_pmu_led2/3/4/brightness` exist | same driver, same property (names 2..4) | ok |
| `red/green/blue/jogball-backlight/keyboard-backlight/button-backlight` do **not** exist (ENOENT) | stock DTB `led@0..5` all `led_mode = <0x00>` = `MT65XX_LED_MODE_NONE`; skipped at `mtk_leds_drv.c:631-633` | ok |
| every node has a `trigger` attribute accepting `none`/`timer` | `N1_defconfig:461-462` `CONFIG_LEDS_TRIGGERS=y`, `CONFIG_LEDS_TRIGGER_TIMER=y`; led-class.c creates `trigger` for every classdev | ok (fixture lists `trigger` only for `mx-led`, the only node the HAL writes it on; the others are never touched by either module, so their absence from the fixture cannot change a trace) |
| `delay_on`/`delay_off` exist only while the timer trigger is active | `drivers/leds/trigger/ledtrig-timer.c` (`timer_trig_activate` creates them, `timer_trig_deactivate` removes them) | ok — the fixture cannot model the dynamic appearance; neither module reads them on `mx-led`, and on `red/green/blue` (absent nodes) both modules see ENOENT either way |
| nodes writable by the HAL | attributes are 0644 root:root (led-class.c `DEVICE_ATTR_RW`); writability therefore depends on an init chown. **Which nodes Flyme 6's init chowns was not verified** — the fixture assumes the Android-typical chown to the HAL uid; `denied.txt` pins the opposite world and both modules behave identically in it | assumption, flagged |

## denied.txt — the no-chown world

Same nodes, all `ro`: every open for writing gets EACCES, exactly what the
0644 root:root attributes give a non-root writer with no chown
(led-class.c, `include/linux/sysfs.h:96`). Hypothetical on purpose; see the
writable-row caveat above.

## all.txt — the everything world

Deliberately **not** a real kernel world: it adds the `red/green/blue/
jogball/keyboard/button` nodes that the Pro 7s DTS disables (`led_mode 0`).
Its purpose is to exercise the replacement's RGB blink path under the Pro 7s
configuration (no blink preamble) and compare it with the stock module in
the same world. Both modules see the same fixture, so the comparison is
valid; the world itself is labelled hypothetical in the file header.

## readonly.txt — mixed world

`lcd-backlight` writable, `sub-backlight` and `mx-led/trigger` read-only.
Hypothetical mix, used to pin the per-node error paths (backlight succeeds,
backlight1 returns -EACCES, notifications logs the failure and returns 0).

## What the emulation does not model

* Real sysfs semantics of `trigger` writes (keyword validation, active
  trigger switching): the sim appends bytes to a virtual file. Neither
  module reads the file back, so no trace depends on it.
* The dynamic `delay_on`/`delay_off` appearance (see above).
* SELinux: the sim has no MAC. On the phone, `sysfs_leds` labeling and
  `hal_light` allowances decide writability (CT07 audit in SPEC.md §5; the
  Pro 7s LOS 20 sepolicy was not audited for the stock blob slot — the stock
  blob does not ship in LOS 20 at all).
* fd numbers: the sim hands out synthetic fds from a fixed base, so logged
  fd numbers are identical across runs by construction, not by measurement.
