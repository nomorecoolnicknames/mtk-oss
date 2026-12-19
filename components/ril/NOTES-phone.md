# What the phone recordings show, and what changed because of them

Two recordings of the same CT07, same place, minutes apart: one with the open
`mtk-ril.so` (`open`), one with the stock MediaTek library (`stock`).  Neither
run had a card in either slot and neither phone had a network registration.
Each recording is

* `trace` - `strace -f -tt -x -s 4096 -e trace=openat,read,write,close,ioctl`
  of `rild` from boot for about three minutes, i.e. every byte the RIL wrote to
  and read from the modem multiplexer;
* `radio.txt` - the framework's radio log;
* `ril-main.txt` - the rild and RILJ lines of the main log;
* `status.txt` - the operator names the UI showed.

The recordings contain cell and SIM data, so they stay outside this repository
and nothing below quotes a value from them.  Command names, reply field counts
and function addresses are what this note is made of.

## 1. Reading a recording

`tools/at-trace.py` turns a trace into AT transcripts:

    components/ril/tools/at-trace.py all --stock STOCK_TRACE --open OPEN_TRACE -o OUT
    components/ril/tools/at-trace.py transcript TRACE -o OUT [--side NAME]

The multiplexer gives each channel its own pty, and the node name in the trace
says which SIM instance and which channel a descriptor is, so the traffic can
be split without guesswork:

| node                     | transcript       | who uses it                          |
| ------------------------ | ---------------- | ------------------------------------ |
| `/dev/radio/pttynoti`    | `sim1/noti`      | URCs, start-up list, card queries    |
| `/dev/radio/pttycmd1..4` | `sim1/cmd1..4`   | requests, registration, operator     |
| `/dev/radio/atci1`       | `sim1/atci`      | AT command interface (unused)        |
| `/dev/radio/ptty2noti`   | `sim2/noti`      | the same, second SIM instance        |
| `/dev/radio/ptty2cmd1..4`| `sim2/cmd1..4`   |                                      |
| `/dev/radio/atci2`       | `sim2/atci`      |                                      |

Writes are split on CR, each write is paired with the lines that answer it, and
a line that arrives with no command outstanding is marked `URC`.  Timestamps
are the trace's own, relative to the first AT byte.  `all` also writes
`diff-commands.txt`: the start-up order (first use of each command per
channel), the whole command stream side by side, and a count table per channel
and command.  It exits 1 when the streams differ, so it can be used as a check
before looking at anything by hand.

The recorded start-up streams are 40-70 commands per channel; the whole
recording is a few hundred commands per side, most of them the framework's
repeated polling.

## 2. Start-up: where the commands actually come from

The stock library's own start-up lists are short.  On the command channel
(`sim1/cmd3`) they are

    AT+ES3G? AT+ES3G? AT+CFUN? AT+CFUN? AT+CFUN? AT+EFUN=0 AT+CFUN?

and on the notification channel (`sim1/noti`) the long list of `ATE0Q0V1`,
`ATS0=0`, `AT+CMEE=1`, ... , `AT+ECUSD?` that the replacement also sends.

