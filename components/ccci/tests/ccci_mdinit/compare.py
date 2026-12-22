#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Compare two ccciworld journals from tests/ccci_mdinit.

Only the events that form the daemon's contract are compared:
  * property writes                       pset <name>="<value>"
  * ioctls on the CCCI devices            ioctl <dev> req=0x... in=... -> out=...
  * opens/closes/writes of /dev/ccci*     open|write|close
  * the modem images it probes            access /etc/firmware/...
  * the boot node                         open|write /sys/kernel/ccci/boot
Everything else the journal records (property reads, auxiliary sysfs reads,
stat/access noise, virtual sleeps, file descriptor numbers) is dropped: the
two implementations are allowed to differ there and the harness must not
pretend otherwise.

Usage: compare.py <stock.journal> <ours.journal> [mode] [options]

Modes:
  (none)         the whole journal, from the first contract event
  --dispatcher   only what follows the boot node write: the message dispatcher.
                 Every case is also compared this way, because that is the part
                 of the daemon the replacement is responsible for.

Options:
  --stock-binary=FILE
      image types the kernel of this platform knows and the stock binary has no
      name for are left out of our journal, if the probe found nothing: the
      replacement takes the list from the kernel's table, which grew after 3.18.
      How many probes were left out is printed.
  --stock-exits-at-aee
      the stock journal ends at its aee_system_exception call (the Android 7
      daemon exits there); ours must be identical up to and including it.

The boot-time sim-slot set-up (GET_CFG_SETTING, SIM_SWITCH_TYPE,
STORE_SIM_MODE, UPDATE_SIM_SLOT_CFG) and the recovery GET_MD_TYPE are compared
like everything else; the old --skip-sim-ioctls option is gone. aee events are
kept because the replacement makes the same nvram-timeout call. See AUDIT.md.
  --die-at-secdrv
      legacy prefix mode for a scenario without a devinfo node: the stock blob
      stops at MediaTek's devinfo/security check (libmtk_drvb), which the
      replacement does not implement.
