# Meizu Pro 7s lights

Configuration and test fixtures for the Pro 7s stock `lights.mt6757.so`
(32-bit, from the Flyme 6 / Android 7.0 stock dump; the LOS 20 device tree
ships an open AIDL lights service instead, so this config targets the stock
blob slot only).

## What the stock kernel registers

`/sys/class/leds` on the stock boot (evidence in parentheses):

| node | registered by | evidence |
|------|---------------|----------|
| `lcd-backlight` | `mt65xx_leds_probe` | stock DTB `led@6` `led_mode=<4>` (CUST_LCM); `mtk_leds_drv.c` probe skips only `MT65XX_LED_MODE_NONE` |
| `mx-led`, `rt5081_pmu_led2/3/4` | `rt5081_pmu_rgbled_probe` | stock DTB `rgbled` node `rt,led_name = "mx-led\0rt5081_pmu_led2\0..."`; driver reads the names at `rt5081_pmu_rgbled.c:1229` and registers them at `:1306` |
| `sub-backlight` | a Meizu driver not present in the released kernel source | string `sub-backlight` present in the stock boot kernel binary; stock DTB `led@7` `compatible = "mediatek,sub-backlight"` |
| `red`, `green`, `blue`, `jogball-backlight`, `keyboard-backlight`, `button-backlight` | **not registered** | stock DTB `led@0..5` all have `led_mode=<0>` = `MT65XX_LED_MODE_NONE`, skipped at `mtk_leds_drv.c:631` |

`CONFIG_LEDS_TRIGGERS=y` and `CONFIG_LEDS_TRIGGER_TIMER=y`
(`arch/arm64/configs/N1_defconfig:461-462`), so every registered node has a
`trigger` attribute and accepts `none`/`timer`.  The `delay_on`/`delay_off`
attributes exist only while the timer trigger is active (ledtrig-timer); the
stock module never writes them on `mx-led`.

The citations above are against the vendor kernel 4.4 drop for the Pro 7s and the
decompiled device tree of the stock boot image.

## lights.conf keys (all verified against the stock blob)

- `log_writes=true` — the stock module logs `write <value> to <path>` before
  every write; the MT6735/37 module does not.
- `blink_preamble=false` — the stock RGB blink path writes the timer trigger
  directly: no `brightness 0` preamble, no 300 ms red settle.
- `allen_logs=false` — no `Allen:1`/`Allen:2` lines.
- `notification_first=false` — with an empty battery colour the stock module
  pushes the battery state before the notification state (CT07 order is the
  reverse).
- `notifications_backend=mxled` + `notification_trigger_node` — the
  notification handler is a complete rewrite in the stock module: it decodes
  the colour itself (bits 9..15 chain, `0x2800` on/off mask, hardcoded 5000
  ms) and writes only the `mx-led` trigger.  SPEC.md section 12.
- `sub_backlight_node` — enables the extra id `backlight1` (rear display
  backlight, same RGB weighting as the main backlight, flashMode ignored,
  write error returned).

Node names not overridden keep the defaults, which are this kernel's names
too.

## Fixtures

- `backlights.txt` — the phone as it boots: exactly the nodes the stock
  kernel registers (table above), writable.  `red/green/blue/jogball/
  keyboard/button` are absent, so every stock write to them fails ENOENT —
  which is what happens on the real phone as well.
- `denied.txt` — the same nodes without the init chown (EACCES world).
- `all.txt` — hypothetical board with every node; exercises the RGB blink
  path under the Pro 7s configuration.
- `readonly.txt` — main backlight writable, rear backlight and mx-led
  trigger not.
- `extra-ids` — `backlight1`, which the stock module accepts and the
  MT6735/37 one rejects.
- `extra-states` — notification colour cases covering the whole bits 9..15
  decode chain (see the file header).
- `expect-writes` — `lcd sub`: the backlights fixture must see writes to
  `lcd-backlight` and `sub-backlight`.

## Permission assumption

`backlights.txt` marks every node writable, i.e. it assumes init chowns the
LED nodes to the HAL's uid the way Android's init.rc does for the common
ones.  Which nodes Flyme 6's init actually chowns was not verified (no stock
init.rc in the dump was checked for this); if a node stays root-owned on the
real phone, the corresponding writes fail EACCES exactly as in `denied.txt`,
and the stock module behaves the same way — the differential test pins both
worlds.
