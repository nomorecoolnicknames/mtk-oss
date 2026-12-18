# Audio values for the Ctyon CT07

This phone is an MT6737T with a MediaTek 3.18 kernel and a 32-bit userspace.
It uses the platform defaults for every audio run-time key, so
`audio.conf` holds no overrides; the keys, defaults and how another phone
finds its own values are in `components/audio/CONFIG.md`.

That defaults match this phone is recorded in the fixture files under
`fixtures/`:

- `fixtures/audio_test.h`: the properties the differential test's emulated
  property service returns.
- `fixtures/test_world.conf`: the values the test's fake `/proc` and `/sys`
  files contain, and the device nodes this kernel does not create.
- `fixtures/kernel_defconfig`: the kernel configuration the test table
  generator reads, relative to `$MTKOSS_KERNEL_SRC` (github.com/nomorecoolnicknames/android_kernel_ctyon_ct07, branch ct07-go-arm64).
- `fixtures/fstab.mt6735`: the phone's fstab as copied into `/data/nvram/` by
  `tests/setup_nvram.sh`.
- `fixtures/audio_hw_device.patch`: the device tree's `hardware/libhardware`
  patch that moves `get_microphones` to the end of `audio_hw_device`.  The
  tests build against the same patched header as the phone.

The NVRAM speech record list, the volume ranges and the mixer control table
are not committed: `tools/audio-extract.py` generates the volume ranges and
speech record ids/sizes from the phone's own
`system/lib/libcustom_nvram.so` (named in `BoardConfig.mk` as
`MTKOSS_audio_NVRAM_LIB`), and `components/audio/tests/gen_mixer_table.py`
generates the mixer table from the phone's kernel source and defconfig.
`audio_device.xml` itself is read from the phone at run time.

## How another phone finds its own values

- **XML path and sequences**: check its `/system/etc/audio_device.xml` for
  the `<path name="...">` entries, and the stock HAL's `Open*Path()` strings
  for the names it applies to each device.  The microphone mode names are in
  `audio_device.xml` (`Mic?TypeACCMode`).  Put any difference from the
  platform default in that phone's `audio.conf` under the keys documented in
  `components/audio/CONFIG.md`.
- **Properties**: its `system.prop`, `init.*.rc` and the stock HAL's string
  table (`strings system/lib/hw/audio.primary.<platform>.so`); the speech
  enhancement mask default is printed by the stock HAL's own log and can be
  overridden by `speech_enh_mask`.
- **Kernel configuration and PCM layout**: read the kernel defconfig path from
  the kernel source root, and check `sound/soc/mediatek/mt_soc_audio_v3` for
  the link table and control registrations.  The kernel ABI headers in
  `platform/mt6735-k3.18/audio*.h` already list the line numbers.
- **Node existence**: check the kernel config, DTS and `ueventd.*.rc` for
  `/dev/ccci_aud`, `/dev/fm` and `/sys/kernel/ccci/version`; a node absent
  from the kernel belongs in `fixtures/test_world.conf`'s `absent_nodes` for
  the test world.
- **Test world**: read `/sys/kernel/ccci/version`,
  `/sys/class/switch/h2w/state`, `/proc/fm`, `/proc/chip/sw_ver` and
  `/sys/class/BOOT/BOOT/boot/boot_mode` on the phone.
- **Header patch**: if its stock HAL was built for a pre-Android-9
  `audio_hw_device` and the device tree carries the corresponding
  `libhardware` patch, replace `fixtures/audio_hw_device.patch` with that
  patch.
