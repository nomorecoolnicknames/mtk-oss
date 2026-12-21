# venc: open H.264 encoder driver for the MT6737T, loading the stock RCPU image at run time

This component replaces the CT07's closed H.264 hardware **encoder**
path with an open driver plus a Codec2 component. The central finding
(SPEC.md 4b) is that the MT6737 H.264 hardware encoder executes closed
firmware — a per-chip 16448-byte image (`ucH264RCPUCode_K2`) embedded in
the phone's stock `libvcodecdrv.so`, copied into an ION work buffer at
`setParam` time and fetched by the engine through the M4U port the kernel
names `VENC_RCPU`. Following the `components/gnss` pattern, the open
driver **reads that image at run time from the phone's own copy** of the
stock file, at the offset and SHA-256 pinned in
`devices/ctyon-ct07/venc/venc.conf`, and refuses to start if the hash
differs. The bytes are never committed to this repository.

What is here:

* `src/` — the open driver: power/lock/ISR ioctls, ION work buffers, the
  nine M4U ports, the RCPU image load, the init and per-frame register
  program (SPEC.md 4a), the driver-side rate-control loop around register
  0x98 (SPEC.md 4c/8.2), SPS/PPS and slice output as the stock driver
  produces them (SPEC.md 9). Cache maintenance is by handle
  (`ION_CACHE_FLUSH_BY_RANGE` / `ION_CACHE_INVALID_BY_RANGE`).
* `src/c2/` — the Codec2 component `c2.mtkoss.avc.encoder` (Android 11
  `SimpleC2Component` style), carried by the same
  `android.hardware.media.c2@1.1-service.mtkoss` service as
  `c2.mtkoss.avc.decoder` when both components are built (see NOTES.md,
  "Shared service"). Input YUV420 flexible / NV12.
* `configs/` — the `media_codecs` fragment, manifest, init rc and seccomp
  policy for the shared service.
* `tools/ct07_venctest.cpp` — manual-install phone tool: encodes N
  synthetic frames to an `.h264` file so the owner can verify real
  bitstream production on the device (the emulator cannot run the RCPU;
  see NOTES.md).
* `SPEC.md` — the stock path with evidence: blobs and their nature, chip
  identification, capabilities, the init sequence, the per-frame register
  program, the firmware-upload proof, the rate-control split, the
  parameter grid.
* `AUDIT.md` — every answer the emulated kernel gives, checked against
  the kernel source with file:line; model choices flagged as such, and a
  plain statement of what the tests do and cannot prove.
* `NOTES.md` — state, per-blob verdicts, build and test instructions,
  first-boot risks, rollback.
* `tests/run.sh` + `tests/probe/` + `tests/c2/` — the differential test:
  the same harness linked against the stock libraries and against the open
  driver, run under qemu-arm against an emulated `/dev/Vcodec`, ION and
  M4U; compares every ioctl, every register read/write in order, the
  semantic output and the engine-readable buffer hashes. 53 cases, exits
  non-zero on any difference outside the documented cache-op whitelist
  (SPEC.md 11.1).

Build and test instructions are in NOTES.md. No phone was attached; see
NOTES.md "Risks on the first boot" before installing.
