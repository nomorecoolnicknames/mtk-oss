# State of the audio processing libraries

Verdicts for the thirteen closed libraries, with the evidence.  Every
verdict is conditional on the open audio HAL being in the image: this
component requires `audio`, and without it the stock HAL loads these
libraries at dlopen time (it is linked BIND_NOW) and they must stay closed.

**Nothing here has been run on a phone by this stream.**  The consumer
proofs are mechanical scans (`tests/run.sh`, reproducible offline); the
call-path claims are read out of the disassembly with the addresses cited
in SPEC.md.  One blob was executed under qemu (`run32`) to confirm the SCO
codec ABI by execution — `tests/smoke/`, interposer audited in AUDIT.md;
that run says nothing about the phone.  What would settle each open
question is listed in SPEC.md section 9.

## Verdicts

| stock file | verdict | evidence (SPEC.md) |
|---|---|---|
| `lib/libblisrc.so` | **delete** | HAL imports only `drvb_f0` (a 6-byte DRVB veneer, one call site at HAL 0xd6b58); the `BLI_*` SRC API is used only by the orphan `libaudioresampler.so` (§3.1, §3.12) |
| `lib/libblisrc32.so` | **delete** | only consumer is `libaudiocomponentengine.so` (and the orphan); the open HAL converts rates itself (§3.2, §4) |
| `lib/libbessound_hd_mtk.so` | **delete** | only consumer is `libaudiocomponentengine.so`; no HAL import (§3.3) |
| `lib/libbessurround_mtk.so` | **delete** | orphan: no NEEDED, no name string anywhere in the stock tree (§3.10) |
| `lib/libaudiocompensationfilter.so` | **delete** | consumers are the closed HAL and the component engine, both replaced (§3.4) |
| `lib/libaudiocomponentengine.so` | **delete** | only consumer is the closed HAL (8 symbols); the open HAL replaces the SRC and does not run the filter chain (§3.5, §4, §8) |
| `lib/libaudiocustparam.so` | **delete** | 29 NVRAM getters/setters imported only by the closed HAL chain; the open HAL reads its few records through the `nvram` component (§3.6) |
| `lib/libaudioresampler.so` | **delete** | orphan even in the stock image: no consumer, no name fragment anywhere (§3.11) |
| `lib/libcvsd_mtk.so` | **delete** | only consumer is the closed HAL's `AudioBTCVSDControl` (BT SCO over the modem CCCI bridge); no SCO transport exists on the Android 11 image (§3.8, §6) |
| `lib/libmsbc_mtk.so` | **delete** | same (§3.8, §6) |
| `lib/libmtklimiter.so` | **delete** | only consumer is `libaudiocomponentengine.so` (§3.9) |
| `lib/libmtkshifter.so` | **delete** | only consumer is `libaudiocomponentengine.so` (§3.9) |
| `lib/libspeech_enh_lib.so` | **delete** | runs only in `SPELayer` (BesRecord capture / VoIP), never in the call audio path; call enhancement is modem-side (§3.7, §5) |

No blob is "replaced by AOSP" and none is "partly": the AOSP tree references
none of them, and the open HAL needs none of them.  The functional losses are
deliberate differences, listed below and in SPEC.md section 8.

## What the removal costs (deliberate differences)

1. **Rate conversion** is the open HAL's linear interpolator, not the
   engine's polyphase SRC.  Sample-level differences are recorded in the
   audio component's SPEC.md §11.6; there is no anti-alias filtering on the
   way down.
2. **BesSound HD / compensation filter / limiter / shifter are not
   reproduced.**  With factory-default NVRAM the coefficient banks are zero
   and the AudEnh option bit is 0 (SPEC.md §4, §7), so the headphone path was
   bypassed and the speaker path ran with zero coefficients.  Whether the
   speaker path audibly changed samples with the *owner's* records is
   unmeasured — `/data/nvram` survives ROM flashes, so read LIDs 16, 51, 60
   and 63 off the phone before concluding anything about that unit.
3. **BesRecord / VoIP enhancement is gone** (`libspeech_enh_lib.so`): noise
   suppression / AGC on recordings and VoIP uplink.  The GSM call path is
   unaffected — its enhancement runs in the modem and the open HAL sends the
   same mask message (SPEC.md §5).  This contradicts the audio component's
   NOTES.md, which attributes a narrowed call uplink to this library; the
   call-site evidence says the library is not in the call path.  A call
   recording on the phone settles the disagreement.
4. **BT SCO audio** was already not carried over by the open HAL; the codecs
   went with it.  No `bluetooth.audio` HAL exists in this device tree, so
   nothing lost a transport it had.
5. The MTK `setParameters` keys for the filter chain (`SetBesLoudnessStatus`,
   `SetACFPreviewParameter`, `UpdateBesRecordParameters`, …) have no effect.

## Porter actions when listing `adsp`

- Keep `audio` in `MTKOSS_COMPONENTS` (enforced by `MTKOSS_adsp_REQUIRES`).
- Drop the `TARGET_LD_SHIM_LIBS` line for `/system/lib/libaudiocomponentengine.so`
  from `BoardConfig.mk`; it shimmed the stock HAL chain and is inert once the
  library is gone.  The device-tree reference scan prints it as an
  allowlisted note so it stays visible.
- The stock `libaudioresampler.so` and `libbessurround_mtk.so` are removed
  too: both are orphans with no consumer even in the stock image (SPEC.md
  §3.10, §3.11).  If a port ever wants the 16-bit `BLI_*` API back, it must
  come from a new open module, not from these files.

## Risks on the first boot

- **None from the removal itself** if the proof holds: no file in the image
  loads any removed library, so nothing fails at dlopen time.  The proof is
  static; a `dlopen` with a name constructed at runtime outside the scanned
  trees cannot be excluded (SPEC.md §9), but no such code exists in the AOSP
  tree or the device tree.
- The real risks are the functional losses above, not crashes: slightly
  different resampling artefacts, no loudness/EQ processing, no enhanced
  recording, no VoIP enhancement.
- If a port lists `adsp` but builds with the **stock** HAL anyway (against
  the `REQUIRES` check, e.g. by editing the makefiles), the HAL fails to
  dlopen with "cannot locate symbol" — that failure is the check working.

## Going back

Remove `adsp` from `MTKOSS_COMPONENTS`; the vendor makefile stops filtering
`MTKOSS_adsp_REPLACES` and the stock files are copied again.  If the stock
HAL is also restored (drop `audio`), re-add the `BoardConfig.mk` shim line
for `libaudiocomponentengine.so`.  No data written by these libraries needs
migrating: they held no state outside the NVRAM records, which stay on the
phone untouched.
