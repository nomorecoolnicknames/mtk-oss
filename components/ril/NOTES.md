# State of the RIL replacements

What is open in this component, what is not, and what to expect on a first boot.
The contract and its evidence are in `SPEC.md`; the dual-SIM work is in
`NOTES-dualsim.md`, and what two recordings of the phone settled is in
`NOTES-phone.md`.  **Nothing here has been run on a phone since round 8's
changes**: the tests compare the stock binary and the replacement under
emulation against a scripted modem, nothing more.  The round-8 recordings were
taken before those changes.

## Per blob

| stock file | state | notes |
|---|---|---|
| `lib/mtk-ril.so` | **replaced** | `RIL_InitSocket`/`RIL_Init`, both AT channel sets, the per-socket request path with per-slot state, the CCMNI data interface, the two start-up hooks the daemon side calls (`onSmsReady`, `bootupGetIccid`), and the request set in `README.md`. A single `rild` serves both SIM sockets (`rild`, `rild2`). |
| `lib/librilmtk.so` | **replaced, device-tree edits pending** | the only Android 11 user is the device tree's own `libril`, which takes five symbols from it (SPEC.md 13.2). `ril_librilmtk_compat.c`, compiled into `mtk-ril.so`, exports all five; the differential test matches stock on every path that can run standalone. Dropping the file needs the device-tree edits listed in SPEC.md 13.2 (`ril_shared_libs`, the blob list that installs it, the BoardConfig.mk shim line) - all outside this repo, and `open/parts.mk` has no `ril` part yet. Until then the closed file still ships and nothing changes at run time. |
| `lib/libril.so` | keep closed | AOSP-derived, kept from the stock tree (see the device tree). |
| `bin/rild` | keep closed | starts `mtk-ril.so` through `rild.libpath`; the replacement exports the same entry points, so the stock daemon is fine. |
| `bin/gsm0710muxd` | **replaced by the `ccci` component** | it owns the `/dev/radio/*` multiplexer nodes the RIL opens; the RIL does not create them. |
| everything else (`emdlogger1`, IMS, `libmtk_*`) | out of scope | IMS/VoLTE/VoWiFi/ViLTE requests (112/113 and the vendor IMS ids) stay with the stock IMS stack by decision, not by omission. |

## How to build

```make
MTKOSS_PLATFORM   := mt6737t
MTKOSS_COMPONENTS += ril
MTKOSS_CONFIG     := $(LOCAL_PATH)/mtkoss   # optional
include hardware/mtk-oss/mtk-oss.mk
```

`components/ril/component.mk` installs `mtk-ril` as `/vendor/lib/mtk-ril.so` and
replaces the stock path `lib/mtk-ril.so`; keep `-lib/mtk-ril.so` in the vendor
blob list.  `MTKOSS_ril_STOCK_LIB` names the phone's stock `mtk-ril.so` for the
channel-table extractor (`BoardConfig.mk`).  Per-phone values come from
`/vendor/etc/mtkoss/ril.conf`, keys in `CONFIG.md`; the reference phone uses the
defaults, and the two new keys of this branch
(`logical_modem_uuid_sim2`, `radio_capability_rat_sim2`) are documented there.
`Android.mk` builds `ril_librilmtk_compat.c` into `mtk-ril.so` on top of the
existing sources; that file carries the five `librilmtk` symbols (SPEC.md
13.2).  Set `MTKOSS_RIL_DROP_LIBRILMTK=1` only together with the device-tree
edits listed there.

## How to run the tests

```sh
export MTKOSS_TREE=/path/to/android-11-tree MTKOSS_OUT=/path/to/tree/out \
       MTKOSS_SYSROOT=/path/to/phone-root MTKOSS_PLATFORM=mt6737t
source tools/emu/env.sh
components/ril/tests/run.sh /tmp/ril-tests
```

To compare a phone recording with the stock one, or one recording against
another, use `tools/at-trace.py` (`NOTES-phone.md` section 1); its output
belongs outside the repository.

`run.sh` refuses to run without the stock `system/lib/mtk-ril.so`,
`system/lib/librilmtk.so` and `system/vendor/lib/libril.so`.  It drives both RIL
sockets with the same scripted modem, compares the AT traffic per channel, the
solicited responses byte for byte, the unsolicited responses as a multiset with
the socket they arrived on, the AT tokenizer and the export contract, checks the
emulated kernel's answers, and exits non-zero on any difference.  Volatile
fields (cell-info timestamps, the NITZ text, a SIM refresh payload) are masked by
`tests/compare.py`; everything else is compared as it is.

