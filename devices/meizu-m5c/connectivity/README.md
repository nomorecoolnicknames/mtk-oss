# Meizu M5c connectivity

The connectivity component extracts two tables from the phone's own stock files at build and
test time (`tools/connectivity-extract.py`): the chip-id table of `wmt_loader` and the Bluetooth
placeholder addresses of `libbluetooth_mtk.so`. Both are found by their content, so the M5c needs
no values of its own.

- The M5c `wmt_loader` is ELF64 AArch64 and keeps the same 19-entry table as the CT07 one, at
  another place in the file (0x1a00 against 0x3600).
- Five of the ten Bluetooth default records sit at other offsets than on the CT07; the ten
  placeholder addresses are the same. The daemon only asks whether an address is one of them,
  so their order does not matter.

`--loader-table-offset` and `--bt-record-offsets` (`MTKOSS_connectivity_WMT_LOADER_TABLE_OFFSET`,
`MTKOSS_connectivity_BT_RECORD_OFFSETS` in `BoardConfig.mk`) remain as overrides for a file where
the search finds nothing or more than one table.

The M5c `bin/wmt_loader` and `bin/muxreport` are ELF64, so the differential runs that execute
those daemons need a 64-bit runner (`tools/emu/run32` is 32-bit only); the Bluetooth side
(`libbluetooth_mtk.so`, ELF32) runs under the existing harness.
