#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Extract the NVRAM record table, default records, feature switches and
exported default blobs from the stock libcustom_nvram.so into C files.

This is a *data* extraction at build or test time; the repository stores no
vendor bytes.  TCFG_FILE tables and their default byte arrays are constants,
not code.  The struct layout comes from MTK's own header (CFG_file_public.h),
also used by include/nvram_records.h:

    typedef struct {
        char  cFileName[70];    // 0x00
        char  cFileVer[4];      // 0x46
        int   i4RecSize;        // 0x4c
        int   i4RecNum;         // 0x50
        FILE_DEFAULT_TYPE stDefualType;   // 0x54
        char *pDefualtVaule;              // 0x58
        int   bDataProcessingType;        // 0x5c
        pfConvertFunc NVM_DataConvertFunc; // 0x60
    } TCFG_FILE;                /* 0x64 = 100 bytes */

Every value comes from the blob itself -- its symbol table, its relocation
records or a disassembly of its own functions -- never from a hardcoded
address, so the same tool serves any phone's libcustom_nvram.so.  A blob
whose shape the tool does not understand fails loudly instead of emitting
plausible-looking wrong data.

usage: nvram-extract-defaults.py <stock libcustom_nvram.so> <outdir>
writes <outdir>/records.c and <outdir>/extra_defaults.c

