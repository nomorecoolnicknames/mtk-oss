# SPDX-License-Identifier: Apache-2.0
"""Minimal read-only ELF reader for the build-time extractors.

This provides the small slice of the pyelftools API that the extractors in
this directory use: sections by index and name, symbol tables, program
headers and REL/RELA relocations.  Only the Python standard library is used,
so the scripts also run in the plain Python 3.8 that the Android build image
ships.

Both 32-bit and 64-bit files, and little- and big-endian files, are read.
Field names and the string enum values ('SHT_SYMTAB', 'PT_LOAD',
'STB_GLOBAL', ...) follow pyelftools so the extractors need no other change.
"""

import struct
import zlib

# Same exception base name as pyelftools, so callers that catch ELFError keep
# working after switching the import.
class ELFError(Exception):
    pass


class ELFParseError(ELFError):
    pass


class ELFRelocationError(ELFError):
    pass


# ---------------------------------------------------------------------------
# Enum names.  Unknown values stay integers, like pyelftools does.

_EI_CLASS = {0: "ELFCLASSNONE", 1: "ELFCLASS32", 2: "ELFCLASS64"}
_EI_DATA = {0: "ELFDATANONE", 1: "ELFDATA2LSB", 2: "ELFDATA2MSB"}
_E_VERSION = {0: "EV_NONE", 1: "EV_CURRENT"}
_EI_OSABI = {
    0: "ELFOSABI_SYSV",
    1: "ELFOSABI_HPUX",
    2: "ELFOSABI_NETBSD",
    3: "ELFOSABI_LINUX",
    6: "ELFOSABI_SOLARIS",
    7: "ELFOSABI_AIX",
    8: "ELFOSABI_IRIX",
    9: "ELFOSABI_FREEBSD",
    10: "ELFOSABI_TRU64",
    12: "ELFOSABI_OPENBSD",
    64: "ELFOSABI_ARM_AEABI",
    97: "ELFOSABI_ARM",
    255: "ELFOSABI_STANDALONE",
}
_E_TYPE = {
    0: "ET_NONE",
    1: "ET_REL",
    2: "ET_EXEC",
    3: "ET_DYN",
    4: "ET_CORE",
    0xFF00: "ET_LOPROC",
    0xFFFF: "ET_HIPROC",
}
_E_MACHINE = {
    0: "EM_NONE",
    3: "EM_386",
    8: "EM_MIPS",
    20: "EM_PPC",
    21: "EM_PPC64",
    22: "EM_S390",
    40: "EM_ARM",
    62: "EM_X86_64",
    183: "EM_AARCH64",
    243: "EM_RISCV",
    247: "EM_BPF",
    258: "EM_LOONGARCH",
}

_SH_TYPE_BASE = {
    0: "SHT_NULL",
    1: "SHT_PROGBITS",
    2: "SHT_SYMTAB",
    3: "SHT_STRTAB",
    4: "SHT_RELA",
    5: "SHT_HASH",
    6: "SHT_DYNAMIC",
    7: "SHT_NOTE",
    8: "SHT_NOBITS",
    9: "SHT_REL",
    10: "SHT_SHLIB",
    11: "SHT_DYNSYM",
    14: "SHT_INIT_ARRAY",
    15: "SHT_FINI_ARRAY",
    16: "SHT_PREINIT_ARRAY",
    17: "SHT_GROUP",
    18: "SHT_SYMTAB_SHNDX",
    19: "SHT_RELR",
    20: "SHT_NUM",
    0x60000000: "SHT_LOOS",
    0x6FFFFFF5: "SHT_GNU_ATTRIBUTES",
    0x6FFFFFF6: "SHT_GNU_HASH",
    0x6FFFFFF7: "SHT_GNU_LIBLIST",
    0x6FFFFFFD: "SHT_GNU_verdef",
    0x6FFFFFFE: "SHT_GNU_verneed",
    0x6FFFFFFF: "SHT_GNU_versym",
    0x80000000: "SHT_LOUSER",
    0xFFFFFFFF: "SHT_HIUSER",
    0x6FFFFFF3: "SHT_SUNW_LDYNSYM",
    0x6FFFFFFC: "SHT_SUNW_syminfo",
}
_SH_TYPE_ARM = dict(_SH_TYPE_BASE)
_SH_TYPE_ARM.update(
    {
        0x70000001: "SHT_ARM_EXIDX",
        0x70000002: "SHT_ARM_PREEMPTMAP",
        0x70000003: "SHT_ARM_ATTRIBUTES",
        0x70000004: "SHT_ARM_DEBUGOVERLAY",
    }
)
_SH_TYPE_AARCH64 = dict(_SH_TYPE_BASE)
_SH_TYPE_AARCH64[0x70000003] = "SHT_AARCH64_ATTRIBUTES"
_SH_TYPE_AMD64 = dict(_SH_TYPE_BASE)
_SH_TYPE_AMD64[0x70000001] = "SHT_AMD64_UNWIND"

