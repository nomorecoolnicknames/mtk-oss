# Dual SIM: what the stock library does and what this replacement reproduces

The CT07 has two SIM slots and one modem (MD1).  `persist.radio.multisim.config`
is `dsds`, `ro.telephony.sim.count` and `persist.gemini.sim_num` are `2`, and
`ril.current.share_modem=2` (device tree `device.mk`).  The framework talks to
two RIL sockets, `rild` (slot 1) and `rild2` (slot 2); `rild` creates both, so
there is **one** daemon, not two: `init.ct07.rc` lists one `ril-daemon-mtk`
service with `socket rild`, `rild2`, `rild3`, `rild4`.

Evidence below is from the stock 32-bit binaries
(`system/lib/librilmtk.so`, `system/lib/mtk-ril.so`, both with full `.dynsym`
tables) and from the differential runs of `tests/run.sh`, which drives both
sockets against the same scripted modem.  Nothing here has been run on a
phone.

## 1. How a request reaches the right slot's channels

`librilmtk.so`:

* channel id per request = `proxyId + 6 * socketId`.
  `enqueue` (`_ZN7android7enqueueEPNS_11RequestInfoEPvjPNS_16UserCallbackInfoE13RIL_SOCKET_ID`,
  0x158f9) reads `proxyId` from the request table entry (`ldr r7,[r0,#12]`,
  0x159ea), then adds `#6`/`#12`/`#18` for socket 1/2/3 or nothing for socket 0
  (0x15a1c, 0x15a24, 0x15a2e, 0x15a34) and stores the sum into the
  `RequestInfo` (`str r4,[r0,#24]`, 0x15a3c).
* `RIL_queryMyChannelId` (0x15859, 4 bytes) is the getter for that field:
  `ldr r0,[r0,#24] / bx lr`.  The vendor RIL therefore learns the slot from the
  channel id, not from the `socket_id` argument of `onRequest`.
* `RIL_registerSocket` (0xf2e9) creates one socket object per id; the names are
  a code table, not a search: id 0 `"rild"`, id 1 `"rild2"`, id 2 `"rild3"`,
  id 3 `"rild4"` (`initRilSocket` 0xef0c, `tbb` at 0xef30, bytes `02 07 0b 0f`;
  strings at 0x1d10e/0x1d114/0x1d11a).  `RilSocket::socketInit` (0x140a5) does
  `snprintf(buf, 64, "ANDROID_SOCKET_%s", name)` (0x140d0) + `getenv` +
  `strtol` + `listen`.
* the per-socket runtime record is a 36-byte array at `.bss` 0x25108:
  `{socketId, listenFd, commandFd, "radio", aux, event, cb}` (built 0xf100-0xf136).
  Solicited responses are written to `record[socket_id].commandFd` in
  `RIL_onRequestComplete` (0xf835: `ldr r6,[r0,#20]`, `mla r0,36,r6,0x25108`,
  fd at `+0x08`), pending lists are `s_pending[socket_id]` at 0x25000 with a
  mutex per slot at 0x24ef8.  `RIL_onUnsolicitedResponseSocket` (0xff3d) routes
  by the same record and caches (except id 0xc00) when the fd is `-1`
  (`cacheUrc` 0x15019, `sendPendedUrcs` 0x14f85).
* `getSimCount` (0x124b1) is the constant 2.

`mtk-ril.so`:

* `RIL_InitSocket` (0x1ade1, 948 bytes) is MTK's `RIL_Init`: it stores the env
  pointer (`.got` 0x85ef4), parses `rild.libargs` with `getopt "p:d:s:m:"`
  (0x6076a) and returns **one** functions table, the constant at 0x83a10
  (`version=10`, `onRequest=0x18c95`, `onStateRequest=0x171b1`).  No socket id
  exists at init time.