Everything else the recording shows on `sim1/cmd3` after that list -
`AT+CPIN?`, `AT+ICCID?`, `AT+CSMS=1`, `AT+CNMI=1,2,2,1,1`,
`AT+CPMS="SM", "SM", "SM"` - is **not** in a list.  The blob sends it from two
exported hooks that the daemon side (`libril.so`, the phone's `librilmtk`)
looks up with `dlsym` and calls during start-up:

| hook              | address    | what it sends                                        |
| ----------------- | ---------- | ---------------------------------------------------- |
| `onSmsReady`      | `0x2e589`  | 3006 indication, `AT+CSMS=1`, `AT+CNMI=1,2,2,1,1`, `AT+CPMS="SM", "SM", "SM"` |
| `bootupGetIccid`  | `0x32699`  | `AT+ICCID?` (prefix `+ICCID:`)                       |

Neither function has a caller inside the blob; both are global dynamic
symbols, which is why `readelf --dyn-syms` is where to find them.  In the
emulated run (tests/scripts/cases.txt, cases `-1 onSmsReady` and
`-1 bootupGetIccid`) the stock sends them on the notification channel
(`pttynoti`, `ptty2noti`); the phone recording has the SMS commands on
`sim1/cmd3` instead, so the channel there came from the calling thread's
channel context inside the daemon side, which `mtk-ril.so` does not see.

The replacement now has the same two exports and the same commands in them,
and its start-up lists no longer carry those commands.  What it deliberately
does **not** do is write the ICCID into `ril.iccid.sim1`/`ril.iccid.sim2` the
way `bootupGetIccid` does: that is the card's identity data, so the answer is
read and dropped.

Other start-up differences that are gone:

* `AT+ESIMS` (stock) against `AT+ESIMS?` (replacement): the blob has both
  strings; the replacement now sends `AT+ESIMS?`, which is what the emulated
  stock does, and the phone has `AT+ESIMS` on `sim1/noti` only.
* `AT+CEPPI=?` is in the replacement's notification list (it comes from the
  blob's `imsInit`, `0x19330`); the phone's stock sent it nowhere.  It is
  harmless in the emulated run, which compares command for command, so it
  stays until there is evidence for one of the two.
* `AT+CSRA?` is only sent when `AT+ECSRA?` was answered, as in the blob.

## 3. Registration, operator and signal strength

The recording's replies, with the values replaced by their shape:

    +COPS: 0                                            (mode only, no fields)
    +EOPS: 0,2,"<numeric>",0                            (4 fields)
    +CREG: 3,<stat>,"<lac>","<cid>",<act>,<cause>,<reject>
    +CGREG: 3,<stat>,"<lac>","<cid>",<act>
    +ECSQ: <9 fields>, last three of them optional
    +ECELL: 0                                           (no cells)
    +CPIN? answered with +CME ERROR: 10                 (no card)

What the two sides did with them (see section 5 for the count table this round
started from):

* `OPERATOR`: stock asks `AT+COPS?`; when the reply has only the mode it asks
  `AT+EOPS?` and answers **one** string, the numeric it found there.  With a
  `+COPS: <mode>,2,"<oper>"` reply it answers three strings
  (`{long, short, numeric}`), and with an `AT+EOPS?` error three empty
  strings.  `mode > 4`, `mode == 2` and `format != 2` are errors.  All of
  that is in `requestOperator` (`0x26d20`), and the recorded
  `+COPS: 0` + `+EOPS: 0,2,...` pair is now a fixture for the second slot.
  The operator *names* the framework logged do not come from this library: it
  answered the numeric alone, and `getname()` (`_Z7getnamei`, with its operator
  table) lives in the daemon side's `libril.so`.
* `VOICE_REGISTRATION_STATE`: `convertRegState` (`0x265d8`) maps the modem's
  state to the framework's, and the recorded state `0` becomes 10 -
  `NOT_REG_MT_NOT_SEARCHING_OP_EM`, the "emergency calls only" value the stock
  run showed.  The cell fields are only parsed when the converted state is 1
  or 5 (`(stat & ~4) == 1`); otherwise the answer is four strings.  The
  recorded reply has a location in it anyway, which is the interesting case:
  the stock ignores it.
* `RIL_UNSOL_RESTRICTED_STATE_CHANGED` (1023): both registration handlers
  update the slot's restricted state after answering - the voice handler
  clears the three CS bits when the modem reports a cell and sets
  `CS_EMERGENCY` when it does not (`0x29d90`-`0x29daa`), the data handler does
  the same with `PS_ALL` (`0x2998c`-`0x299ac`) - and the indication goes out
  when the value changes.  The emulated stock sends both indications for the
  recorded reply shapes (payload 2, then 0x12); the phone's radio log has no
  line for it either way, so the emulated comparison is where this is pinned.
* `SIGNAL_STRENGTH`: the answer is 64 bytes built by `getSingnalStrength`
  (`0x26774`); the recorded nine-field `+ECSQ` line is what the phone
  answered, and the fixture for the second slot uses that field count.
* `DATA_REGISTRATION_STATE`: `requestGprsRegistrationState` (`0x295d0`)
  answers six strings, and asks `AT+PSBEARER?` only when the modem reported a
  cell (`0x2985e`).  The phone recording has no `AT+PSBEARER?` at all, which
  is the same condition seen from the other side: it never registered.

## 4. A slot without a card

The recording's card query fails (`+CME ERROR: 10`) in both slots.  What the
stock library then does, and what the replacement now does:

* `GET_SIM_STATUS` sends `AT+CPIN?` and nothing else.  No `AT+ETESTSIM?`, no
  `AT+CRSM`, no `AT+CLCK`, no `AT+EPINC`, no `AT+ESIMAPP`.
* Registration and operator polling continues on `sim1/cmd1`.
* `AT+CPIN?` keeps being asked while the slot is polled, and a radio power on
  that finds no card does not follow it with `AT+EPINC`.

Before this round the replacement sent the whole card-loading sequence on
every `GET_SIM_STATUS` (12 times in the recording per slot: `AT+ETESTSIM?`,
`AT+CRSM=192,12032,...`, `AT+CLCK="SC",2`, `AT+CLCK="FD",2`, `AT+EPINC`,
`AT+ESIMAPP=0, 0`), asked `AT+CLCK` and `AT+CRSM` while the card was absent,
and kept asking `AT+CPIN?` on `sim1/cmd3` (14 times) where the stock asks it
on the notification channel.

## 5. The count table this round started from

`tools/at-trace.py all` prints a per-channel command count table.  The
deltas that mattered, before and after.  The last column is what the
replacement does against the same replies in the emulated run - there is no
second phone recording, so it is a statement about the code, not about the
phone:

| channel     | command         | stock | open before | replacement now |
| ----------- | --------------- | ----- | ----------- | -------- |
| sim1/cmd1   | `AT+EOPS?`      | 6     | 0           | same as stock (emulated run compares each command) |
| sim1/cmd1   | `AT+PSBEARER?`  | 0     | 4           | 0 without a cell, asked with one |
| sim1/cmd1   | `AT+COPS?`      | 12    | 14          | same |
| sim1/cmd3   | `AT+CPIN?`      | 1     | 14          | 1 |
| sim1/cmd3   | `AT+CRSM`       | 0     | 12          | 0 while the card is absent |
| sim1/cmd3   | `AT+CLCK`       | 0     | 24          | 0 while the card is absent |
| sim1/cmd3   | `AT+EPINC`      | 0     | 14          | 0 while the card is absent |
| sim1/cmd3   | `AT+ESIMAPP`    | 0     | 12          | 0 while the card is absent |
| sim1/cmd3   | `AT+ETESTSIM?`  | 0     | 12          | 0 while the card is absent |
| sim1/cmd3   | `AT+CSCB?`      | 40    | 0           | 1 per broadcast-config request, as stock |
| sim1/cmd3   | `AT+CSMS`/`CNMI`/`CPMS` | 1 | 0        | 1, from `onSmsReady` |
| sim1/noti   | `AT+CEPPI=?`    | 0     | 1           | 1, unresolved (section 2) |
| sim1/noti   | `AT+CSRA?`      | 0     | 1           | only after `AT+ECSRA?` succeeds |
| sim1/cmd1   | `AT+CTMCALL`    | 1     | 0           | sent by `RIL_REQUEST_SET_TTY_MODE` (`requestSetTTYMode`, `0x37090`), not by the screen-state list |
| sim1/cmd1   | `AT+CIREG?`     | 1     | 0           | not implemented (IMS registration; left to the IMS stack) |

## 6. Tests that carry the recording

`tests/scripts/modem.at` answers the second slot with the recorded shapes
(operator query without fields plus `AT+EOPS?`, registration state 0 with a
location, the nine-field `+ECSQ`, `+ECELL: 0`, `+CME ERROR: 10` for the card
query), all with synthetic values; the first slot keeps the card-present,
registered replies.  Both SIM instances therefore run through the same
differential comparison, and `tests/run.sh` fails on any difference in AT
traffic, in the answered parcel or in the unsolicited set.

## 7. What is not settled

* Why the phone's stock sent the SMS commands on `sim1/cmd3` and the emulated
  stock on `pttynoti`: the channel comes from the caller's channel context in
  the daemon side, which a vendor RIL cannot read.  Our hook uses the slot's
  notification channel.  Both are one-off commands; nothing in the framework
  depends on which command channel carries them.
* `AT+ESIMS` against `AT+ESIMS?`: both strings exist in the blob, the phone
  used the bare form on the notification channel, the emulated stock uses the
  question-mark form.  The replacement sends the question-mark form.
* `AT+CEPPI=?` (from `imsInit`, `0x19330`): the emulated stock sends it, the
  phone's did not.  Left in, because the emulated comparison is the only place
  where the two libraries can be compared byte for byte.
* The reply to `AT+PSBEARER?` maps to the data registration answer's radio
  technology through a table at `0x298de` that is not decoded; a modem that
  answers `OK` alone leaves the `+CGREG` value in place, which is all the
  recording shows.  A registered modem would be needed to settle it.
* The `+ECELL` cell-info answer is a failure in both recordings and in both
  libraries (`GET_CELL_INFO_LIST` returns `GENERIC_FAILURE` in `radio.txt` on
  both sides).  The recorded reply shape is in the fixtures as a "no cells"
  answer, not as a working one.
* Nothing here was run on a phone.