_P_TYPE_BASE = {
    0: "PT_NULL",
    1: "PT_LOAD",
    2: "PT_DYNAMIC",
    3: "PT_INTERP",
    4: "PT_NOTE",
    5: "PT_SHLIB",
    6: "PT_PHDR",
    7: "PT_TLS",
    0x60000000: "PT_LOOS",
    0x6FFFFFFF: "PT_HIOS",
    0x6474E550: "PT_GNU_EH_FRAME",
    0x6474E551: "PT_GNU_STACK",
    0x6474E552: "PT_GNU_RELRO",
    0x6474E553: "PT_GNU_PROPERTY",
}
_P_TYPE_ARM = dict(_P_TYPE_BASE)
_P_TYPE_ARM.update({0x70000000: "PT_ARM_ARCHEXT", 0x70000001: "PT_ARM_EXIDX"})
_P_TYPE_AARCH64 = dict(_P_TYPE_BASE)
_P_TYPE_AARCH64.update(
    {0x70000000: "PT_AARCH64_ARCHEXT", 0x70000001: "PT_AARCH64_UNWIND"}
)

_ST_BIND = {
    0: "STB_LOCAL",
    1: "STB_GLOBAL",
    2: "STB_WEAK",
    3: "STB_NUM",
    10: "STB_LOOS",
    12: "STB_HIOS",
    13: "STB_LOPROC",
    15: "STB_HIPROC",
}
_ST_TYPE = {
    0: "STT_NOTYPE",
    1: "STT_OBJECT",
    2: "STT_FUNC",
    3: "STT_SECTION",
    4: "STT_FILE",
    5: "STT_COMMON",
    6: "STT_TLS",
    7: "STT_NUM",
    8: "STT_RELC",
    9: "STT_SRELC",
    10: "STT_LOOS",
    12: "STT_HIOS",
    13: "STT_LOPROC",
    15: "STT_HIPROC",
}
_ST_SHNDX = {0: "SHN_UNDEF", 0xFFF1: "SHN_ABS", 0xFFF2: "SHN_COMMON"}
_ST_VISIBILITY = {
    0: "STV_DEFAULT",
    1: "STV_INTERNAL",
    2: "STV_HIDDEN",
    3: "STV_PROTECTED",
    4: "STV_EXPORTED",
    5: "STV_SINGLETON",
    6: "STV_ELIMINATE",
}


def _named(mapping, value):
    return mapping.get(value, value)


def _sh_type_map(machine):
    if machine == "EM_ARM":
        return _SH_TYPE_ARM
    if machine == "EM_AARCH64":
        return _SH_TYPE_AARCH64
    if machine == "EM_X86_64":
        return _SH_TYPE_AMD64
    return _SH_TYPE_BASE


def _p_type_map(machine):
    if machine == "EM_ARM":
        return _P_TYPE_ARM
    if machine == "EM_AARCH64":
        return _P_TYPE_AARCH64
    return _P_TYPE_BASE


# ---------------------------------------------------------------------------
# Objects returned by ELFFile