* `onRequest` (0x18c94; no dynsym entry, found through the table word 0x83a14 and
  the `.ARM.exidx` range 0x18c94..0x19330) gets the slot from the token:
  `0x18cf6: mov r0,r5` / `0x18d02: blx r1` calls `env->QueryMyChannelId(token)`
  and buckets the answer with `cmp` against 17/11/5 into four base addresses
  (`.data` 0x873f4/0x873f0/0x873ec/0x873e8).  With two SIMs the buckets are
  0-5 -> slot 1 and 6-11 -> slot 2, which is the same split
  `channel = proxyId + 6*socketId` produces.
* the module chain `rilSimMain 0x22a0d` -> `rilNwMain 0x2ac6d` ->
  `rilCcMain 0x1c04d` -> `rilSsMain 0x1d469` -> `rilSmsMain 0x2fdf1` ->
  `rilStkMain 0x264fd` -> `rilOemMain 0x33cdd` -> `rilDataMain 0x2e28d` is
  called with the same four arguments for every slot; each handler re-derives
  the slot itself with `getRILChannelCtxFromToken` (0x34961) and
  `getRILIdByChannelCtx` (`0x22cb4`/`0x22cb8` in `rilSimMain`).
* `setRadioState` (0x171b5) keeps one state word per socket: `cmp r5,#1/#2/#3`
  selects `.data` 0x873ec/0x873f0/0x873f4, default 0x873e8 (0x171c2, `ldr r6,[r4]`
  / `str r7,[r4]`).
* `getSimIdfromSocketId` (0x25d8b) clamps an id to 0..3 (used by the STK
  helpers); `getMSimProperty`/`setMSimProperty` (0x178d9/0x179dd) keep a
  comma-separated list in one property, while the ECC list, the ICCID and the
  PIN retry counters use a per-slot property name suffix
  (`ril.ecclist{1,2,3}` at 0x7f2c0/0x7f2d9/0x7f2f2, `ril.iccid.sim1..4`
  0x87070.., `gsm.sim.retry.pin1{,.2,.3,.4}` 0x7f370..).

## 2. What a slot's start-up looks like

The stock sends the whole channel setup sequence twice, once per set
(`pttynoti`/`pttycmd1..4`/`atci1` and `ptty2noti`/`ptty2cmd1..4`/`atci2`), which
this replacement already did before this branch (SPEC.md section 4 and the
ordered transcript in the tests).  On top of that, per socket:

* one `RIL_UNSOL_RADIO_CAPABILITY` (1042) with the slot's own technology mask and
  logical modem uuid,
* the radio state starts `RADIO_STATE_UNAVAILABLE`; the first slot is taken to
  `RADIO_STATE_OFF` at start-up, the second one stays unavailable until the
  framework powers it.

Both facts are from the differential transcript (`tests/run.sh` stock run):
socket 2 receives `1042` with `rat=0x00010000` (RAF_GSM only) and
`logicalModemUuid="modem_sys1_ps2"`, while socket 1 gets `rat=0x00014008`
(LTE|GSM|UMTS) and `"modem_sys1_ps1"`.  The uuid suffix is the slot number and
was already in the string table; the technology masks match the modem's default
network mode `ro.telephony.default_network=9,1` (device tree): LTE/GSM/UMTS on
slot 1, GSM only on slot 2.

## 3. Powering a slot: `AT+EFUN` is a slot mask

Measured on the same modem from the two transcripts:

| request | channel | commands |
|---|---|---|
| `RADIO_POWER 1` on socket 1 | slot 1 command channel | `AT+EGFB=0,1`, `AT+EGTYPE=2`, `AT+EGMR=0,16`, `AT+CGPRCO=0,...`, `AT+CGDCONT=0,"IP","",,0,0`, `AT+EFUN=1`, then `AT+CPIN?`, `AT+EPINC` on the same channel |
| `RADIO_POWER 1` on socket 2 | slot 1 command channel | `AT+EGFB=0,1`, `AT+EFUN=3`, then `AT+CPIN?`, `AT+EPINC` on **slot 2's notification channel** |
| `RADIO_POWER 0` on socket 1, slot 2 still on | slot 1 command channel | `AT+EFUN=2` |
| `RADIO_POWER 0` on socket 1, no other slot on | slot 1 command channel | `AT+EFUN=0` |