"""
import re
import sys

FD = re.compile(r'\bfd=\d+')
ARROW = re.compile(r'-> \d+')

KEEP_IOCTL = re.compile(r'^ioctl /dev/ccci')
KEEP_DEV = re.compile(r'^(open|close|read|write) /dev/ccci')
KEEP_BOOT = re.compile(r'^(open|write) /sys/kernel/ccci/boot')
KEEP_IMG = re.compile(r'^access /(custom/)?etc/firmware/')
KEEP_PROP = re.compile(r'^pset ')
KEEP_KERN = re.compile(r'^(kpush|kern|aee) ')

# Requests whose third argument is a *value* the kernel acts on, and requests
# whose third argument is a pointer the kernel never looks at. The pointer's
# number is a property of the process (two stack layouts), so only "NULL or not"
# is compared for those; the _IO requests that do act on the value are the two
# IPC time ones.
VALUE_ARG = ('0x00005004', '0x00005006')
ARG_RE = re.compile(r'(req=(0x[0-9a-f]+)) arg=0x([0-9a-f]+)')


def normalise_arg(line):
    m = ARG_RE.search(line)
    if not m:
        return line
    req = m.group(2)
    val = m.group(3)
    if req in VALUE_ARG:
        return line[:m.start()] + '%s arg=VALUE' % m.group(1) + line[m.end():]
    return line[:m.start()] + '%s arg=%s' % (
        m.group(1), 'NULL' if int(val, 16) == 0 else 'PTR') + line[m.end():]


def contract_lines(path, after_boot_node=False):
    """Contract events of one journal.

    The file descriptor number is a property of the process, not of the
    contract (the two daemons open different numbers of files first), so it is
    normalised away. With after_boot_node only what follows the boot node write
    is returned: that is the message dispatcher, and the boot-time CCCI setup
    (sim-slot and mdlog ioctls) is documented as not implemented.
    """
    out = []
    started = not after_boot_node
    for raw in open(path, errors='replace'):
        line = raw.rstrip('\n')
        # the time the modem is told is not compared: the stock blob calls
        # gettimeofday with a NULL tv (0x9f9c, 0xa064) and passes the untouched
        # stack word instead of a time, so its value is not reproducible.
        line = re.sub(r'^kern ipc .* tz=\d+', 'kern ipc tz=T', line)
        line = normalise_arg(line)
        if after_boot_node and re.match(r'^write /sys/kernel/ccci/boot ', line):
            started = True
            continue
        if not started:
            continue
        if line.startswith('ioctl'):
            line = ARROW.sub('-> ret', FD.sub('fd=N', line))
        elif line.startswith('open'):
            line = ARROW.sub('-> fd', FD.sub('fd=N', line))
        else:
            line = FD.sub('fd=N', line)
        if KEEP_IOCTL.match(line) or KEEP_DEV.match(line) or \
                KEEP_BOOT.match(line) or KEEP_IMG.match(line) or \
                KEEP_PROP.match(line) or KEEP_KERN.match(line):
            out.append(line)
    # The time-sync port is driven by a thread of its own, so where its calls
    # fall between the main thread's is not a contract (the stock blob's own
    # interleaving moves from run to run). Its sequence is compared as a group.
    def is_ipc(l):
        return '/dev/ccci_ipc_5' in l or l.startswith('kern ipc')

    main = [l for l in out if not is_ipc(l)]
    ipc = [l for l in out if is_ipc(l)]
    # the dispatcher comparison is about monitor messages only; the time-sync
    # thread is a separate concern and its placement moves with the scheduler
    if after_boot_node:
        return main
    if ipc:
        main.append('-- time-sync port (thread order, compared as a group)')
        main.extend(ipc)
    return main


def exit_status(path):
    for raw in open(path, errors='replace'):
        if raw.startswith('end '):
            return 'scenario-end ' + raw.split()[2] if len(raw.split()) > 2 else 'end'
    return 'process-return'


def opens_devinfo(path):
    for raw in open(path, errors='replace'):
        if raw.startswith('open /sys/bus/platform/drivers/dev_info/dev_info'):
            return True
    return False


IMG_PROBE = re.compile(r'^access /(?:custom/)?etc/firmware/(modem_\d_\w+_n\.img) mode=0 -> errno:2$')


def drop_newer_images(lines, binary):
    """Our journal without failed probes of images the stock binary cannot name."""
    names = open(binary, 'rb').read()
    kept = [l for l in lines
            if not (IMG_PROBE.match(l) and
                    IMG_PROBE.match(l).group(1).encode() not in names)]
    return kept, len(lines) - len(kept)


def compare(stock, ours, die_at_secdrv, dispatcher=False, binary=None, exits_at_aee=False):
    a = contract_lines(stock, dispatcher)
    b = contract_lines(ours, dispatcher)
    note = ''
    if binary:
        b, dropped = drop_newer_images(b, binary)
        if dropped:
            note = ' (and %d probes of image types only the kernel table has)' % dropped
    if exits_at_aee:
        if not a or not a[-1].startswith('aee '):
            return False, 'the stock journal does not end at its aee call'
        # the Android 6 daemon names the module "external.ccci_mdinit"
        b = [re.sub(r'^(aee \S+) external\.', r'\1 ', l) for l in b]
        if a != b[:len(a)]:
            return False, 'the journals differ before the aee call'
        return True, 'identical: %d contract events up to the aee call, where the stock exits%s' % (
            len(a), note)
    n = 0
    while n < len(a) and n < len(b) and a[n] == b[n]:
        n += 1
    if n == len(a) == len(b):
        return True, 'identical: %d contract events%s%s' % (
            n, ' after the boot node' if dispatcher else '', note)
    if die_at_secdrv and n < len(b) and \
            re.match(r'^open /sys/kernel/ccci/boot', b[n]):
        stock_devinfo = n == len(a) and opens_devinfo(stock)
        if n < len(a):
            stock_devinfo = bool(re.match(
                r'^open /sys/bus/platform/drivers/dev_info/dev_info', a[n]))
        if stock_devinfo:
            return True, ('common prefix of %d contract events, then the stock '
                          'blob enters libmtk_drvb devinfo and the replacement '
                          'goes on to the boot node (documented in spec section '
                          '7, not implemented)' % n)
    msg = ['first difference at contract event %d' % n]
    for i in range(max(0, n - 2), min(len(a), n + 2)):
        msg.append('  stock: %s' % a[i])
        msg.append('  ours : %s' % (b[i] if i < len(b) else '(end of journal)'))
    return False, '\n'.join(msg)


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    die = '--die-at-secdrv' in sys.argv
    dispatcher = '--dispatcher' in sys.argv
    binary = None
    for a in sys.argv[1:]:
        if a.startswith('--stock-binary='):
            binary = a.split('=', 1)[1]
    ok, why = compare(args[0], args[1], die, dispatcher, binary,
                      '--stock-exits-at-aee' in sys.argv)
    print(why)
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