class Section(object):
    """Base section object with dictionary-style header access."""

    def __init__(self, header, name, elffile):
        self.header = header
        self.name = name
        self.elffile = elffile
        self.stream = elffile.stream
        self._data_cache = None
        self._data_size = header["sh_size"]

    def __getitem__(self, key):
        return self.header[key]

    def __eq__(self, other):
        try:
            return self.header == other.header
        except AttributeError:
            return False

    def __hash__(self):
        return hash(tuple(sorted(self.header.items())))

    def is_null(self):
        return False

    @property
    def compressed(self):
        return bool(self.header["sh_flags"] & 0x800)  # SHF_COMPRESSED

    @property
    def data_size(self):
        return self._data_size

    @property
    def data_alignment(self):
        return self.header["sh_addralign"]

    def data(self):
        """Return the section contents (decompressed, or zeros for NOBITS)."""
        if self._data_cache is not None:
            return self._data_cache
        if self.header["sh_type"] == "SHT_NOBITS":
            self._data_cache = b"\0" * self.header["sh_size"]
            return self._data_cache
        raw = self.elffile._read_at(self.header["sh_offset"], self.header["sh_size"])
        if not self.compressed:
            self._data_cache = raw
            return self._data_cache
        # ELFCOMPRESS_ZLIB is the only compression type in general use.
        end = self.elffile._endian
        if self.elffile.elfclass == 32:
            ch_type, ch_size, _ = struct.unpack_from(end + "III", raw, 0)
            header_size = 12
        else:
            ch_type, _, ch_size, _ = struct.unpack_from(end + "IIQQ", raw, 0)
            header_size = 24
        if ch_type != 1:
            raise ELFError("Unknown compression type: 0x%x" % ch_type)
        result = zlib.decompress(raw[header_size:])
        if len(result) != ch_size:
            raise ELFError(
                "Decompressed data is %d bytes long, should be %d bytes"
                % (len(result), ch_size)
            )
        self._data_size = ch_size
        self._data_cache = result
        return result


class StringTableSection(Section):
    def get_string(self, offset):
        if offset < 0:
            return ""
        data = self.data()
        end = data.find(b"\0", offset)
        if end < 0:
            return ""
        if end == offset:
            return ""
        return data[offset:end].decode("utf-8", errors="replace")


class Symbol(object):
    """One entry of a symbol table; fields are reachable as sym['st_value']."""

    def __init__(self, entry, name):
        self.entry = entry
        self.name = name

    def __getitem__(self, key):
        return self.entry[key]

    def __repr__(self):
        return "<Symbol %r: %r>" % (self.name, self.entry)


class SymbolTableSection(Section):
    def __init__(self, header, name, elffile, stringtable):
        Section.__init__(self, header, name, elffile)
        if self["sh_entsize"] <= 0:
            raise ELFParseError(
                "Expected entry size of section %r to be > 0" % name
            )
        if self["sh_size"] % self["sh_entsize"] != 0:
            raise ELFParseError(
                "Expected section size to be a multiple of entry size in section %r"
                % name
            )
        self.stringtable = stringtable
        self._symbol_name_map = None

    def num_symbols(self):
        return self["sh_size"] // self["sh_entsize"]

    def get_symbol(self, n):
        if n < 0 or n >= self.num_symbols():
            raise IndexError("symbol index %d out of range" % n)
        entsize = self["sh_entsize"]
        raw = self.data()[n * entsize : (n + 1) * entsize]
        end = self.elffile._endian
        if self.elffile.elfclass == 32:
            if len(raw) < 16:
                raise ELFParseError("truncated 32-bit symbol entry")
            st_name, st_value, st_size, st_info, st_other, st_shndx = struct.unpack_from(
                end + "IIIBBH", raw, 0
            )
        else:
            if len(raw) < 24:
                raise ELFParseError("truncated 64-bit symbol entry")
            st_name, st_info, st_other, st_shndx, st_value, st_size = struct.unpack_from(
                end + "IBBHQQ", raw, 0
            )
        entry = {
            "st_name": st_name,
            "st_value": st_value,
            "st_size": st_size,
            "st_info": {
                "bind": _named(_ST_BIND, (st_info >> 4) & 0xF),
                "type": _named(_ST_TYPE, st_info & 0xF),
            },
            "st_other": {
                "local": (st_other >> 5) & 0x7,
                "visibility": _named(_ST_VISIBILITY, st_other & 0x7),
            },
            "st_shndx": _named(_ST_SHNDX, st_shndx),
        }
        name = self.stringtable.get_string(st_name)
        return Symbol(entry, name)

    def get_symbol_by_name(self, name):
        if self._symbol_name_map is None:
            self._symbol_name_map = {}
            for index, sym in enumerate(self.iter_symbols()):
                self._symbol_name_map.setdefault(sym.name, []).append(index)
        indices = self._symbol_name_map.get(name)
        return [self.get_symbol(i) for i in indices] if indices else None

    def iter_symbols(self):
        for index in range(self.num_symbols()):
            yield self.get_symbol(index)


