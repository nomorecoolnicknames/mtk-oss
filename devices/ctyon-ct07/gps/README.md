# Ctyon CT07 GPS values

This phone is an MT6737T with a MediaTek 3.18 kernel, a 32-bit userspace and
an MT6625L combo chip.  The GPS HAL is a proxy over the closed `mnld` and
`libmnl.so`, so its per-phone values are the mnld socket paths, the files it
reads or writes and the timing of the combo-chip property poll.

* `gps.conf` - run-time keys from `components/gps/CONFIG.md`; every value on
  this phone equals the MT6735 platform default, so the file only documents
  that.  A phone with other paths or timing lists those keys.
* the tests read this phone's kernel tree from `$MTKOSS_KERNEL_SRC`
  (github.com/nomorecoolnicknames/android_kernel_ctyon_ct07, branch ct07-go-arm64) to check the emulated `/dev/gps` answers against
  `drivers/misc/mediatek/connectivity/gps/gps.c`.

The known chip-id table is not stored here: it exists only inside the phone's
`system/lib/hw/gps.<platform>.so`, so `tools/gps-extract.py` reads it from
`$MTKOSS_SYSROOT` (or from `MTKOSS_gps_STOCK_MODULE` in `BoardConfig.mk`) at
build/test time.

## Another phone

1. Point `MTKOSS_SYSROOT` at its system tree (or name its stock HAL in
   `BoardConfig.mk` as `MTKOSS_gps_STOCK_MODULE`) and run
   `tools/gps-extract.py`; check the generated header lists its chip ids.
2. Copy this directory, edit `gps.conf` for different socket/file paths or
   property-poll timing, and point `MTKOSS_KERNEL_SRC` at its kernel tree.
3. `mnld`, `libmnl.so`, `mtk_agpsd`, `slpd` and `wifi2agps` are not replaced;
   `mnld` must be running and listening on the configured control socket.
4. Run `components/gps/tests/run.sh`.
