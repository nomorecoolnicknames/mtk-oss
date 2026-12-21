# jpeg — open JPEG encoder/decoder for the MT6735/MT6737 family

Replaces the closed JPEG stack (`libJpgEncPipe.so`, `libJpgDecPipe.so`, `libSwJpgCodec.so`,
`libmtkjpeg.so`) with an open library over the kernel's `/proc/mtk_jpeg` node, plus a software
codec through the platform `libjpeg`.

- `SPEC.md` — the kernel ABI, the driver's state model, and the stock library's C interface
  reversed from the phone's own binary, with evidence for every claim.
- `src/` — `libmtkoss_jpeg.so`: the hardware encoder commands, a stock-compatible C++ wrapper
  exporting the same mangled symbols as `libJpgEncPipe.so`, a convenience API for the open camera
  HAL, and the software codec.
- `tests/run.sh` — the differential test: the same scenario driver runs against the phone's
  `libJpgEncPipe.so` and against the replacement under an emulated `/proc/mtk_jpeg`, and the ioctl
  traces (numbers and argument bytes) and outputs must be identical. Plus ABI checks and software
  codec unit tests.
- `AUDIT.md` — every answer the emulated kernel gives, checked against the kernel source.
- `NOTES.md` — the state of each blob, what was compared and what was only read, risks, rollback.

Build in a device tree with `MTKOSS_COMPONENTS := ... jpeg ...`; run the tests with
`components/jpeg/tests/run.sh <outdir>` after sourcing `tools/emu/env.sh`.
