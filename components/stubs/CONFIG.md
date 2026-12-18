# stubs configuration

The stub libraries read per-phone values at run time from
`/vendor/etc/mtkoss/stubs.conf` (installed by `mtk-oss.mk` from the device's
`MTKOSS_CONFIG` tree with `mtkoss_config_load("stubs")`). A missing file or
key gives the platform default in `platform/mt6735-k3.18/stubs_kernel.h`. The
reference Ctyon CT07 values equal those defaults, so its
`devices/ctyon-ct07/stubs/stubs.conf` only documents that.

## Runtime keys

Only `libaed` reads configuration; `libmrdump` and `libperfservicenative`
return fixed no-op answers.

| key | type | default | meaning | how to find it on a phone |
|---|---|---|---|---|
| `aee_mode` | int | `4` (`STUBS_DEFAULT_AEE_MODE`) | Value returned by `aee_get_mode()`. The stock library reads `persist.mtk.aee.mode` (default `"0"`) and maps it through its build mode; 4 is the measured result for the default (SPEC.md section 2). | `getprop persist.mtk.aee.mode`; if it is set, measure the stock library's `aee_get_mode()` on that phone (its mapping of other property values is unknown) and set the same result here. |
| `aee_customer_built` | int | `1` (`STUBS_DEFAULT_AEE_CUSTOMER_BUILT`) | Value returned by `aee_load_is_customer_built()`; the stock value only gates extra detail in the crash report. | Measure the stock library on the phone or inspect its build mark; 1 is what the reference stock library returns. |

## Build-time generated data

The symbols the image imports from `libaed.so`, `libmrdump.so` and
`libperfservicenative.so` exist only in the phone's own binaries and are
computed at test time by `tools/stubs-extract.py` from `$MTKOSS_SYSROOT`. The
generated header `stubs_symbols.h` stays in the test output directory and is
never committed. Another phone needs no `BoardConfig.mk` variable for this:
point `MTKOSS_SYSROOT` at its system tree (or pass `--sysroot` to the script).

The library sources export a fixed set of stock symbols; `tools/stubs-extract.py`
tells the test whether that set still covers what the image imports. If a
phone's image imports a new symbol from one of the three libraries, add it to
the corresponding source before enabling the stub there.
