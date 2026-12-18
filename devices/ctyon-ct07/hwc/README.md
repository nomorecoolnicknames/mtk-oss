# HWC values for the Ctyon CT07

`hwc.conf` holds only the values of this phone that differ from the MT6735
family platform defaults in `platform/mt6735-k3.18/hwc_defaults.h`.  The only
override is `chip_hw_code = 6737`: the platform default is the base MT6735
code, and the Ctyon CT07 is an MT6737T.  The composer itself takes panel
geometry and refresh rate from the kernel and does not read that key; the
test tap models `/proc/chip/hw_code` with it.

The private gralloc handle layout, the panel test-world values and the tuning
values are all platform defaults now.  Every key, its type, default and how to
find it on a phone is in `components/hwc/CONFIG.md`.  The stock binary's DISP
ioctl words are not stored here or anywhere in the repository: the device
names its stock module in `BoardConfig.mk` as `MTKOSS_hwc_STOCK`, and
`tools/hwc-extract-ioctls.py` extracts the table at build (and test) time from
that file.

To support another phone, copy its differences into its own
`devices/<vendor>-<device>/hwc/hwc.conf` (or the device tree's
`$(MTKOSS_CONFIG)/hwc/hwc.conf`), set `MTKOSS_hwc_STOCK` to its stock
`hwcomposer.<platform>.so`, and run `components/hwc/tests/run.sh`, which
compiles the configuration directory in and checks the differential output
and kernel audit for that phone.
