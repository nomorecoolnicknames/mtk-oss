# connectivity configuration

## Run-time configuration

The component reads `/vendor/etc/mtkoss/connectivity.conf` with
`mtkoss_config_load("connectivity")` (see `common/config/mtkoss_config.h`).  A
missing file or key gives the platform default in
`platform/<family>-k<kernel>/connectivity*.h` (mt6735-k3.18, mt6735-k4.9); a device only lists the keys that
differ.  Keys are `key = value`, one per line, `#` starts a comment.

| key | type | default | meaning | how to find the value on a phone |
|---|---|---|---|---|
| `patch_folder` | string | `/etc/firmware` | Firmware folder the launcher scans for `srh_patch` when it was started without `-p`.  A `-p` argument overrides it. | Read the `6620_launcher` service line in the phone's `init.*.rc` (the `-p` argument is what the reference phone uses), or `strings system/bin/6620_launcher` for the compiled default. |

The Ctyon CT07 uses only the platform default (`connectivity.conf` has no
active overrides).  Android's `/etc` is a symlink to `/system/etc`, so its
init-provided `/system/etc/firmware/` is the same tree as the default.

## Build-time stock-binary inputs

Some tables exist only inside the stock binaries and are never stored in this
repository.  The device names the files in its `BoardConfig.mk` with the
following variables; `tools/connectivity-extract.py` reads them at build time
and writes `connectivity_loader_tables.h` and `connectivity_bt_tables.h` into
the component's generated include directory.

| BoardConfig.mk variable | file | what is extracted |
|---|---|---|
| `MTKOSS_connectivity_WMT_LOADER` | the phone's stock `system/bin/wmt_loader` | the 19 accepted combo-chip ids (`is_chipId_vaild` table) |
| `MTKOSS_connectivity_BT_LIB` | the phone's stock `system/lib/libbluetooth_mtk.so` | the ten default-table placeholder BD addresses (their first six bytes) |

Example for a device tree that keeps the phone's stock files under
`$(LOCAL_PATH)/proprietary/system/`:

```make
# BoardConfig.mk
MTKOSS_connectivity_WMT_LOADER := $(LOCAL_PATH)/proprietary/system/bin/wmt_loader
MTKOSS_connectivity_BT_LIB := $(LOCAL_PATH)/proprietary/system/lib/libbluetooth_mtk.so
```

The component's tests use `$MTKOSS_SYSROOT/system/bin/wmt_loader` and
`$MTKOSS_SYSROOT/system/lib/libbluetooth_mtk.so` unless the same variables are
set in the environment.
