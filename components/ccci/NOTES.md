# State of the CCCI replacements

What is open in this component, what is not, and what to do if a phone
misbehaves with it. The evidence behind each claim is in `SPEC.md`, and the
modem-boot investigation of this branch is in `NOTES-mdboot.md`; the
emulated-kernel answers those runs depend on are audited in
`AUDIT-mdboot.md`. **Nothing here has been run on a phone.** The tests prove
equivalence against the stock binaries under emulation, nothing more.

## Per blob

| stock file | state | notes |
|---|---|---|
| `bin/ccci_mdinit` | **replaced** | Boot sequence, monitor message dispatcher, status properties, reset/stop/flight-mode paths, time server, mdlog boot data. Deliberate departures are listed in `SPEC.md` "Deliberate differences"; the two this branch changed are the initial time zone (sent as `0`, not the epoch) and the discarded `-ENOTTY` answer of the mdlog request. Not reproduced: `libmtk_drvb` devinfo check, the 2 s `check_to_restart_md` timer, the mdlog config-file write, the `GET/SET_MD_SBP_CFG` push. |
| `bin/ccci_fsd` | **replaced** | ECCCI transport only (this kernel has no `mmap` path), NVRAM tree with a per-partition root, symlink refusal, OTP/eFuse operations refused. Start-up order corrected in this branch: open the port, then wait for the status to leave `init`. Second round: the modem's item access (0x1022, 905 of the 1066 requests a boot makes) is implemented, the `W:` (DSP image) and `V:` (common tree) drives added, and `find` skips directories as the blob does. |
| `bin/gsm0710muxd` | **replaced** | One `select()` loop instead of per-role threads; basic-mode framing; the unused `-m advanced` path is not implemented. |
| `bin/muxreport` | **replaced** | Property/`ctl.start` notification only. |
| `bin/md_ctrl` | **replaced** | Modem on/off control daemon. |
| `lib/libccci_util.so` | **partly replaced** | Config and log helpers; the pmsg log backend is not implemented, so `emdlogger1`, which binds this library, is *not* replaced and stays closed (see below). |
| `bin/emdlogger1` | **delete** (with the open `ccci_mdinit` installed) | The modem log daemon needs the `libccci_util` pmsg backend and the `mdlog` protocol, so it is not reimplemented. It is now never started by default: the open `ccci_mdinit` gates every `emdlogger1` start/stop on `persist.mtkoss.mdlog` (only `1` enables; unset means off — SPEC.md "Modem logging gate"), and its rc block is `disabled`+`oneshot`, so nothing else starts it (no rc trigger, no other `ctl.start` anywhere in either tree). With the open mdinit in the image the file can be left out; setting the property to `1` on an image without the file only makes init log one exec failure per start attempt. Tests: `tests/ccci_mdinit/run.sh` cases 21-24 (default off) and the differential cases (enabled, identical to stock). |
| `lib/libmtk_drvb.so`, `lib/libaed.so`, `lib/libnvram.so` | out of scope | `ccci_mdinit` links them as the stock one does (`libnvram` has its own open replacement, the `nvram` component). |

## Build

```sh
MTKOSS_COMPONENTS += ccci nvram          # in the device configuration
```

`components/ccci/component.mk` installs the six modules over the stock paths in
`/system/bin` and `/system/lib`, so the phone's existing init rc files start
the replacements unchanged; nothing else has to be enabled. The stock
`muxreport` binary is needed at build time for the port-name table
(`MTKOSS_ccci_MUXREPORT`, see `README.md`). Per-phone values come from
`/vendor/etc/mtkoss/ccci.conf`; keys and defaults are in `CONFIG.md`.

## Tests

```sh
export MTKOSS_TREE=/path/to/android-11-tree MTKOSS_OUT=/path/to/tree/out \
       MTKOSS_SYSROOT=/path/to/phone-root MTKOSS_PLATFORM=mt6737t \
       MTKOSS_KERNEL_SRC=/path/to/kernel-a64
source tools/emu/env.sh
components/ccci/tests/run.sh /tmp/ccci-tests
```

Every suite runs the stock binary and the replacement on the same scripted
input and fails on a single byte of difference. Cases added by this branch:

* `tests/ccci_fsd` case `start-up order`: the status file stays at `init`
  while the daemon starts, and both daemons must have opened `/dev/ccci_fs`
  before it advances; the old replacement never opened it and fails this case.
* `tests/ccci_mdinit` case `20-fresh-boot`: with no stored time zone the modem
  must be told `0` (`kern ipc timezone tz=0`); the old replacement sent the
  epoch and fails this case.
* `tests/ccci_mdinit` also journals every request the emulated kernel refuses
  and fails if the replacement relies on one besides `0x4040432f`, the request
  the stock blob sends and this kernel does not implement either.

## First boot with this build

Order of risk, highest first:

1. **Timing.** The emulated world has no time in it (`AUDIT-mdboot.md` §4).
   The daemon must be running and have its port open before `ccci_mdinit`
   starts the modem (about 2 s on the reference boot, from the two kernel log
   lines). `init.modem.rc` starts `ccci_fsd` before `ccci_mdinit`; if a phone's
   rc does not, the open retries 600 x 10 ms (6 s) and then the daemon exits
   the way the stock one does, so the modem gets no file service for that boot
   — check the rc order first if the modem does not come up.
2. **The modem boot itself.** The fix is reasoned from the two logs, the two
   traces and the kernel source, not from a phone (`NOTES-mdboot.md` §2.3, §7,
   §8). A first boot should be watched for `port ccci_fs open ... by ccci_fsd`
   **before** `ccci_init` starts the modem, `control message 0x0,0x0` (the
   modem's `MD_NORMAL_BOOT`) and `MD state 2, 3`. Without them the modem is
   still not being served; with them the next thing to check is that the daemon
   keeps answering the modem's item requests (0x1022) — a stock-format trace of
   the daemon shows one `open`/`fstat`/`lseek`/`read`/`close` of an NVRAM file
   per request and no `Unknow File Op ID` line.
3. **NVRAM writes.** `ccci_fsd` performs the modem's file requests inside the
   NVRAM trees; the tests compare every write against the stock daemon, and the
   daemon refuses symlinks and every OTP/eFuse operation. It still writes where
   the modem tells it to.
4. **Properties.** The status property strings and their order are compared
   against the blob (`SPEC.md` section 7); `init.ct07.rc` gates `gsm0710muxd`
   on `mtk.md1.status=ready`.
5. **`gsm0710muxd`, `muxreport`, `md_ctrl`, `libccci_util`.** Unchanged by this
   branch.

## Going back to the stock blobs

The replacements are plain files at the stock paths. Keep the originals out of
the build:

* drop `ccci` (and, if only this path is suspect, `nvram`) from
  `MTKOSS_COMPONENTS` and rebuild the image — the component then installs
  nothing and the stock files stay where they are;
* or, on a device with a writable `/system`, copy the stock
  `ccci_mdinit`/`ccci_fsd` back over the installed ones and reboot. The two
  daemons keep no state of their own: `ccci_mdinit`'s settings live in
  `/data/ccci_cfg/settings` and `ccci_fsd`'s handles are per-process, so the
  stock binaries read the same files the replacements wrote. The one file to
  look at is `/data/ccci_cfg/timezone`: the stock daemon writes the AP time
  into it and then sends it back as a "time zone", so a value written by the
  replacement is the same kind of value the stock daemon would have written.
* removing the replacements does not undo an NVRAM write the modem asked for;
  if the modem's own data is suspect, restore that partition from the backup
  taken before the first boot, not from a rebuild.
