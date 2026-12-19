# Ctyon CT07 GNSS values

The daemon reads `gnss.conf` from `/vendor/etc/mtkoss/` (keys in
`components/gnss/SPEC.md` section 9).  The file here lists the CT07 defaults:
the STP GPS device, the two sysfs attributes of the legacy `gps.c` driver, the
NVRAM record and calibration block, the NMEA device, the socket directory and
the download fragment size.  Nothing is phone-specific except the paths.

The stock daemon is `xbin/mnld`; the process the recorder saw calls itself
`mnld.real`, so check which path the phone's init service execs before deciding
whether the module name has to be `mnld` or `mnld.real`
(`components/gnss/NOTES.md`, "Risks on the first boot").

`chip.download_file` is left out because the stock daemon's 61440-byte engine
image has no known source (`components/gnss/NOTES-recording.md` §10).  Without
it the daemon logs that the download is skipped and continues; with it, the
file is sent in 1402-byte fragments.
