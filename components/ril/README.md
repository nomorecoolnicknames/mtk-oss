# RIL replacement (`mtk-ril.so`)

Open-source replacement for the MediaTek 32-bit vendor RIL `mtk-ril.so`.  It
implements the `RIL_InitSocket` entry point and the `RIL_EnvSocket`
request/unsolicited contract used by `rild` and `libril`, the multiplexed AT
channels created by `gsm0710muxd`, and the CCMNI data interface configuration.
It also exports the five symbols the Android 11 device tree's own `libril`
takes from the closed `librilmtk.so` (`ril_librilmtk_compat.c`, SPEC.md 13.2),
so that library can be dropped once the device tree stops linking it.

`SPEC.md` records the contract and the evidence.  Kernel ABI values shared by
the MT6735 family are in `platform/mt6735-k3.18/ril*.h`; per-phone values are
read at run time from `/vendor/etc/mtkoss/ril.conf` with platform defaults in
`platform/mt6735-k3.18/ril_defaults.h` (`CONFIG.md` documents every key); the
channel-node table exists only in the phone's stock binary and is extracted by
`tools/ril-extract-stock.py` at build/test time.

## How to enable

Add `ril` to `MTKOSS_COMPONENTS` in the device configuration:

```make
MTKOSS_PLATFORM   := mt6737t
MTKOSS_COMPONENTS += ril
MTKOSS_CONFIG     := $(LOCAL_PATH)/mtkoss   # optional; or MTKOSS_DEVICE
include hardware/mtk-oss/mtk-oss.mk
```

`components/ril/component.mk` supplies `MTKOSS_ril_PACKAGES` (`mtk-ril`),
`MTKOSS_ril_REPLACES` (`lib/mtk-ril.so`) and `MTKOSS_ril_REQUIRES` (none: the
replacement needs no other open component; the stock or `ccci` multiplexer
still creates the `/dev/radio` nodes).  Put only the values that differ from
the platform defaults in `$(MTKOSS_CONFIG)/ril/ril.conf`; see `CONFIG.md` for
every key and how to find it.

In `BoardConfig.mk` name the phone's stock RIL binary for the channel-table
extractor:

```make
MTKOSS_ril_STOCK_LIB := $(LOCAL_PATH)/proprietary/system/lib/mtk-ril.so
```

`MTKOSS_KERNEL_VERSION := 3.18` is optional (3.18 is the default).

The module is named `mtk-ril` (the stock name has no platform suffix), is
installed as `/vendor/lib/mtk-ril.so`, and is 32-bit because the stock `rild`,
`libril.so` and `librilmtk.so` are 32-bit and load it into the same process.
The device tree's `libril.so` still imports `librilmtk.so`; the five symbols it
needs are now also exported by `mtk-ril` itself, so `librilmtk.so` can be
removed from `ril_shared_libs` and the blob list that installs it (SPEC.md 13.2
lists the edits and what could not be verified about the blob's origin;
`MTKOSS_RIL_DROP_LIBRILMTK=1` marks the blob lists).  No module here
links a stock library without an open replacement: `mtk-ril` links only AOSP
`liblog` and the in-tree `libmtkoss_config`.  Remove only the stock
`mtk-ril.so` from the vendor blob list, keeping `-lib/mtk-ril.so` excluded.
The existing `init` rc files and `rild.libargs` are unchanged.
`mtk-ril` exports `RIL_InitSocket` and `getIaCache` and deliberately has no
`RIL_SAP_Init`.

## How to test

Set up the emulation environment as described in `tools/emu/README.md`, then:

```sh
export MTKOSS_TREE=/path/to/android-11-tree \
       MTKOSS_OUT=/path/to/tree/out \
       MTKOSS_SYSROOT=/path/to/phone-root \
       MTKOSS_PLATFORM=mt6737t
source tools/emu/env.sh
components/ril/tests/run.sh /tmp/ril-tests
```

