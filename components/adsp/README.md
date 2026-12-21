# adsp — removal of the closed MTK audio processing libraries

Thirteen closed libraries under `lib/` that the stock audio HAL pulled in for
sample-rate conversion, loudness/EQ, compensation filtering, limiting,
shifting, speech enhancement, audio NVRAM parameters and the Bluetooth SCO
codecs.  This component **removes** them; it builds no replacement code,
because the open audio HAL (`components/audio`) already loads none of them
and nothing else in the Android 11 image does (SPEC.md section 2).

- `SPEC.md` — per-library interface, loader table, call paths with blob
  addresses, the filter-chain gates, the NVRAM records and factory defaults,
  and the unknowns.
- `NOTES.md` — the verdict for every blob, what was proven how, the risks,
  and how to go back.
- `AUDIT.md` — what the test world does and does not claim.
- `component.mk` — `MTKOSS_adsp_REPLACES` (the removed files),
  `MTKOSS_adsp_REQUIRES := audio` (listing adsp without the open HAL is a
  build error: the stock HAL needs these libraries at dlopen time).
- `Android.mk` — a phony marker package only; no device code.  There is no
  `src/` directory for the same reason: the verdict for all thirteen
  libraries is deletion, so the component ships nothing to build.
- `tests/run.sh` — the differential proof: a stock control scan that must
  find the consumers, an open-image scan that must find none, and reference
  scans of the device tree, the open HAL and (opt-in) the AOSP tree.
- `tests/smoke/` — optional qemu probes that execute the stock SCO codecs
  to confirm their ABI by execution (informational, not part of the proof).

## Build

```make
MTKOSS_COMPONENTS += audio adsp    # adsp requires audio
```

The vendor makefile leaves the files in `MTKOSS_adsp_REPLACES` out of the
image through `MTKOSS_REPLACED_FILES`.  Also drop the
`TARGET_LD_SHIM_LIBS` line for `libaudiocomponentengine.so` from
`BoardConfig.mk` (it shimmed the stock HAL chain; NOTES.md).

## Test

```sh
export MTKOSS_SYSROOT=/path/to/stock-system-tree \
       MTKOSS_DEVICE_TREE=/path/to/android-11-device-tree \
       MTKOSS_PLATFORM=mt6737t
# optional, slow: MTKOSS_TREE=/path/to/android-11-source
components/adsp/tests/run.sh /tmp/adsp-test

# optional, executes the stock SCO codecs under qemu (informational):
MTKOSS_ARMCC=/path/to/armcc MTKOSS_RUN32=/path/to/run32 \
  components/adsp/tests/smoke/run.sh
```

No phone and no network.  The proof suite is static (ELF dependency
analysis); it executes no blob.  The optional smoke probes do execute two
stock codec libraries under qemu — what they can and cannot claim is in
AUDIT.md.
