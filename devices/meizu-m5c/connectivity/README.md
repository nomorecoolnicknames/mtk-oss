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

## Bitness

The M5c `bin/wmt_loader` and `bin/6620_launcher` are ELF64 AArch64, so the differential runs
execute them under `tools/emu/run64` with a 64-bit build of the replacement and of the
`fakewcn` shim (`tests/build.sh` picks the bitness from the stock file's ELF class; the AArch64
crt objects come from `tools/emu/crt64.sh` via `MTKOSS_CRT_DIR64`). The Bluetooth side
(`libbluetooth_mtk.so`, `libbt-vendor.so`, both ELF32) runs under the existing 32-bit harness.

Two consequences of the 64-bit process show up in the tests:

- `_IOW`/`_IOR` request numbers encode the argument size, so the requests whose argument is a
  pointer (`SET_PATCH_NAME`, `SET_PATCH_INFO`) have different numbers in a 64-bit process. The
  scenario files therefore name requests by their platform-header macro (`@WMT_IOCTL_...@`,
  `@COMBO_IOCTL_...@`), which the shim resolves per bitness, instead of hardcoding numbers.
- The stock 64-bit binaries leave some ioctl argument registers unset (garbage in the trace,
  ignored by the kernel) and the stock launcher opens an uninitialized folder pointer when
  started without `-p`. `normalize.sed` in this directory lists the masks for exactly those
  lines, with the evidence; the component SPEC.md §36 records the deliberate differences.