class Relocation(object):
    def __init__(self, entry, elffile):
        self.entry = entry
        self.elffile = elffile

    def is_RELA(self):
        return "r_addend" in self.entry

    def __getitem__(self, key):
        return self.entry[key]

    def __repr__(self):
        return "<Relocation (%s): %r>" % (
            "RELA" if self.is_RELA() else "REL",
            self.entry,
        )


class RelocationSection(Section):
    def __init__(self, header, name, elffile):
        Section.__init__(self, header, name, elffile)
        if header["sh_type"] not in ("SHT_REL", "SHT_RELA"):
            raise ELFError("Unknown relocation type section")
        is_rela = header["sh_type"] == "SHT_RELA"
        if elffile.elfclass == 32:
            expected = 12 if is_rela else 8
        else:
            expected = 24 if is_rela else 16
        self.entry_size = expected
        if header["sh_entsize"] != expected:
            raise ELFParseError(
                "Expected sh_entsize of %s section to be %s"
                % (header["sh_type"], expected)
            )

    def is_RELA(self):
        return self["sh_type"] == "SHT_RELA"

    def num_relocations(self):
        return self["sh_size"] // self.entry_size

    def get_relocation(self, n):
        if n < 0 or n >= self.num_relocations():
            raise IndexError("relocation index %d out of range" % n)
        offset = n * self.entry_size
        raw = self.data()[offset : offset + self.entry_size]
        end = self.elffile._endian
        if self.elffile.elfclass == 32:
            r_offset, r_info = struct.unpack_from(end + "II", raw, 0)
            r_info_sym = (r_info >> 8) & 0xFFFFFF
            r_info_type = r_info & 0xFF
            entry = {
                "r_offset": r_offset,
                "r_info": r_info,
                "r_info_sym": r_info_sym,
                "r_info_type": r_info_type,
            }
            if self.is_RELA():
                entry["r_addend"] = struct.unpack_from(end + "i", raw, 8)[0]
        else:
            r_offset, r_info = struct.unpack_from(end + "QQ", raw, 0)
            entry = {
                "r_offset": r_offset,
                "r_info": r_info,
                "r_info_sym": (r_info >> 32) & 0xFFFFFFFF,
                "r_info_type": r_info & 0xFFFFFFFF,
            }
            if self.is_RELA():
                entry["r_addend"] = struct.unpack_from(end + "q", raw, 16)[0]
        return Relocation(entry, self.elffile)

    def iter_relocations(self):
        for index in range(self.num_relocations()):
            yield self.get_relocation(index)


class Segment(object):
    def __init__(self, header, stream):
        self.header = header
        self.stream = stream

    def __getitem__(self, key):
        return self.header[key]

    def data(self):
        self.stream.seek(self["p_offset"])
        return self.stream.read(self["p_filesz"])


# ---------------------------------------------------------------------------
# Main ELF file object