`AT+EFUN` therefore carries a mask of the slots the modem serves: bit 0 slot 1,
bit 1 slot 2 (`1`, `2`, `3`, `0` in the four rows).  Powering the second slot
does not repeat the data-context reset commands (`AT+EGMR=0,16`,
`AT+CGPRCO`, `AT+CGDCONT`), and it rescans the card on the second set's
notification channel instead of the requesting command channel.

The same mask decides the context teardown: with the modem staying up for the
other slot, `RADIO_POWER 0` first clears context 0
(`AT+EGMR=0,16`, `AT+CGPRCO=0,...`, `AT+CGDCONT=0,"IP","",,0,0`).

## 4. The SIM switch is not an AT protocol

MTK's separate SIM-switch machinery (`requestConfigSimSwitch` 0x31e39,
`getSimSwitchMode` 0x31cd9, `isSimSwitchSwapped` 0x32015,
`setSimSwitchMD1PowerOff` 0x337bd, `isSimSwitchMD1PowerOff` 0x33739,
`resetSimSwitchMDPowerOff` 0x33e55, `setSimSwitchProp` 0x173c5) works over CCCI:

* `getSimSwitchMode` opens `/dev/ccci_ioctl1` (`movw r1,#0x802`, 0x31d24) and
  issues ioctl `0x80044318`,
* `requestConfigSimSwitch` issues `0x80044316`,
* `ril.simswitch.mode` (default `"3"`), `gsm.simswitch.offmd1`,
  `cdma.simswitch.offmd3` and `persist.radio.simswitch` carry the state.

No request id reaches `requestConfigSimSwitch` (no caller and no PLT slot), and
neither `AT+ES3G=` nor `AT+ERAT=` is emitted from that code: `AT+ES3G=%d, %d`
(0x5f53b) comes from the radio-capability path and `AT+ERAT=%d,%d` (0x65be6)
from the preferred-network-type path.  **Consequence for this replacement: no
CCCI ioctl, no SIM-switch property, and no `AT+ES3G`/`AT+ERAT` slot argument is
reproduced** - the open RIL serves each slot through its own channel set and
lets the modem's `AT+EFUN` mask decide which SIM it talks to.  A phone whose
framework *asks* for a slot switch (`RIL_REQUEST_SET_UICC_SUBSCRIPTION`, 122)
gets `RIL_E_REQUEST_NOT_SUPPORTED` from both the stock library (id 122 is not in
any dispatcher, section 5) and this one.

## 5. Which standard requests the stock library has handlers for

Read off the dispatcher compare chains (`onRequest` 0x18c94 calls eight module
dispatchers; `rilSimMain` 0x22a0d is a binary search with `cmp.w r0,#0x7e8` at
0x22a10, `rilNwMain` 0x2ac6d a linear `cmp r0,#imm` chain, `rilCcMain` 0x1c04d
moves the id to `r4` first at 0x1c04e, and so on):

* the standard ids this replacement implements are exactly the ones the stock
  has handlers for, **except 89 and 90** (`RIL_REQUEST_GSM_GET_BROADCAST_SMS_CONFIG`,
  `RIL_REQUEST_GSM_SET_BROADCAST_SMS_CONFIG`, both in `rilSmsMain` 0x2fdf0,
  which also has 91), and
* the ids this replacement leaves to other software that the stock *does* handle
  are 59/60 (OEM hooks: a generic AT pass-through, excluded by decision), 105
  (ISIM authentication, whose stock handler returns stack bytes, SPEC.md
  section 19) and 112 (IMS registration state: IMS stays with the stock IMS
  stack by decision).
* For 122 (`SET_UICC_SUBSCRIPTION`), 124, 126, 127, 129, 135, 136, 137, 141, 142
  and 143 the stock has **no** handler either, so answering
  `RIL_E_REQUEST_NOT_SUPPORTED` is the same behaviour.