The runner drives both RIL sockets (`rild` for slot 1 and `rild2` for slot 2)
with about 170 requests, so the second SIM's AT traffic, responses and
unsolicited set are compared as well.  Four of them are hook cases (a negative
id in `scripts/cases.txt` makes the runner call the exported start-up hook of
that name on both libraries instead of sending a request).  It builds the replacement and test
harness, extracts the channel table
from `$MTKOSS_SYSROOT/system/lib/mtk-ril.so` (or `MTKOSS_ril_STOCK_LIB`),
installs `devices/${MTKOSS_DEVICE}/ril/*.conf` into a test configuration
directory compiled in with `-DMTKOSS_CONFIG_DIR=...`, and also builds a copy
with an empty configuration directory.  It runs the stock `mtk-ril.so`, the
configured replacement and the no-config replacement through `librilmtk.so`
and the same scripted modem, compares per-channel AT traffic, solicited and
unsolicited response parcels, the AT tokenizer and the export contract, checks
that the platform defaults reproduce the reference phone's behaviour, and
checks the emulated kernel's answers, and runs the five `librilmtk` compat
symbols against both the stock `librilmtk.so` and the replacement
(`tests/rilcompat.c`, SPEC.md 13.2).  It exits non-zero on any difference.
The sysroot must provide the stock `system/lib/mtk-ril.so`, `librilmtk.so` and
`system/vendor/lib/libril.so`.

## Known differences and unknowns

* All tests are emulation only; nothing has been run on a real phone.
* The `librilmtk` compat symbols (SPEC.md 13.2) are tested against the stock
  library standalone; the combination "device libril + compat symbols, no
  librilmtk.so" has not been run anywhere, and with both libraries present
  the duplicate symbols resolve by load order (untested).
* The deliberate safety/data-integrity differences (AT final-response
  whitespace tolerance, no emergency-call path, no MTK/SIM property writes)
  are listed in `SPEC.md` under "Deliberate differences".
* Emergency numbers are documentation only: the stock ECC path is not
  implemented and a dialled number is not special-cased.  In particular the two
  vendor requests the framework uses to push its list to the modem
  (`requestSetEccServiceCategory` 0x37799 = id 2088,
  `requestSetEccList` 0x37819 = id 2089, which sends `AT+EECCUD=<slot>` per
  entry and writes `ril.ecclist{1,2,3}`) are absent, so the modem keeps its own
  emergency-number list.  Treat builds as development builds.
* No code changes IMEI, MAC, serial numbers or other identity data; only the
  read forms of `AT+EGMR` are used.
* Dual SIM is implemented the way the stock library does it: every request
  works on its own socket's channel set and its own slot state (radio state,
  card, IMSI, operator, restricted state, STK), the modem-wide parts stay shared
  (incoming SMS, AT context ids, `AT+EFUN` slot mask), and each socket gets its
  own `RIL_RadioCapability`.  `NOTES-dualsim.md` has the evidence.  Not
  reproduced: MTK's CCCI SIM-switch ioctls and per-slot properties (below).
* Round 8 compared the replacement with the stock library on two recordings of
  the same phone (`NOTES-phone.md`): the start-up command set, the operator
  and registration polling, the signal-strength and card-info answers and the
  handling of a slot without a card now follow the stock library command for
  command and byte for byte.  The recordings themselves stay out of this
  repository - they carry cell and SIM data.  The two exported hooks the
  daemon side calls (`onSmsReady`, `bootupGetIccid`) exist again with the
  commands the blob sends from them; `bootupGetIccid` reads the ICCID and drops
  it instead of writing `ril.iccid.sim1`/`sim2`, because that is the card's
  identity data.
* The emulated modem is a fixture, not a capture from a real modem.  The
  catch-all `OK` default, `AT+COPS=?` trailing fields, `AT+ERAT?` four-field
  reply, `AT+EPSB?` value, `AT+EGMR=0,16` unsupported branch, `AT+CGDATA=?`
  reply, `+CGEV`/bearer-line replies and identity/revision/address values are
  synthetic branch-coverage fixtures; `SPEC.md` §18 lists the open items.
* `kcfg_setting`/`mdsys1` sysfs contents are placeholders in the test shim;
  the tested paths do not read them.  `/dev/binder` is faked with protocol 8
  and cannot complete a transaction.
* Not decoded/implemented: the 2 s `check_to_restart_md` timer details, full
  `+CGEV` local-PDN data-call-list URC path, full IMS/QoS/TFT/IRAT data-call
  setup (only the first PDN/cid 0 path is compared), and full ECPI call
  progress (`+CRING` basic mapping only).  Vendor band modes 200-203,
  broadcast config 89/90 and the broken stock ISIM-authentication handler
  (105) are also unimplemented; the round-6 STK/TTY/broadcast/band replies
  (`+EPBSE: 10,17,16,0`, `+CUSATE: "0102"`/`+CUSATE2: 144,0`, `+CSCB:
  0,"",""`, OK-only STK/TTY) are synthetic parser-compatible fixtures, not
  captures from a real modem.