class ELFFile(object):
    def __init__(self, stream):
        self.stream = stream
        self.stream.seek(0, 2)
        self.stream_len = self.stream.tell()

        self._read_ident()
        self._endian = "<" if self.little_endian else ">"
        self._parse_header()

        self._section_headers = {}
        self._sections = {}
        self._segment_headers = {}
        self._segments = {}
        self._section_name_map = None
        self._sh_type = _sh_type_map(self.header["e_machine"])
        self._p_type = _p_type_map(self.header["e_machine"])
        self._section_header_stringtable = self._get_shstrtab()

    # -- low-level file access ---------------------------------------------

    def _read_at(self, offset, size):
        if offset < 0 or size < 0:
            raise ELFParseError("negative offset or size")
        self.stream.seek(offset)
        data = self.stream.read(size)
        if len(data) != size:
            raise ELFParseError("truncated ELF file")
        return data

    def __getitem__(self, key):
        return self.header[key]

    def _read_ident(self):
        self.stream.seek(0)
        ident = self.stream.read(16)
        if len(ident) < 16 or ident[:4] != b"\x7fELF":
            raise ELFError("Magic number does not match")
        ei_class = ident[4]
        if ei_class == 1:
            self.elfclass = 32
        elif ei_class == 2:
            self.elfclass = 64
        else:
            raise ELFError("Invalid EI_CLASS %r" % bytes([ei_class]))
        ei_data = ident[5]
        if ei_data == 1:
            self.little_endian = True
        elif ei_data == 2:
            self.little_endian = False
        else:
            raise ELFError("Invalid EI_DATA %r" % bytes([ei_data]))
        self.e_ident_raw = ident

    def _parse_header(self):
        end = self._endian
        if self.elfclass == 32:
            size = 36
            fmt = end + "HHIIIIIHHHHHH"
        else:
            size = 48
            fmt = end + "HHIQQQIHHHHHH"
        raw = self._read_at(16, size)
        (
            e_type,
            e_machine,
            e_version,
            e_entry,
            e_phoff,
            e_shoff,
            e_flags,
            e_ehsize,
            e_phentsize,
            e_phnum,
            e_shentsize,
            e_shnum,
            e_shstrndx,
        ) = struct.unpack(fmt, raw)
        ident = self.e_ident_raw
        self.header = {
            "e_ident": {
                "EI_MAG": list(ident[:4]),
                "EI_CLASS": _named(_EI_CLASS, ident[4]),
                "EI_DATA": _named(_EI_DATA, ident[5]),
                "EI_VERSION": _named(_E_VERSION, ident[6]),
                "EI_OSABI": _named(_EI_OSABI, ident[7]),
                "EI_ABIVERSION": ident[8],
            },
            "e_type": _named(_E_TYPE, e_type),
            "e_machine": _named(_E_MACHINE, e_machine),
            "e_version": _named(_E_VERSION, e_version),
            "e_entry": e_entry,
            "e_phoff": e_phoff,
            "e_shoff": e_shoff,
            "e_flags": e_flags,
            "e_ehsize": e_ehsize,
            "e_phentsize": e_phentsize,
            "e_phnum": e_phnum,
            "e_shentsize": e_shentsize,
            "e_shnum": e_shnum,
            "e_shstrndx": e_shstrndx,
        }
        if self.elfclass == 32:
            self._shdr_size = 40
            self._phdr_size = 32
        else:
            self._shdr_size = 64
            self._phdr_size = 56

    # -- section header table ---------------------------------------------

    def _section_offset(self, n):
        shentsize = self["e_shentsize"]
        if self["e_shoff"] > 0 and shentsize < self._shdr_size:
            raise ELFError("Too small e_shentsize: %s" % shentsize)
        return self["e_shoff"] + n * shentsize

    def num_sections(self):
        if self["e_shoff"] == 0:
            return 0
        if self["e_shnum"] == 0:
            return self._get_section_header(0)["sh_size"]
        return self["e_shnum"]

    def get_shstrndx(self):
        if self["e_shstrndx"] != 0xFFFF:
            return self["e_shstrndx"]
        return self._get_section_header(0)["sh_link"]

    def _get_section_header(self, n):
        if n in self._section_headers:
            return self._section_headers[n]
        offset = self._section_offset(n)
        if self["e_shoff"] > 0 and offset > self.stream_len:
            return None
        raw = self._read_at(offset, self._shdr_size)
        end = self._endian
        if self.elfclass == 32:
            (
                sh_name,
                sh_type,
                sh_flags,
                sh_addr,
                sh_offset,
                sh_size,
                sh_link,
                sh_info,
                sh_addralign,
                sh_entsize,
            ) = struct.unpack(end + "IIIIIIIIII", raw)
        else:
            (
                sh_name,
                sh_type,
                sh_flags,
                sh_addr,
                sh_offset,
                sh_size,
                sh_link,
                sh_info,
                sh_addralign,
                sh_entsize,
            ) = struct.unpack(end + "IIQQQQIIQQ", raw)
        header = {
            "sh_name": sh_name,
            "sh_type": _named(self._sh_type, sh_type),
            "sh_flags": sh_flags,
            "sh_addr": sh_addr,
            "sh_offset": sh_offset,
            "sh_size": sh_size,
            "sh_link": sh_link,
            "sh_info": sh_info,
            "sh_addralign": sh_addralign,
            "sh_entsize": sh_entsize,
        }
        self._section_headers[n] = header
        return header

    def _get_shstrtab(self):
        if self["e_shoff"] == 0:
            return None
        index = self.get_shstrndx()
        header = self._get_section_header(index)
        if header is None:
            return None
        return StringTableSection(header, "", self)

    def _get_section_name(self, header):
        if self._section_header_stringtable is None:
            raise ELFParseError("String Table not found")
        return self._section_header_stringtable.get_string(header["sh_name"])

    def _get_linked_strtab_section(self, n):
        header = self._get_section_header(n)
        if header is None or header["sh_type"] != "SHT_STRTAB":
            section_type = None if header is None else header["sh_type"]
            raise ELFError(
                "SHT_SYMTAB section points at section %d of type %s, expected SHT_STRTAB"
                % (n, section_type)
            )
        return self.get_section(n)

    def _make_section(self, header):
        name = self._get_section_name(header)
        sectype = header["sh_type"]
        if sectype == "SHT_STRTAB":
            return StringTableSection(header, name, self)
        if sectype in ("SHT_SYMTAB", "SHT_DYNSYM", "SHT_SUNW_LDYNSYM"):
            strtab = self._get_linked_strtab_section(header["sh_link"])
            return SymbolTableSection(header, name, self, strtab)
        if sectype in ("SHT_REL", "SHT_RELA"):
            return RelocationSection(header, name, self)
        return Section(header, name, self)

    def get_section(self, n, type=None):
        if n < 0 or n >= self.num_sections():
            raise IndexError("section index %d out of range" % n)
        if n not in self._sections:
            header = self._get_section_header(n)
            if header is None:
                raise ELFParseError("section header %d is past the end" % n)
            section = self._make_section(header)
            self._sections[n] = section
        section = self._sections[n]
        if type and section["sh_type"] not in type:
            raise ELFError(
                "Unexpected section type %s, expected %s"
                % (section["sh_type"], type)
            )
        return section

    def iter_sections(self, type=None):
        for index in range(self.num_sections()):
            section = self.get_section(index)
            if type is None or section["sh_type"] == type:
                yield section

    def _make_section_name_map(self):
        self._section_name_map = {}
        for index, section in enumerate(self.iter_sections()):
            self._section_name_map[section.name] = index

    def get_section_by_name(self, name):
        if self._section_name_map is None:
            self._make_section_name_map()
        index = self._section_name_map.get(name)
        return None if index is None else self.get_section(index)

    def get_section_index(self, name):
        if self._section_name_map is None:
            self._make_section_name_map()
        return self._section_name_map.get(name)

    # -- program headers ---------------------------------------------------

    def _segment_offset(self, n):
        phentsize = self["e_phentsize"]
        if self["e_phoff"] > 0 and phentsize < self._phdr_size:
            raise ELFError("Too small e_phentsize: %s" % phentsize)
        return self["e_phoff"] + n * phentsize

    def num_segments(self):
        if self["e_phnum"] < 0xFFFF:
            return self["e_phnum"]
        return self.get_section(0)["sh_info"]

    def _get_segment_header(self, n):
        if n in self._segment_headers:
            return self._segment_headers[n]
        offset = self._segment_offset(n)
        raw = self._read_at(offset, self._phdr_size)
        end = self._endian
        if self.elfclass == 32:
            (
                p_type,
                p_offset,
                p_vaddr,
                p_paddr,
                p_filesz,
                p_memsz,
                p_flags,
                p_align,
            ) = struct.unpack(end + "IIIIIIII", raw)
        else:
            (
                p_type,
                p_flags,
                p_offset,
                p_vaddr,
                p_paddr,
                p_filesz,
                p_memsz,
                p_align,
            ) = struct.unpack(end + "IIQQQQQQ", raw)
        header = {
            "p_type": _named(self._p_type, p_type),
            "p_offset": p_offset,
            "p_vaddr": p_vaddr,
            "p_paddr": p_paddr,
            "p_filesz": p_filesz,
            "p_memsz": p_memsz,
            "p_flags": p_flags,
            "p_align": p_align,
        }
        self._segment_headers[n] = header
        return header

    def get_segment(self, n):
        if n < 0 or n >= self.num_segments():
            raise IndexError("segment index %d out of range" % n)
        if n not in self._segments:
            self._segments[n] = Segment(self._get_segment_header(n), self.stream)
        return self._segments[n]

    def iter_segments(self, type=None):
        for index in range(self.num_segments()):
            segment = self.get_segment(index)
            if type is None or segment["p_type"] == type:
                yield segment
