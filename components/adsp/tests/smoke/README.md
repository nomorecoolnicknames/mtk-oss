# Smoke probes (informational, not part of the proof)

`../run.sh` is the component's proof and it is static: it executes no blob.
The probes here exist because two claims in SPEC.md section 3.8 were cheap
to confirm by execution, and an executed claim beats a disassembly-read one:

- `sizes.c` calls the four `*_GetBufferSize` entry points of the stock
  `libcvsd_mtk.so` / `libmsbc_mtk.so` and prints the state-buffer sizes
  (measured on the reference tree: 12, 12, 1504, 1984 bytes).
- `cvsd_enc.c` runs a full `CVSD_ENC_Init` + `CVSD_ENC_Process` on 160
  synthetic samples and prints the state words, the return value, the
  consumed-input and produced-output counts (measured: init leaves
  `{0, 0, 10}`, 160 samples in, 20 bytes out, return 160).
- `drvb_stub.c` is an LD_PRELOAD interposer that answers `drvb_f0` with 0.
  The stock encoder calls `drvb_f0` (the MTK DRVB platform check) at the top
  of every `Process`; its non-zero-return path is an anti-tamper branch that
  corrupts the codec state, so the probe cannot measure the codec without
  the interposer.  Why stubbing this particular call is legitimate is
  written out in `../../AUDIT.md`.

What these probes are **not**: a differential test (there is no open
replacement to compare against — the verdict for these libraries is
deletion), and evidence about the phone (they run under qemu against the
stock system tree; no device node exists here).  Their output is not
committed anywhere; run them yourself:

```sh
MTKOSS_ARMCC=/path/to/armcc MTKOSS_RUN32=/path/to/run32 ./run.sh
```