## Request list

The vendor header defines 144 request `#define`s across 143 numeric ids
(id 15 has two aliases).  The replacement accepts 94 standard ids (95
names) plus vendor requests 2010 `MODEM_POWEROFF` and 2028 `MODEM_POWERON`,
which the Android 11 HAL uses for `SET_SIM_CARD_POWER`; the rest return
`RIL_E_REQUEST_NOT_SUPPORTED`.  Entries marked implemented match the tested
stock paths; where only a limited stock path is reproduced, the note says
so.  Not-applicable ids are absent from this hardware/HAL path, and each
not-started id gives its reason.

| id | request | state | note |
|---|---|---|---|
| 1 | `RIL_REQUEST_GET_SIM_STATUS` | implemented | compared in differential tests |
| 2 | `RIL_REQUEST_ENTER_SIM_PIN` | implemented | compared in differential tests |
| 3 | `RIL_REQUEST_ENTER_SIM_PUK` | implemented | compared in differential tests |
| 4 | `RIL_REQUEST_ENTER_SIM_PIN2` | implemented | compared in differential tests |
| 5 | `RIL_REQUEST_ENTER_SIM_PUK2` | implemented | compared in differential tests |
| 6 | `RIL_REQUEST_CHANGE_SIM_PIN` | implemented | compared in differential tests |
| 7 | `RIL_REQUEST_CHANGE_SIM_PIN2` | implemented | compared in differential tests |
| 8 | `RIL_REQUEST_ENTER_NETWORK_DEPERSONALIZATION` | implemented | compared in differential tests |
| 9 | `RIL_REQUEST_GET_CURRENT_CALLS` | implemented | compared in differential tests |
| 10 | `RIL_REQUEST_DIAL` | implemented | compared in differential tests |
| 11 | `RIL_REQUEST_GET_IMSI` | implemented | compared in differential tests |
| 12 | `RIL_REQUEST_HANGUP` | implemented | compared in differential tests |
| 13 | `RIL_REQUEST_HANGUP_WAITING_OR_BACKGROUND` | implemented | compared in differential tests |
| 14 | `RIL_REQUEST_HANGUP_FOREGROUND_RESUME_BACKGROUND` | implemented | compared in differential tests |
| 15 | `RIL_REQUEST_SWITCH_WAITING_OR_HOLDING_AND_ACTIVE` / `RIL_REQUEST_SWITCH_HOLDING_AND_ACTIVE` | implemented | both header aliases accepted |
| 16 | `RIL_REQUEST_CONFERENCE` | implemented | compared in differential tests |
| 17 | `RIL_REQUEST_UDUB` | implemented | compared in differential tests |
| 18 | `RIL_REQUEST_LAST_CALL_FAIL_CAUSE` | implemented | compared in differential tests |
| 19 | `RIL_REQUEST_SIGNAL_STRENGTH` | implemented | compared in differential tests |
| 20 | `RIL_REQUEST_VOICE_REGISTRATION_STATE` | implemented | compared in differential tests |
| 21 | `RIL_REQUEST_DATA_REGISTRATION_STATE` | implemented | compared in differential tests |
| 22 | `RIL_REQUEST_OPERATOR` | implemented | compared in differential tests |
| 23 | `RIL_REQUEST_RADIO_POWER` | implemented | compared in differential tests |
| 24 | `RIL_REQUEST_DTMF` | implemented | matches the stock no-active-call path (`RIL_E_CANCELLED`) |
| 25 | `RIL_REQUEST_SEND_SMS` | implemented | compared in differential tests |
| 26 | `RIL_REQUEST_SEND_SMS_EXPECT_MORE` | implemented | compared in differential tests |
| 27 | `RIL_REQUEST_SETUP_DATA_CALL` | implemented | compared in differential tests; a second context takes the next free cid and skips `AT+EGLD`/`AT+CGDATA` |
| 28 | `RIL_REQUEST_SIM_IO` | implemented | compared in differential tests |
| 29 | `RIL_REQUEST_SEND_USSD` | implemented | compared in differential tests |
| 30 | `RIL_REQUEST_CANCEL_USSD` | implemented | compared in differential tests |
| 31 | `RIL_REQUEST_GET_CLIR` | implemented | compared in differential tests |
| 32 | `RIL_REQUEST_SET_CLIR` | implemented | compared in differential tests |
| 33 | `RIL_REQUEST_QUERY_CALL_FORWARD_STATUS` | implemented | compared in differential tests |
| 34 | `RIL_REQUEST_SET_CALL_FORWARD` | implemented | compared in differential tests |
| 35 | `RIL_REQUEST_QUERY_CALL_WAITING` | implemented | compared in differential tests |
| 36 | `RIL_REQUEST_SET_CALL_WAITING` | implemented | compared in differential tests |
| 37 | `RIL_REQUEST_SMS_ACKNOWLEDGE` | implemented | acknowledges a pending incoming SMS (`AT+CNMA=1, 2, "0000"`, or `AT+CNMA=2, 3, "00xx00"` with the failure cause); without one the stock's no-AT `RIL_E_GENERIC_FAILURE` |
| 38 | `RIL_REQUEST_GET_IMEI` | implemented | compared in differential tests |
| 39 | `RIL_REQUEST_GET_IMEISV` | implemented | compared in differential tests |
| 40 | `RIL_REQUEST_ANSWER` | implemented | compared in differential tests |
| 41 | `RIL_REQUEST_DEACTIVATE_DATA_CALL` | implemented | compared in differential tests |
| 42 | `RIL_REQUEST_QUERY_FACILITY_LOCK` | implemented | compared in differential tests |
| 43 | `RIL_REQUEST_SET_FACILITY_LOCK` | implemented | compared in differential tests |
| 44 | `RIL_REQUEST_CHANGE_BARRING_PASSWORD` | implemented | compared in differential tests |
| 45 | `RIL_REQUEST_QUERY_NETWORK_SELECTION_MODE` | implemented | compared in differential tests |
| 46 | `RIL_REQUEST_SET_NETWORK_SELECTION_AUTOMATIC` | implemented | compared in differential tests |
| 47 | `RIL_REQUEST_SET_NETWORK_SELECTION_MANUAL` | implemented | compared in differential tests |
| 48 | `RIL_REQUEST_QUERY_AVAILABLE_NETWORKS` | implemented | compared in differential tests |
| 49 | `RIL_REQUEST_DTMF_START` | implemented | matches the stock no-active-call path (`RIL_E_CANCELLED`) |
| 50 | `RIL_REQUEST_DTMF_STOP` | implemented | matches the stock no-active-call path (`RIL_E_CANCELLED`) |
| 51 | `RIL_REQUEST_BASEBAND_VERSION` | implemented | compared in differential tests |
| 52 | `RIL_REQUEST_SEPARATE_CONNECTION` | implemented | compared in differential tests |
| 53 | `RIL_REQUEST_SET_MUTE` | implemented | compared in differential tests |
| 54 | `RIL_REQUEST_GET_MUTE` | implemented | compared in differential tests |
| 55 | `RIL_REQUEST_QUERY_CLIP` | implemented | compared in differential tests |
| 56 | `RIL_REQUEST_LAST_DATA_CALL_FAIL_CAUSE` | implemented | returns the stock fixed initial cause 14 |
| 57 | `RIL_REQUEST_DATA_CALL_LIST` | implemented | sends `AT+EGTYPE?` and returns the empty list |
| 58 | `RIL_REQUEST_RESET_RADIO` | implemented | compared in differential tests |
| 59 | `RIL_REQUEST_OEM_HOOK_RAW` | not started | generic AT pass-through omitted; could reach identity-writing or dialling forms |
| 60 | `RIL_REQUEST_OEM_HOOK_STRINGS` | not started | generic AT pass-through omitted; could reach identity-writing or dialling forms |
| 61 | `RIL_REQUEST_SCREEN_STATE` | implemented | compared in differential tests |
| 62 | `RIL_REQUEST_SET_SUPP_SVC_NOTIFICATION` | implemented | compared in differential tests |
| 63 | `RIL_REQUEST_WRITE_SMS_TO_SIM` | implemented | compared in differential tests |
| 64 | `RIL_REQUEST_DELETE_SMS_ON_SIM` | implemented | compared in differential tests |
| 65 | `RIL_REQUEST_SET_BAND_MODE` | implemented | standard modes 0-5 and 100; vendor modes 200-203 unsupported |
| 66 | `RIL_REQUEST_QUERY_AVAILABLE_BAND_MODE` | implemented | compared in differential tests |
| 67 | `RIL_REQUEST_STK_GET_PROFILE` | not applicable | no stock handler (unreachable two-byte stubs) |
| 68 | `RIL_REQUEST_STK_SET_PROFILE` | not applicable | no stock handler (unreachable two-byte stubs) |
| 69 | `RIL_REQUEST_STK_SEND_ENVELOPE_COMMAND` | implemented | compared in differential tests |
| 70 | `RIL_REQUEST_STK_SEND_TERMINAL_RESPONSE` | implemented | compared in differential tests |
| 71 | `RIL_REQUEST_STK_HANDLE_CALL_SETUP_REQUESTED_FROM_SIM` | implemented | compared in differential tests |
| 72 | `RIL_REQUEST_EXPLICIT_CALL_TRANSFER` | implemented | compared in differential tests |
| 73 | `RIL_REQUEST_SET_PREFERRED_NETWORK_TYPE` | implemented | compared in differential tests |
| 74 | `RIL_REQUEST_GET_PREFERRED_NETWORK_TYPE` | implemented | compared in differential tests |
| 75 | `RIL_REQUEST_GET_NEIGHBORING_CELL_IDS` | implemented | compared in differential tests |
| 76 | `RIL_REQUEST_SET_LOCATION_UPDATES` | implemented | compared in differential tests |
| 77 | `RIL_REQUEST_CDMA_SET_SUBSCRIPTION_SOURCE` | not applicable | CDMA/1x, not applicable to this GSM/WCDMA/LTE modem |
| 78 | `RIL_REQUEST_CDMA_SET_ROAMING_PREFERENCE` | not applicable | CDMA/1x, not applicable to this GSM/WCDMA/LTE modem |
| 79 | `RIL_REQUEST_CDMA_QUERY_ROAMING_PREFERENCE` | not applicable | CDMA/1x, not applicable to this GSM/WCDMA/LTE modem |
| 80 | `RIL_REQUEST_SET_TTY_MODE` | implemented | compared in differential tests |
| 81 | `RIL_REQUEST_QUERY_TTY_MODE` | not applicable | no stock handler |
| 82 | `RIL_REQUEST_CDMA_SET_PREFERRED_VOICE_PRIVACY_MODE` | not applicable | CDMA/1x, not applicable to this GSM/WCDMA/LTE modem |
| 83 | `RIL_REQUEST_CDMA_QUERY_PREFERRED_VOICE_PRIVACY_MODE` | not applicable | CDMA/1x, not applicable to this GSM/WCDMA/LTE modem |
| 84 | `RIL_REQUEST_CDMA_FLASH` | not applicable | CDMA/1x, not applicable to this GSM/WCDMA/LTE modem |
| 85 | `RIL_REQUEST_CDMA_BURST_DTMF` | not applicable | CDMA/1x, not applicable to this GSM/WCDMA/LTE modem |
| 86 | `RIL_REQUEST_CDMA_VALIDATE_AND_WRITE_AKEY` | not applicable | CDMA/1x, not applicable to this GSM/WCDMA/LTE modem |
| 87 | `RIL_REQUEST_CDMA_SEND_SMS` | not applicable | CDMA/1x, not applicable to this GSM/WCDMA/LTE modem |
| 88 | `RIL_REQUEST_CDMA_SMS_ACKNOWLEDGE` | not applicable | CDMA/1x, not applicable to this GSM/WCDMA/LTE modem |
| 89 | `RIL_REQUEST_GSM_GET_BROADCAST_SMS_CONFIG` | not started | the stock's handler is `requestGSMGetBroadcastSMSConfigEx` 0x5676d (980 bytes) with the shared CB parser `rild_sms_handleCBConfig` 0x56601; the Android 11 framework asks for the list with 89 only on the vendor HAL path, so the list itself is not reproduced (the request answers `RIL_E_REQUEST_NOT_SUPPORTED`, as before) |
| 90 | `RIL_REQUEST_GSM_SET_BROADCAST_SMS_CONFIG` | implemented as stock | `requestGSMSetBroadcastSMSConfigEx` 0x56b41 reads the modem's current configuration (one `AT+CSCB?`) and then answers `RIL_E_GENERIC_FAILURE`; the phone log has error 2 for all 40 requests and the trace exactly one `AT+CSCB?` per request, so that is what the replacement does.  The channel list itself is still not written to the modem |
| 91 | `RIL_REQUEST_GSM_SMS_BROADCAST_ACTIVATION` | implemented | compared in differential tests |
| 92 | `RIL_REQUEST_CDMA_GET_BROADCAST_SMS_CONFIG` | not applicable | CDMA/1x, not applicable to this GSM/WCDMA/LTE modem |
| 93 | `RIL_REQUEST_CDMA_SET_BROADCAST_SMS_CONFIG` | not applicable | CDMA/1x, not applicable to this GSM/WCDMA/LTE modem; the stock library has no handler either, it answers `RIL_E_REQUEST_NOT_SUPPORTED` (error 6 in the phone log) and so does the replacement |
| 94 | `RIL_REQUEST_CDMA_SMS_BROADCAST_ACTIVATION` | not applicable | CDMA/1x, not applicable to this GSM/WCDMA/LTE modem |
| 95 | `RIL_REQUEST_CDMA_SUBSCRIPTION` | not applicable | CDMA/1x, not applicable to this GSM/WCDMA/LTE modem |
| 96 | `RIL_REQUEST_CDMA_WRITE_SMS_TO_RUIM` | not applicable | CDMA/1x, not applicable to this GSM/WCDMA/LTE modem |
| 97 | `RIL_REQUEST_CDMA_DELETE_SMS_ON_RUIM` | not applicable | CDMA/1x, not applicable to this GSM/WCDMA/LTE modem |
| 98 | `RIL_REQUEST_DEVICE_IDENTITY` | not applicable | HAL maps identity to 38 `GET_IMEI` |
| 99 | `RIL_REQUEST_EXIT_EMERGENCY_CALLBACK_MODE` | not started | emergency callback mode intentionally omitted (`SPEC.md` §14) |
| 100 | `RIL_REQUEST_GET_SMSC_ADDRESS` | implemented | compared in differential tests |
| 101 | `RIL_REQUEST_SET_SMSC_ADDRESS` | implemented | compared in differential tests |
| 102 | `RIL_REQUEST_REPORT_SMS_MEMORY_STATUS` | implemented | compared in differential tests |
| 103 | `RIL_REQUEST_REPORT_STK_SERVICE_IS_RUNNING` | implemented | compared in differential tests |
| 104 | `RIL_REQUEST_CDMA_GET_SUBSCRIPTION_SOURCE` | not applicable | CDMA/1x, not applicable to this GSM/WCDMA/LTE modem |
| 105 | `RIL_REQUEST_ISIM_AUTHENTICATION` | not started | stock handler returns stack-pointer bytes; not reproduced (`SPEC.md` §19) |
| 106 | `RIL_REQUEST_ACKNOWLEDGE_INCOMING_GSM_SMS_WITH_PDU` | implemented | compared in differential tests |
| 107 | `RIL_REQUEST_STK_SEND_ENVELOPE_WITH_STATUS` | implemented | compared in differential tests |
| 108 | `RIL_REQUEST_VOICE_RADIO_TECH` | implemented | compared in differential tests, both sockets; `AT+EPSB?` goes to the first slot's first reader |
| 109 | `RIL_REQUEST_GET_CELL_INFO_LIST` | implemented | compared in differential tests |
| 110 | `RIL_REQUEST_SET_UNSOL_CELL_INFO_LIST_RATE` | implemented | compared in differential tests |
| 111 | `RIL_REQUEST_SET_INITIAL_ATTACH_APN` | implemented | queries `AT+EGMR=0,16`; no supported-branch APN commands |
| 112 | `RIL_REQUEST_IMS_REGISTRATION_STATE` | implemented as stock | answers success with the two ints `{0, 1}` and no AT traffic, which is what the stock library does; IMS/VoLTE itself stays with the stock IMS stack (`rilNwMain` 0x2ac6c has the rest, we do not take it over) |
| 113 | `RIL_REQUEST_IMS_SEND_SMS` | not started | as 112 |
| 114 | `RIL_REQUEST_SIM_TRANSMIT_APDU_BASIC` | implemented | compared in differential tests |
| 115 | `RIL_REQUEST_SIM_OPEN_CHANNEL` | implemented | compared in differential tests |
| 116 | `RIL_REQUEST_SIM_CLOSE_CHANNEL` | implemented | compared in differential tests |
| 117 | `RIL_REQUEST_SIM_TRANSMIT_APDU_CHANNEL` | implemented | compared in differential tests |
| 118 | `RIL_REQUEST_NV_READ_ITEM` | not started | NV item access not implemented |
| 119 | `RIL_REQUEST_NV_WRITE_ITEM` | not started | NV item access not implemented |
| 120 | `RIL_REQUEST_NV_WRITE_CDMA_PRL` | not started | NV item access not implemented |
| 121 | `RIL_REQUEST_NV_RESET_CONFIG` | not started | NV item access not implemented |
| 122 | `RIL_REQUEST_SET_UICC_SUBSCRIPTION` | not applicable | no handler in the stock library either; MTK switches SIMs over CCCI ioctls (`NOTES-dualsim.md` section 4), not over this request |
| 123 | `RIL_REQUEST_ALLOW_DATA` | implemented | compared in differential tests |
| 124 | `RIL_REQUEST_GET_HARDWARE_CONFIG` | not started | hardware config request not implemented |
| 125 | `RIL_REQUEST_SIM_AUTHENTICATION` | implemented | compared in differential tests |
| 126 | `RIL_REQUEST_GET_DC_RT_INFO` | not started | data-call runtime info not implemented |
| 127 | `RIL_REQUEST_SET_DC_RT_INFO_RATE` | not started | data-call runtime info not implemented |
| 128 | `RIL_REQUEST_SET_DATA_PROFILE` | not started | `SET_DATA_PROFILE` not implemented (no stock handler) |
| 129 | `RIL_REQUEST_SHUTDOWN` | not started | shutdown not implemented |
| 130 | `RIL_REQUEST_GET_RADIO_CAPABILITY` | implemented | compared in differential tests |
| 131 | `RIL_REQUEST_SET_RADIO_CAPABILITY` | implemented | compared in differential tests |
| 132 | `RIL_REQUEST_START_LCE` | not applicable | rejected by the Android 11 radio HAL before the vendor RIL |
| 133 | `RIL_REQUEST_STOP_LCE` | not applicable | rejected by the Android 11 radio HAL before the vendor RIL |
| 134 | `RIL_REQUEST_PULL_LCEDATA` | not applicable | rejected by the Android 11 radio HAL before the vendor RIL |
| 135 | `RIL_REQUEST_GET_ACTIVITY_INFO` | not started | activity info not implemented |
| 136 | `RIL_REQUEST_SET_CARRIER_RESTRICTIONS` | not started | carrier restrictions not implemented |
| 137 | `RIL_REQUEST_GET_CARRIER_RESTRICTIONS` | not started | carrier restrictions not implemented |
| 138 | `RIL_REQUEST_SEND_DEVICE_STATE` | not applicable | rejected by the Android 11 radio HAL before the vendor RIL |
| 139 | `RIL_REQUEST_SET_UNSOLICITED_RESPONSE_FILTER` | not applicable | rejected by the Android 11 radio HAL before the vendor RIL |
| 140 | `RIL_REQUEST_SET_SIM_CARD_POWER` | not applicable | HAL maps `SET_SIM_CARD_POWER` to vendor 2010/2028 |
| 141 | `RIL_REQUEST_SET_CARRIER_INFO_IMSI_ENCRYPTION` | not started | carrier IMSI encryption not implemented |
| 142 | `RIL_REQUEST_START_NETWORK_SCAN` | not started | network scan not implemented |
| 143 | `RIL_REQUEST_STOP_NETWORK_SCAN` | not started | network scan not implemented |

Vendor requests: `2010 RIL_REQUEST_MODEM_POWEROFF` is implemented (`AT+EPOF`,
restricted-state 1014 and vendor unsolicited responses); `2028
RIL_REQUEST_MODEM_POWERON` matches the stock no-op success on the CCCI path.
Standard id 140 (`SET_SIM_CARD_POWER`) is not handled by the vendor RIL; the
device HAL maps it to those vendor ids (see `SPEC.md` §17).  The other vendor
phonebook/UPB ids (`2012`, `2046`, `2048`, `2050`, ...) are outside the
144-request table; Android 11 reads the SIM phonebook through request 28
`RIL_REQUEST_SIM_IO`, implemented and tested for EF ADN, ICCID and IMSI
(`SPEC.md` §19).