It also runs `tests/rilcompat.c` against the stock `librilmtk.so` and the
replacement for each of the five compat symbols (SPEC.md 13.2).  Four subtests
compare equal; `proxytimer` is reported as a documented difference because the
stock library segfaults standalone (it needs the full rild initialisation) -
the replacement's behaviour there is contract-tested only, and no open-stack
caller reaches that path.

## Risks on the first boot

* **Emergency calls.**  The framework's emergency-number list does not reach
  this modem: the two vendor requests that push it (2088/2089) are not
  implemented (SPEC.md section 14, `NOTES-dualsim.md` section 8).  The modem uses
  its own list.  Do not rely on a development build to call emergency services.
* **Second SIM.**  The second slot is powered only when the framework asks; its
  card is rescanned on that slot's notification channel, which is what the stock
  transcript shows.  Whether the modem's `AT+EFUN` mask means exactly what this
  implementation assumes (bit 0 slot 1, bit 1 slot 2) is inferred from four
  transcript rows, not from a decoded modem command reference: if slot 2 comes
  up "not ready", set `persist.radio.multisim.config` and check `AT+EFUN`.
* **Data calls.**  Context ids are allocated from one pool for both slots and
  the modem's data path (`AT+EGLD`, `AT+CGDATA`) is brought up only for the
  first context; a phone that needs a second data path would show it as a
  missing PDP.  The address is always read with `AT+CGPADDR=1`, as the stock
  does, so a second context's own address is not read.
* **Properties.**  This RIL writes one property, `gsm.baseband.capability`,
  because the signal-strength conversion needs the value the stock takes from
  `AT+EPSB?`.  Per-slot values the stock publishes (`ril.iccid.simN`,
  `gsm.sim.retry.pinN`, `ril.ecclistN`) stay unset: the first is the card's
  identity data and is deliberately not copied, the other two belong to
  requests this replacement does not have.  Nothing on the boot path reads
  them, but a vendor app might.
* **Start-up handshake.**  The radio-state indications libril synthesises while
  a socket connects are not compared, because their count varies between runs
  of the same library (`NOTES-dualsim.md` section 7).
* **`librilmtk` compat symbols.**  Once the device tree drops `librilmtk.so`
  (SPEC.md 13.2), the device libril resolves its five symbols from
  `mtk-ril.so`.  Four are ignored by their callers or return what stock
  returns in a fresh process; `RIL_startRILProxys` becomes a no-op and the two
  deferred-callback paths run on fresh detached threads instead of stock's
  persistent proxy threads.  No test here runs the real device libril, so the
  first boot with the library dropped is the first real exercise of that
  combination; the failure mode to look for is a request that is never
  answered (a callback queued to a proxy thread that no longer exists).
* Cell broadcast configuration: 90 now answers what the stock answers (one
  `AT+CSCB?`, then a generic failure) and 89 is still refused, so the
  framework's channel list does not reach the modem - the same end state the
  stock library produces.
* **Channels of the start-up hooks.**  `onSmsReady` sends its three commands on
  the slot's notification channel, which is where the emulated stock sends
  them; the phone recording has them on the command channel, because the
  daemon side picks the channel from the calling thread.  If a first boot
  shows `AT+CPMS` failing, this is the place to look (`NOTES-phone.md`
  section 7).

## How to go back to the stock blob

Reinstall the stock files and drop the component from the device configuration:

```make
MTKOSS_COMPONENTS := $(filter-out ril,$(MTKOSS_COMPONENTS))
```

with `lib/mtk-ril.so` back in the vendor blob list, or simply
`adb push` the stock `mtk-ril.so` to `/vendor/lib/` on a development device and
restart `ril-daemon-mtk`.  If the device tree has already dropped
`librilmtk.so`, restore it as well (prebuilt list, `ril_shared_libs`,
`BoardConfig.mk` shim line).  Note that with both libraries present the five
compat symbols exist twice and the device libril binds to one definition
depending on load order - untested here; the clean rollback is the stock
`mtk-ril.so` together with the stock `librilmtk.so`.  Nothing else in this
component is installed, and no configuration file outside `/vendor/etc/mtkoss/`
is written, so removing those files undoes the whole component.