Only ids 1-143 were checked this way; the vendor ids in 2000..2144 that the
stock handles (86 of them) are not implemented, and the Android 11 framework
does not send them.

## 6. The second slot in this replacement

* `struct slot s_slot[RIL_SOCKET_NUM]` holds the radio state, the card status,
  the IMSI, the operator numeric, the restricted state, the STK running flag and
  the pending STK payload, one per socket (`mtk_ril.c`).
* `chan_sel(slot, base)` returns `base + RIL_CHANNEL_OFFSET` for slot 2, so every
  request handler works on its own slot's set.  The slot itself comes from the
  `socket_id` `onRequest` receives, which equals the stock's channel bucket
  (section 1).
* Modem-wide state stays modem-wide, because the modem is one: the incoming SMS
  type (`showCurrIncomingSmsType`, read at 0x2f29c in `requestSMSAcknowledge`, is
  a single global in the stock), the AT context ids (a data call on slot 2 takes
  the next free context: `AT+CGACT=1,2` in the transcript), the `AT+EFUN` mask,
  and the logical modem itself for `RESET_RADIO` / `MODEM_POWEROFF`.
* unsolicited responses go to the slot whose channel produced them; the
  notification handler learns the slot from the channel it was opened for.

## 7. What is compared, and what is not

`tests/run.sh` sends about fifty requests over `rild2` as well (radio power on
slot 2, SIM status, IMSI, signal strength, both registration states, operator,
network selection, cell info and neighbours, radio capability, current calls,
SIM I/O, SMSC address, SMS write/delete/send/acknowledge, USSD, call waiting and
forwarding, dial/answer/hangup, CLIP, facility lock, broadcast activation, data
call setup/list/deactivate, allow data, location updates, unsolicited cell info
rate, screen state, mute, preferred network type, band mode, CLIR) and compares
the AT traffic per channel, the solicited responses and the unsolicited set
(with the socket each one arrived on) against the stock library.

Not compared, not implemented:

* `RIL_REQUEST_SET_UICC_SUBSCRIPTION` (122) and the CCCI SIM-switch ioctls: the
  stock has no handler for the request, and the ioctl path is a separate daemon
  concern (section 4).
* the vendor SIM-switch requests MTK's own framework uses (none of the 86 vendor
  ids in 2000..2144 that `rilSimMain`/`rilNwMain`/`rilCcMain` handle are
  reproduced; the Android 11 framework does not send them).
* per-slot properties (`ril.iccid.simN`, `gsm.sim.retry.pinN`, `ril.ecclistN`):
  this replacement writes no properties at all (SPEC.md, deliberate
  differences).
* the radio-state indications libril synthesises for a socket while it is
  being connected (`1000` and `1019`): libril keeps one "last radio state"
  cache for all sockets, so how many of them a newly connected socket receives
  varies between runs of the same library.  The comparison therefore starts
  at the first request (`tests/compare.py`, `LIBRIL_STARTUP_IDS`); everything
  the RIL decides itself is compared from then on, including the two
  RIL_CONNECTED/SIM-status indications the stock sends when it switches the
  modem to the second SIM.

## 8. Known gaps in the dual-SIM support

* Emergency number list: the stock pushes the framework's list to the modem with
  `AT+EECCUD=<slot>` per entry from `requestSetEccList` (0x37819, reached from
  vendor id 2089 at `rilCcMain` 0x1c294) and stores it in `ril.ecclist{1,2,3}`;
  `requestSetEccServiceCategory` (0x37799, vendor id 2088) writes
  `ril.ecc.service.category.*`.  **Neither is implemented here.**  The framework
  therefore cannot update which numbers this modem treats as emergency numbers;
  the modem keeps its own list.  This is the deliberate position from SPEC.md
  section 14 (no emergency-call code in this component) and it is listed as a
  risk in NOTES.md.
* Cell broadcast configuration (89/90): the stock parses the framework's list
  into `AT+CSCB`; activation (91) is implemented, the list itself is not, so the
  framework's channel list does not reach the modem.