The build passes the stock library named by MTKOSS_nvram_STOCK_LIB in
BoardConfig.mk (components/nvram/CONFIG.md).
"""
import os
import sys

from mtkoss_elf import ELFFile
from mtkoss_thumb import (ARM_OP_IMM, ARM_OP_MEM, ARM_OP_REG, ARM_REG_PC,
                          ThumbDecoder)

DEF_TYPES = {0: 'MULTIPLE_DEFUALT_REC', 1: 'SIGNLE_DEFUALT_REC',
             2: 'DEFAULT_ZERO', 3: 'DEFAULT_FF'}
SHT_NOBITS = 'SHT_NOBITS'

# TCFG_FILE entry size (MTK CFG_file_public.h) and the {name[128], lid}
# record-caller entry size; both verified against the symbol sizes.
TCFG_FILE_SIZE = 100
RECORD_CALLER_SIZE = 132


class Blob:
    def __init__(self, path):
        self.path = path
        self.f = open(path, 'rb')
        self.elf = ELFFile(self.f)
        self.secs = []
        for s in self.elf.iter_sections():
            if s['sh_addr'] and s['sh_size']:
                self.secs.append((s['sh_addr'], s['sh_addr'] + s['sh_size'],
                                  s.name, s['sh_offset'], s['sh_type']))
        self.syms = {}
        self.symtype = {}
        for sec in self.elf.iter_sections():
            if sec['sh_type'] not in ('SHT_SYMTAB', 'SHT_DYNSYM'):
                continue
            for sym in sec.iter_symbols():
                if sym.name and sym['st_size']:
                    self.syms.setdefault(sym.name, (sym['st_value'], sym['st_size']))
                    self.symtype[sym.name] = sym['st_info']['type']
        self.rel = {}
        for sec in self.elf.iter_sections():
            if sec['sh_type'] in ('SHT_REL', 'SHT_RELA') and sec['sh_link']:
                ds = self.elf.get_section(sec['sh_link'])
                for r in sec.iter_relocations():
                    a = r['r_offset']
                    sym = ds.get_symbol(r['r_info_sym']) if r['r_info_sym'] else None
                    self.rel[a] = (sym.name if sym else None, self.u32(a) or 0)

    def fail(self, msg):
        sys.exit('nvram-extract-defaults: %s: %s' % (self.path, msg))

    def sym(self, name):
        if name not in self.syms:
            self.fail('no symbol %s (stripped blob? this tool needs the '
                      'symbol table)' % name)
        return self.syms[name]

    def sym_int(self, name):
        a, _ = self.sym(name)
        v = self.u32(a)
        if v is None:
            self.fail('cannot read int symbol %s at 0x%x' % (name, a))
        return v

    def sec_for(self, addr):
        for s in self.secs:
            if s[0] <= addr < s[1]:
                return s

    def read(self, addr, n):
        s = self.sec_for(addr)
        if s is None:
            return b''
        if s[4] == SHT_NOBITS:
            return b'\0' * n
        self.f.seek(s[3] + (addr - s[0]))
        return self.f.read(min(n, s[1] - addr))

    def u32(self, addr):
        d = self.read(addr, 4)
        return int.from_bytes(d, 'little') if len(d) == 4 else None

    def cstr(self, addr, n=70):
        return self.read(addr, n).split(b'\0')[0].decode('ascii')


def c_array(name, data):
    out = ['const unsigned char %s[%d] = {' % (name, len(data))]
    for i in range(0, len(data), 12):
        out.append('    ' + ' '.join('0x%02x,' % c for c in data[i:i + 12]))
    out.append('};')
    return '\n'.join(out)


def extract_bt_defaults(b):
    """chip id -> address of the 64-byte BT radio default record.

    Static extraction from the blob's own nvram_bt_default_value(): the
    function compares the combo chip id against constants and each match
    loads the record address from its literal pool (ldr <reg>, [pc, #off]
    followed by add <reg>, pc).  PC semantics used here were verified
    against dynamic measurement (calling the stock function under qemu with
    a property shim, both blobs, all chip ids -- see components/nvram/
    NOTES.md): a literal load reads Align(PC, 4), the 16-bit high-register
    add reads the raw instruction address + 4, a 32-bit add.w reads
    Align(PC, 4).
    """
    a, size = b.sym('nvram_bt_default_value')
    if b.symtype.get('nvram_bt_default_value') != 'STT_FUNC':
        b.fail('nvram_bt_default_value is not a function')
    code = b.read(a & ~1, size)
    if len(code) != size:
        b.fail('cannot read nvram_bt_default_value at 0x%x' % a)
    ins = list(ThumbDecoder(skipdata=True).disasm(code, a & ~1))

    # The chip id register: the most common first operand of cmp.
    from collections import Counter
    cnt = Counter()
    for i in ins:
        if i.mnemonic.startswith('cmp') and len(i.operands) >= 2 \
                and i.operands[0].type == ARM_OP_REG:
            cnt[i.operands[0].reg] += 1
    if not cnt:
        b.fail('nvram_bt_default_value: no cmp instructions found')
    chip_reg = cnt.most_common(1)[0][0]

    # Pass 1: chip constant -> case handler address.  A beq target is the
    # handler for that constant; a bne means the handler falls through.
    movw = {}
    cases = {}
    for idx, i in enumerate(ins):
        if i.mnemonic == 'movw' and len(i.operands) == 2 \
                and i.operands[0].type == ARM_OP_REG and i.operands[1].type == ARM_OP_IMM:
            movw[i.operands[0].reg] = i.operands[1].imm
        if not i.mnemonic.startswith('cmp') or len(i.operands) < 2:
            continue
        if i.operands[0].type != ARM_OP_REG or i.operands[0].reg != chip_reg:
            continue
        op1 = i.operands[1]
        if op1.type == ARM_OP_IMM:
            const = op1.imm
        elif op1.type == ARM_OP_REG and op1.reg in movw:
            const = movw[op1.reg]
        else:
            continue
        for j in range(idx + 1, min(idx + 4, len(ins))):
            br = ins[j]
            if not br.mnemonic.startswith('b') or br.mnemonic == '.byte':
                continue
            if br.mnemonic in ('beq', 'beq.w') and br.operands \
                    and br.operands[0].type == ARM_OP_IMM:
                cases.setdefault(const, br.operands[0].imm)
            elif br.mnemonic in ('bne', 'bne.w'):
                if j + 1 < len(ins):
                    cases.setdefault(const, ins[j + 1].address)
            break
    if not cases:
        b.fail('nvram_bt_default_value: no chip-id cases found (unexpected '
               'function shape)')

    # Pass 2: in each handler, the first literal load + add pc pair gives
    # the record address.
    starts = sorted(v for v in cases.values() if v is not None)
    result = {}
    for const, start in sorted(cases.items()):
        if start is None:
            continue
        nxt = min([s for s in starts if s > start], default=start + 0x200)
        seq = [i for i in ins if start <= i.address < min(nxt, start + 0x100)]
        base = None
        for k, i in enumerate(seq):
            if i.mnemonic not in ('ldr', 'ldr.w') or len(i.operands) < 2:
                continue
            mem = i.operands[1]
            if mem.type != ARM_OP_MEM or mem.mem.base != ARM_REG_PC:
                continue
            lit = b.u32(((i.address + 4) & ~3) + mem.mem.disp)
            if lit is None:
                continue
            dest = i.operands[0].reg
            for m in seq[k + 1:k + 4]:
                if not m.mnemonic.startswith('add') or not m.operands:
                    continue
                if m.operands[0].type != ARM_OP_REG or m.operands[0].reg != dest:
                    continue
                last = m.operands[-1]
                if last.type != ARM_OP_REG or last.reg != ARM_REG_PC:
                    continue
                pc = (m.address + 4) if m.size == 2 else ((m.address + 4) & ~3)
                base = (lit + pc) & 0xFFFFFFFF
                break
            if base is not None:
                break
        if base is None:
            b.fail('nvram_bt_default_value: no record pointer in the case '
                   'for chip 0x%x' % const)
        result[const] = base
    return result


def main():
    if len(sys.argv) != 3:
        sys.exit('usage: nvram-extract-defaults.py <stock libcustom_nvram.so> <outdir>')
    src, outdir = sys.argv[1], sys.argv[2]
    if not os.path.isfile(src):
        sys.exit('nvram-extract-defaults: %s not found '
                 '(set MTKOSS_nvram_STOCK_LIB in BoardConfig.mk)' % src)
    os.makedirs(outdir, exist_ok=True)
    dst = os.path.join(outdir, 'records.c')
    b = Blob(src)
    o = []
    o.append('/* Generated by tools/nvram-extract-defaults.py from the stock libcustom_nvram.so.')
    o.append(' * Do not edit: regenerate instead.')
    o.append(' *')
    o.append(' * Every value below was read out of the blob named on the command line:')
    o.append(' * symbol values, relocation targets and disassembly.  No address is')
    o.append(' * hardcoded in the generator, so another phone\'s blob regenerates')
    o.append(' * its own table.')
    o.append(' *')
    o.append(' * TCFG_FILE is the NVRAM record table.  cFileName is an absolute path with')
    o.append(' * /data/nvram as the mount point (init links /data/nvram -> /nvdata).')
    o.append(' * i4RecSize and i4RecNum are what every caller of NVM_GetFileDesc gets')
    o.append(' * back, so they are ABI: other blobs size their buffers from them.')
    o.append(' */')
    o.append('#include <stddef.h>')
    o.append('#include "nvram_records.h"')
    o.append('')
    o.append('struct bt_chip_default { int chip_id; const unsigned char *rec; };')
    o.append('')

    # Record tables: address and entry count both from symbols.
    tables = []
    for tab, cnt in (('g_akCFG_File', 'g_i4CFG_File_Count'),
                     ('g_akCFG_File_Custom', 'g_i4CFG_File_Custom_Count')):
        base, size = b.sym(tab)
        count = b.sym_int(cnt)
        if count <= 0 or size % count:
            b.fail('%s: size %d is not a multiple of count %d' % (tab, size, count))
        stride = size // count
        if stride != TCFG_FILE_SIZE:
            b.fail('%s: entry stride %d, expected %d (MTK CFG_file_public.h)'
                   % (tab, stride, TCFG_FILE_SIZE))
        tables.append((tab, base, count, stride))

    # Default-record blobs referenced by the tables' pointer fields.
    refs = []
    for tab, base, count, stride in tables:
        for i in range(count):
            for off in (0x58, 0x60):
                r = b.rel.get(base + i * stride + off)
                if r and r[0] and r[0] not in refs:
                    refs.append(r[0])
    blobs = []
    for nm in sorted(refs):
        if b.symtype.get(nm) == 'STT_FUNC':
            continue
        if nm in b.syms and b.syms[nm][1]:
            blobs.append(nm)
            o.append(c_array(nm, b.read(b.syms[nm][0], b.syms[nm][1])))
            o.append('')

    def entry(base):
        name = b.cstr(base)
        ver = b.read(base + 70, 4).split(b'\0')[0].decode('ascii')
        rec = b.u32(base + 0x4c)
        num = b.u32(base + 0x50)
        dt = b.u32(base + 0x54)
        dv = b.rel.get(base + 0x58)
        dpt = b.u32(base + 0x5c)
        cv = b.rel.get(base + 0x60)
        dvn = dv[0] if (dv and dv[0] in blobs) else 'NULL'
        cvn = cv[0] if (cv and cv[0]) else 'NULL'
        return ('    { "%s", "%s", %d, %d, %s, (char *)%s, %d, %s },'
                % (name, ver, rec, num, DEF_TYPES.get(dt, str(dt)), dvn, dpt, cvn))

    for tab, base, count, stride in tables:
        o.append('const TCFG_FILE %s[%d] = {' % (tab, count))
        o.extend(entry(base + i * stride) for i in range(count))
        o.append('};')
        o.append('')
    o.append('const int g_i4CFG_File_Count = %d;' % b.sym_int('g_i4CFG_File_Count'))
    o.append('const int g_i4CFG_File_Custom_Count = %d;'
             % b.sym_int('g_i4CFG_File_Custom_Count'))
    protect = b.sym_int('g_i4CFG_File_Protect_Count')
    if protect:
        b.fail('g_i4CFG_File_Protect_Count is %d; the protect table extraction '
               'is not implemented' % protect)
    o.append('const int g_i4CFG_File_Protect_Count = 0;')
    o.append('')

    # Frequently used LIDs, by name; values from the blob's own symbols.
    o.append('/* Frequently used LIDs, by name (values read from the blob\'s symbols). */')
    for n in ('iFileVerInfoLID', 'iFileBTAddrLID', 'iFileAuxADCLID', 'iFileOMADMUSBLID',
              'iFileWIFILID', 'iFileCustomWIFILID', 'iFilePRODUCT_INFOLID',
              'iCustomBeginLID', 'iNvRamFileMaxLID'):
        o.append('const int %s = %d;' % (n, b.sym_int(n)))
    o.append('')

    # Feature switches (data): measured values, not assumptions.
    o.append('/* Feature switches, measured in the stock blob. */')
    for n in ('nvram_check_exist_feature', 'nvram_read_back_feature',
              'nvram_misc_log_feature'):
        o.append('int %s = %d;' % (n, b.sym_int(n)))
    for n in ('nvram_check_exist_block_offset', 'nvram_misc_log_block_offset'):
        o.append('const int %s = %d;' % (n, b.sym_int(n)))
    maxlid = b.sym_int('iNvRamFileMaxLID')
    o.append('/* Per-LID "file exists" flags.  .bss in the stock blob, with no')
    o.append(' * size in the symbol table; libfile_op.so indexes it once per LID,')
    o.append(' * so one byte each.  Stock libcustom_nvram never touches it. */')
    o.append('unsigned char aCheckExistList[%d];   /* iNvRamFileMaxLID */' % maxlid)
    o.append('')

    # Name of the additional storage partition: the pointer and the string
    # it targets, both read out of the blob.
    a, _ = b.sym('nvram_new_partition_name')
    target = b.u32(a)
    if target:
        name = b.read(target, 256).split(b'\0')[0].decode('ascii')
    else:
        name = ''
    o.append('/* Name of the additional storage partition when it is in use;')
    o.append(' * the stock pointer targets the string %r. */' % name)
    o.append('static char nvram_new_partition_name_storage[] = "%s";' % name)
    o.append('char *nvram_new_partition_name = nvram_new_partition_name_storage;')
    o.append('const int g_new_nvram_lid_count = %d;' % b.sym_int('g_new_nvram_lid_count'))
    a, size = b.sym('g_new_nvram_lid')
    vals = [b.u32(a + 4 * i) for i in range(size // 4)]
    o.append('const int g_new_nvram_lid[] = { %s };'
             % ', '.join(str(v) if v < 256 else '0x%x' % v for v in vals))
    o.append('')

    # Set by libnvram_daemon_callback at start-up; NULL until then.
    o.append('/* Set by libnvram_daemon_callback at start-up; NULL until then. */')
    o.append('pfCallbackForDaemon callback_for_nvram_daemon;')
    o.append('')

    # Conversion table used by the data-version migration path.
    a, size = b.sym('aNvRamConvertFuncTable')
    n = size // 4
    o.append('/* Conversion table used by the data-version migration path.  %d'
             % n)
    o.append(' * four-byte slots, read out of the stock blob. */')
    o.append('const int aNvRamConvertFuncTable[%d] = {' % n)
    for i in range(0, n, 8):
        row = [b.u32(a + (i + j) * 4) for j in range(min(8, n - i))]
        o.append('    ' + ', '.join(str(v) for v in row) + ',')
    o.append('};')
    o.append('')

    # Counts and the {name[128], lid} lists, all from symbols.
    o.append('/* Counts for the lists below, from the blob\'s symbols:')
    o.append(' * aRecordCallerList = identity records, aPerformance /')
    o.append(' * aBackupToBinRegion = 132-byte {name[128], lid} entries. */')
    counts = {}
    for n in ('g_RecordCaller_Count', 'g_Check_File_Count',
              'g_Performance_File_Count', 'g_Backup_File_Count'):
        counts[n] = b.sym_int(n)
        o.append('const int %s = %d;' % (n, counts[n]))
    o.append('')
    o.append('typedef struct { char name[128]; int lid; } record_caller_t;')

    def table(symname, countname, label):
        a, size = b.sym(symname)
        count = counts[countname]
        if count == 0:
            return
        if size % count or size // count != RECORD_CALLER_SIZE:
            b.fail('%s: size %d is not %d entries of %d bytes'
                   % (symname, size, count, RECORD_CALLER_SIZE))
        o.append('/* %s */' % label)
        o.append('const record_caller_t %s[%d] = {' % (symname, count))
        for i in range(count):
            base = a + i * RECORD_CALLER_SIZE
            o.append('    { "%s", %d },' % (b.cstr(base, 128), b.u32(base + 128)))
        o.append('};')
        o.append('')

    # BT radio defaults: chip id -> 64-byte record, extracted statically
    # from the blob's own nvram_bt_default_value (see extract_bt_defaults).
    bt = extract_bt_defaults(b)
    o.append('/* 64-byte ap_nvram_btradio_struct defaults, one per combo chip id,')
    o.append(' * at the addresses the stock nvram_bt_default_value() copies from. */')
    names = {}
    for cid, va in sorted(bt.items()):
        if va not in names:
            names[va] = 'bt_default_%04x' % cid
            body = b.read(va, 64)
            if len(body) != 64:
                b.fail('BT default record at 0x%x is not readable' % va)
            o.append('static const unsigned char %s[64] = {' % names[va])
            for i in range(0, 64, 12):
                o.append('    ' + ' '.join('0x%02x,' % c for c in body[i:i + 12]))
            o.append('};')
    o.append('')
    o.append('const struct bt_chip_default g_bt_chip_defaults[] = {')
    for cid, va in sorted(bt.items()):
        o.append('    { 0x%04x, %s },' % (cid, names[va]))
    o.append('};')
    o.append('const int g_bt_chip_default_count = %d;' % len(bt))
    o.append('')

    table('aRecordCallerList', 'g_RecordCaller_Count',
          'MD record names whose data must never be edited')
    table('aPerformance', 'g_Performance_File_Count',
          'files taken out of the boot-time backup path')
    table('aBackupToBinRegion', 'g_Backup_File_Count',
          'files copied to the raw nvram partition')

    # Platform feature switches (functions).  In the stock blob each is a
    # 4-byte stub "movs r0, #N; bx lr"; the generator verifies that shape
    # and emits the function returning the measured constant, so a blob
    # whose switch does something else fails here instead of silently.
    o.append('/* Platform feature switches.  Each stock stub is 4 bytes:')
    o.append(' * "movs r0, #N; bx lr"; the constant below is the measured N.')
    o.append(' * The generator refuses any other stub shape. */')
    for n, sig in (('nvram_emmc_support', 'void'),
                   ('nvram_evdo_support', 'void'),
                   ('nvram_new_partition_support', 'void'),
                   ('nvram_md5_support', 'void'),
                   ('nvram_ecci_c2k_support', 'void'),
                   ('nvram_multi_storage_support', 'void* platform')):
        a, size = b.sym(n)
        if b.symtype.get(n) != 'STT_FUNC':
            b.fail('%s is not a function' % n)
        stub = b.read(a & ~1, 4)
        if size != 4 or len(stub) != 4 or stub[1] != 0x20 or stub[2:] != b'\x70\x47':
            b.fail('%s: stub is not "movs r0, #N; bx lr" (size %d, bytes %s)'
                   % (n, size, stub.hex()))
        if sig == 'void':
            o.append('int %s(void) {' % n)
        else:
            o.append('int %s(%s) {' % (n, sig))
            o.append('    (void)platform;')
        o.append('    return %d;' % stub[0])
        o.append('}')
    o.append('')

    open(dst, 'w').write('\n'.join(o) + '\n')
    print('wrote %s (%d default blobs, %d BT chip defaults)'
          % (dst, len(blobs), len(bt)))

    extra = [
        ('audio_hfp_param_custom_default', 'audio_hfp_param_custom_default'),
        ('speaker_monitor_par_default', 'speaker_monitor_par_default'),
        ('speech_ANC_custom_default', 'speech_ANC_custom_default'),
        ('stSIMConfigDefault', 'stSIMConfigDefault'),
    ]
    ex = []
    ex.append('/* Generated by tools/nvram-extract-defaults.py from the stock libcustom_nvram.so.')
    ex.append(' * Default records other stock libraries link to by name.  Do not edit. */')
    ex.append('')
    for name, _ in extra:
        if name not in b.syms:
            sys.exit('missing symbol %s in %s' % (name, src))
        addr, size = b.syms[name]
        body = b.read(addr, size)
        ex.append('const unsigned char %s[%d] __attribute__((aligned(4), visibility("default"))) = {'
                  % (name, len(body)))
        for i in range(0, len(body), 12):
            ex.append('    ' + ' '.join('0x%02x,' % c for c in body[i:i + 12]))
        ex.append('};')
        ex.append('')
    ex.append('/* Empty in the stock library too (g_i4CFG_File_Protect_Count is 0). */')
    ex.append('const unsigned char g_akCFG_File_Protect[4] __attribute__((aligned(4), visibility("default"))) = { 0 };')
    ex_path = os.path.join(outdir, 'extra_defaults.c')
    open(ex_path, 'w').write('\n'.join(ex) + '\n')
    print('wrote %s' % ex_path)


main()
