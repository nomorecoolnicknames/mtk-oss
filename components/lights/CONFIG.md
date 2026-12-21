# lights run-time configuration

`lights.c` serves more than one stock module. The differences between the
MT6735/MT6737 module (CT07) and the MT6757 module (Meizu Pro 7s) are selected
by a `lights.conf` file read once at the first `open()`; every key defaults
to the MT6735/MT6737 behaviour, so a build without a conf file is exactly the
CT07 module. SPEC.md §10-§12 has the evidence for each Pro 7s value.

The file is read from `MTKOSS_CONFIG_DIR/lights.conf` (compiled in; defaults
to `/vendor/etc/mtkoss` per `common/config/mtkoss_config.h`, which is where a
device's mtk-oss.mk installs its conf files; the test build points it at the
test output directory). Format: `key=value`, one per line, `#` comments.

## Node paths

| key | default (MT6735/37 and MT6757) |
|---|---|
| `lcd_node` | `/sys/class/leds/lcd-backlight/brightness` |
| `keyboard_node` | `/sys/class/leds/keyboard-backlight/brightness` |
| `button_node` | `/sys/class/leds/button-backlight/brightness` |
| `jogball_node` | `/sys/class/leds/jogball-backlight/brightness` |
| `red_node`, `red_trigger_node`, `red_delay_on_node`, `red_delay_off_node` | `/sys/class/leds/red/...` |
| `green_*`, `blue_*` | same under `green/`, `blue/` |
| `notification_trigger_node` | empty (feature off) |
| `sub_backlight_node` | empty (feature off) |

## Behaviour switches

| key | default | meaning |
|---|---|---|
| `log_writes` | false | log `write <value> to <path>` before every write (Pro 7s does, CT07 does not) |
| `blink_preamble` | true | RGB blink path writes `brightness 0` (and sleeps 300 ms on red) before the timer trigger; the Pro 7s module dropped both |
| `allen_logs` | true | `Allen:1`/`Allen:2` log lines in `update_battery_led` (absent on the Pro 7s) |
| `notification_first` | true | with an empty battery colour, push the notification state before the battery state (CT07 order); false reverses them (Pro 7s order) |
| `notifications_backend` | `mtk` | `mtk` = red/green/blue LED dance (CT07); `mxled` = single trigger node decode (Pro 7s, SPEC.md §12); requires `notification_trigger_node` |
| `sub_backlight_node` | empty | when set, the extra id `backlight1` is accepted and writes the RGB-weighted brightness there (Pro 7s rear display); when empty the id is rejected with `-EINVAL` |

## Tests

`tests/run.sh` builds the replacement with `MTKOSS_CONFIG_DIR` pointing at a
directory it fills from `devices/$MTKOSS_DEVICE/lights/*.conf`, so the same
test runs the CT07 configuration (no conf files) and the Pro 7s
configuration. Fixtures, extra ids and extra states come from
`devices/$MTKOSS_DEVICE/lights/fixtures/` when that directory exists.
