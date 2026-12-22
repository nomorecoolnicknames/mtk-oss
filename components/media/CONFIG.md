# media configuration

The media libraries are built once for the MT6735/MT6737 platform family.
Values that can differ between phones are read at run time from
`/vendor/etc/mtkoss/media.conf` with `mtkoss_config_load("media")` (libbwc).
A missing file or key gives the platform default in
`media_defaults.h` of the platform directory. The file syntax is `key = value`;
`#` starts a comment; keys are case-sensitive and later lines win.

Only a key whose phone value differs from the platform default needs to be
written. `devices/ctyon-ct07/media/media.conf` therefore has no overrides.
`mtk-oss.mk` copies `$(MTKOSS_CONFIG)/media/*.conf` to
`/vendor/etc/mtkoss/`; absent `MTKOSS_CONFIG` it uses
`devices/$(MTKOSS_DEVICE)/media/`.

## Runtime keys

| key | type | default | meaning | how to find the value on a phone |
|---|---|---|---|---|
| `monitor_smi_bw_state` | integer (decimal or `0x` hex) | `0x7e9000` | Value returned by `BWC_MONITOR::get_smi_bw_state()`. The stock library returns the constant 1920 × 1080 × 4. | Disassemble the stock `libbwc.so` symbol `_ZN11BWC_MONITOR16get_smi_bw_stateEv`, or call it from a small test program and print the result. The stock constant is also documented in `components/media/SPEC.md` part 2. |
| `monitor_hwc_max_pixel` | integer (decimal or `0x` hex) | `0xdd7c00` | Fallback returned by `BWC_MONITOR::query_hwc_max_pixel()` when `get_smi_bw_state()` returns 0 (1920 × 1080 × 7 in the stock library). When the state is non-zero it wins and this key is not used. | Disassemble `_ZN11BWC_MONITOR19query_hwc_max_pixelEv` in the stock `libbwc.so` or observe its return value when the state is zero; the constant is in `components/media/SPEC.md` part 2. |

The device-node paths (`/proc/m4u`, `/dev/MTK_SMI`), the SMI/EMI sysfs paths,
the ioctl numbers, the structure layouts, the framework property name
`mtk.m4u.mau.enable` and the M4U port ids are the same across the MT6735
family on one kernel line and live in `media_m4u.h` and `media_bwc.h` of the platform directory,
each with the kernel file and line it comes from.

## Build-time stock tables

The sixteen profile entries of `libbwc.so` (name, platform SMI/EMI scenario
and default SMI/EMI scenario for each profile id) exist only inside the
phone's stock `system/lib/libbwc.so`. They are never committed.
`tools/media-extract.py` reads the static initializer of the stock library
and emits `media_stock_generated.h` under the build/test output directory. In
`BoardConfig.mk` the device names the stock library:

```make
MTKOSS_media_STOCK_BWC_LIB := $(LOCAL_PATH)/proprietary/system/lib/libbwc.so
```

If the variable is unset, `components/media/Android.mk` falls back to
`$(MTKOSS_SYSROOT)/system/lib/libbwc.so`; the tests always read the stock
library from `$MTKOSS_SYSROOT`. The extractor needs python3 with `pyelftools`
and `capstone`. `libm4u.so` has no stock-only table: its port ids come from the
kernel header `m4u_port.h`.
