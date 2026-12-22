# Configuration keys: what a phone has to write

mtk-oss is organised by SoC and kernel line (`platform/`), not by phone. A phone on a supported
platform should need no configuration of its own. This table lists every key a test phone sets
today and where the value should come from instead.

Classes:

- **K**: the running kernel tells it (sysfs, `/proc`, an ioctl that queries).
- **S**: it is inside the phone's own stock files and is found there (by ELF symbol, or through a
  platform list of known builds of the library keyed by the file's SHA-256).
- **P**: the same on every phone of the platform: a default in `platform/`.
- **T**: it describes the phone for the emulated kernel of the tests only; the component itself
  does not read it on a phone.
- **M**: it has to be written by hand (with the reason).

## Ctyon CT07 (`devices/ctyon-ct07`)

| Component | Key | Class | State |
|---|---|---|---|
| venc | `rcpu.file`, `rcpu.offset`, `rcpu.size`, `rcpu.sha256` | S | done: the image is the exported symbol `ucH264RCPUCode_K2` of the phone's `libvcodecdrv.so` (`platform/*/venc_defaults.h`); the keys remain as overrides |
| venc | `chip.name` | P | done: 14 (`VAL_CHIP_NAME_DENALI_1`) for the MT6735 family |
| venc | `chip.hw_code`, `chip.expect` | - | removed: never read |
| gnss | `chip.download_*`, `chip.config_table_*`, `chip.sv_order_*`, `chip.tables_file` | S | done: `libmnl.so` has no symbols for these regions, so `platform/*/gnss_releases.h` lists the libmnl builds by file SHA-256 (a list of MediaTek releases, not of phones); an unknown build is logged with its hash |
| gnss | `chip.dev`, `chip.pwrctl`, `chip.state`, `chip.nvram`, `chip.calib`, `nmea.dev`, `data.dir`, `hal.socket_dir`, `agps.socket_dir`, `chip.tick_ms`, `chip.rx_buffer` | P | done: the daemon's defaults were already these values |
| gnss | `chip.id` | K | done: the id the WMT loader publishes from the kernel; it selects the engine image and the frames |
| gnss | `log.verbose`, `log.file`, `log.file_max` | M | the phone's choice of logging, not hardware |
| fm | nine customer keys | S | done: read from the stock `CUST_get_cfg` by `tools/fm-extract.py` |
| fm | `chipid_property` | P | done: `platform/*/fm_defaults.h` |
| graphics | `memtrack_ion_clients_dir` | M | the stock memtrack HAL of this phone uses the `/d` alias of debugfs; the differential test compares paths |
| hwc | `chip_hw_code` | T | read into the configuration but not used by the composer; the tests' tap reads it. On a phone it would be K (`/proc/chip/hw_code`) |
| fgauge | `kmsg_writable` | T | builds the emulated `/dev/kmsg`; `fuelgauged` ignores it |
| nvram | `sensor_nodes` | T | which sensor nodes the emulated kernel creates; this kernel builds only `/dev/gsensor` |
| ccci | `nvram_sbp_path` | P (open) | the stock path `/data/nvram/APCFG/APRDCL/MD_SBP`; the platform default is still empty (documented difference in `components/ccci/CONFIG.md`); making it the default changes the no-config behaviour and needs its own test pass |
| camera | `main_sensor_id`, `main_sensor_drvname`, `sub_sensor_id`, `sub_sensor_drvname`, `sensor_mclk_hz`, `sensor_pclk`, `sensor_line_length`, `sensor_frame_length` | T | they set up the emulated imgsensor kernel of the tests; the HAL asks the real kernel for them (`SENSOR_FEATURE_CHECK_SENSOR_ID`, `GET_PERIOD`, `GET_PIXEL_CLOCK`, `X_GETINFO2`) |
| camera | `main_sensor_index`, `sub_sensor_index` | K | done: optional. Without them the HAL tries the kernel's sensor table entries in turn (`SET_DRIVER`, power on, `CHECK_SENSOR_ID`), keeps the first that answers with its chip id, and leaves the second slot empty. The CT07 file still sets them because the tests' emulated kernel is described from it |
| camera | `sensor_preview_width`, `sensor_preview_height` | P | the HAL default (640x480) is this phone's value; planned: take it from `X_GETRESOLUTION2` |

What a new phone on the MT6735 family needs today: the component list in its device tree and the
stock files in `MTKOSS_SYSROOT`. On the CT07 every key a component reads on the phone is now a
platform default, a value found in the phone's own files, or the phone's choice of logging; the
rest only describes the phone to the emulated kernel of the tests.
