# Ctyon CT07 GNSS values

The daemon reads `gnss.conf` from `/vendor/etc/mtkoss/` (keys in
`components/gnss/SPEC.md` section 9).  The file here lists the CT07 defaults:
the STP GPS device, the two sysfs attributes of the legacy `gps.c` driver, the
NVRAM record and calibration block, the NMEA device, the socket directory, and
where the engine image and tables sit in the phone's `libmnl.so`.

The stock daemon is `xbin/mnld`; the process the recorder saw calls itself
`mnld.real`, so check which path the phone's init service execs before deciding
whether the module name has to be `mnld` or `mnld.real`
(`components/gnss/NOTES.md`, "Risks on the first boot").

`chip.download_file` points at the phone's own `/system/lib/libmnl.so`: the
engine image is read from it at run time and checked by hash, and the same
file gives the clock tables and the GPS search order the frames are built from
(`chip.config_table_*`, `chip.sv_order_*`).  Nothing of the library is copied
into this repository.  With a different library version the hashes fail, the
download is skipped and the daemon logs it.  `chip.id` is the phone's
`persist.mtk.wcn.combo.chipid` (`0x0321`), the chip the frames are derived for.
