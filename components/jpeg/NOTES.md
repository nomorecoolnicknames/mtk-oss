# jpeg — state, unknowns and what a phone run must show

No phone is attached. Everything below was established by reading the kernel sources and the
phone's own binaries, and by running the replacement and the stock library against an emulated
kernel. Nothing here has run on hardware, and no claim says otherwise.

## State of each blob

| Blob (phone's `system/lib`) | State | Why |
|---|---|---|
| `libJpgEncPipe.so` (30 KB) | **partly replaced** | The five-function C interface is open (`src/stock_api.cpp`), byte-compatible and differentially proven (section below). The file itself cannot be swapped yet: `libcam.iopipe.so`, `libcam.camadapter.so`, `libcam.client.so` and `libfeatureio.so` all list it as NEEDED, and `libcam.iopipe.so` imports the C++ `JpgEncHal` class (`_ZN9JpgEncHalC1Ev`, `…5startEPj`, … — read from its `.dynsym`), which this component does not implement. The file goes when the open camera HAL replaces those consumers. |
| `libJpgDecPipe.so` (55 KB) | **still closed** | The hardware decode direction (decoder commands on the same node, SPEC.md §3) is not implemented. Its only consumer is `libmhalImageCodec.so` (NEEDED entry), which is itself closed. |
| `libSwJpgCodec.so` (22 KB) | **still closed** | A C++ wrapper (`JpgSwDec`) around `libmtkjpeg.so`; consumed by `libJpgDecPipe.so`. The open software codec in `src/swcodec.c` covers the same job for the open HAL, but nothing closed can be switched to it yet. |
| `libmtkjpeg.so` (240 KB) | **replaced by AOSP, not drop-in** | It is a libjpeg-turbo derivative with renamed `jpeg_*_MTK` symbols **and an MTK-extended ABI**: its `jpeg_compress_struct` is 832 bytes where every open jpeglib.h layout is smaller (376 at `JPEG_LIB_VERSION` 62, 432 at 80 — measured by compiling the Android 11 tree's headers for arm32 and by the library's own struct-size error message). The platform `libjpeg` (AOSP libjpeg-turbo) does the same job for open code — `src/swcodec.c` uses it — but a drop-in `libmtkjpeg.so` replacement would have to reproduce the extended struct layout field by field, which was not attempted. Consumers: `libJpgEncPipe.so`, `libSwJpgCodec.so`, `libcam3_hwnode.so`. |

## What was compared against the blob, and what was only read

Compared, mechanically, in `tests/run.sh` (stock `libJpgEncPipe.so` vs `libmtkoss_jpeg.so`, same
driver, same emulated kernel, traces diffed byte for byte):

- the full encode scenario (lock → config → start → wait → unlock) for NV12 640x480, YUYV 320x240
  and NV21 with a restart interval: the 64-byte CONFIG argument blocks — including the derived
  `imgStride` and `totalEncDU` fields — are identical;
- the error paths: a second lock while the encoder is busy (`-EBUSY` and the library's return
  code), config/start/wait with a descriptor that is not the recorded one (refused with no ioctl
  issued), three invalid configurations (16-bit overflow, sub-624 destination, misaligned stride)
  each answered `-EFAULT` with the exact argument bytes, and a close without DEINIT (the flush
  deinit, then a successful re-lock);
- the WAIT answers under a scripted interrupt status: done, timeout (result 3, size 0) and stall
  (result 1), including the stock library's result-code mapping;
- the ABI constants (ioctl numbers, structure sizes and offsets) against the platform header.

Only read in the disassembly, not compared by a running program:

- the `JpgEncHal` C++ class (ION/M4U allocation, VA→PA conversion, the software fallback
  `onSwEncode` at 0x2889) — specified only as far as the C API needs it;
- the decoder half of the driver and `libJpgDecPipe.so`'s interface;
- `libmtkjpeg.so`'s extended struct layout (only its size, 832, was probed by execution).

The stock side runs here because the test preloads a one-symbol shim (`__pthread_gettid`, the same
symbol the device tree's `shims/ct07_shim.c` provides for the Android 11 image): the stock Android
6 blobs import it with the old `LIBC` symbol version that newer bionic no longer exports.

## Unknowns

| Question | What would settle it |
|---|---|
| What the hardware actually writes into the destination buffer (header layout, EXIF handling, whether `totalEncDU - 1` is what the hardware expects) | a phone run: encode a known frame through the stock stack and through the open one, compare the JPEG bytes. The kernel source cannot answer this — it only programs registers. |
| The decoder command sequence `libJpgDecPipe.so` sends | an emulated-kernel run of its C API (`jpegDecStart`, `jpegDecUnlock`, …), the same method as the encoder |
| `libmtkjpeg.so`'s extended struct layout | field-by-field reversal of `jpeg_CreateCompress_MTK`'s initialisation writes, or the matching vendor header |
| Whether the hardware encoder is faster than the software fallback on this SoC | a phone benchmark; no timing model exists here |

## How to run the tests

    export MTKOSS_TREE=~/los18 MTKOSS_SYSROOT=~/ct07-root MTKOSS_PLATFORM=mt6737t
    export ARMCC=~/…/armcc RUN32=~/…/run32
    components/jpeg/tests/run.sh /tmp/jpeg

The run builds the library, the emulated kernel, the bionic shim and the drivers; checks the ABI;
runs nine differential scenarios against the stock library (SKIP with a reason if the stock
library cannot load); and runs the software codec unit tests with a check that they send no node
traffic. It exits non-zero on any difference.

## Risks on the first boot

- `component.mk` replaces no file: the stock libraries stay and nothing calls the open one until
  the camera HAL does. Installing it beside the stock set is inert.
- When the HAL starts using `mtkoss_jpeg_encode`, the hardware path needs physical addresses from
  an ION allocator; a wrong or unmapped address is a hardware DMA fault, not a clean error. The
  software path (no physical addresses) is the safe first step.
- The encoder is single-user in the kernel (SPEC.md §1): a leaked descriptor keeps it busy for
  every other client, and a second camera client's INIT fails with `-EBUSY`.
- The software codec links the platform `libjpeg`; its struct layout must match the headers the
  component is built with (verified for the Android 11 tree's headers against both the tree's
  libjpeg-turbo 2.0.3 and the phone's own libjpeg.so: 376/464 bytes at version 62).

## How to go back to the blob

Nothing was replaced, so there is nothing to restore: drop `jpeg` from `MTKOSS_COMPONENTS` and
rebuild. When a later round lists stock files in `MTKOSS_jpeg_REPLACES`, dropping the component
puts the vendor blobs back, because `mtk-oss.mk` only filters the stock copies out for listed
components.
