#!/usr/bin/env python3
"""Turns an applet ELF linked with sdk/neo-applet.ld (and ld --emit-relocs)
into a Neo .os3kapp image. Python standard library only.

  neo_applet_pack.py APPLET.elf APPLET.os3kapp

The image is the ELF's loadable bytes by load address (header, code,
read-only data, the RAM image), then the fixup table (count and the
A5-relative offsets of every 32-bit pointer in the RAM data, from the R_68K_32
relocations) and the footer 0xCAFEFEED. The header's ROM and RAM sizes are
filled in. See docs/applet-sdk.md.
"""

import struct
import sys

RAM_BASE = 0x80000000
R_68K_32 = 1
R_68K_16 = 2
R_68K_8 = 3
SHN_ABS = 0xFFF1
SHT_RELA = 4
SHT_REL = 9
HEADER_SIZE = 0x94
SIGNATURE = 0xC0FFEEAD
FOOTER = 0xCAFEFEED
# The header's absolute values (entry point...) are offsets into the applet by design.
ROM_OFFSETS_OK = (".neo.header",)


def fail(message):
    sys.exit(f"neo_applet_pack: {message}")


class Elf:
    def __init__(self, data):
        if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 2:
            fail("not a 32-bit big-endian ELF file")
        self.data = data
        (self.type, self.machine, _, self.entry, phoff, shoff, _, _, phentsize, phnum, shentsize, shnum,
         shstrndx) = struct.unpack_from(">HHIIIIIHHHHHH", data, 16)
        if self.machine != 4:
            fail("not an m68k ELF file")
        self.segments = [struct.unpack_from(">IIIIIIII", data, phoff + i * phentsize) for i in range(phnum)]
        self.sections = []
        for i in range(shnum):
            fields = struct.unpack_from(">IIIIIIIIII", data, shoff + i * shentsize)
            self.sections.append(dict(zip(("name", "type", "flags", "addr", "offset", "size", "link", "info",
                                           "addralign", "entsize"), fields)))
        names = self.sections[shstrndx]
        for section in self.sections:
            section["name"] = self.string(names, section["name"])

    def string(self, table, offset):
        start = table["offset"] + offset
        return self.data[start:self.data.index(b"\0", start)].decode()

    def symbol_section(self, symtab_index, symbol_index):
        """Section index of a symbol (SHN_ABS for absolute ones)."""
        table = self.sections[symtab_index]
        _, _, _, _, _, shndx = struct.unpack_from(">IIIBBH", self.data, table["offset"] + symbol_index * 16)
        return shndx

    def symbols(self):
        out = {}
        for section in self.sections:
            if section["type"] != 2:  # SHT_SYMTAB
                continue
            strings = self.sections[section["link"]]
            for i in range(section["size"] // 16):
                name, value, size, _, _, _ = struct.unpack_from(">IIIBBH", self.data, section["offset"] + i * 16)
                if name:
                    out[self.string(strings, name)] = value
                    out[self.string(strings, name) + "@size"] = size
        return out


def main():
    if len(sys.argv) != 3:
        sys.exit("usage: neo_applet_pack.py APPLET.elf APPLET.os3kapp")
    elf = Elf(open(sys.argv[1], "rb").read())
    symbols = elf.symbols()

    # Loadable bytes by load (flash) address.
    image = bytearray()
    for (ptype, offset, vaddr, paddr, filesz, memsz, flags, align) in elf.segments:
        if ptype != 1 or filesz == 0:  # PT_LOAD with contents
            continue
        if paddr >= RAM_BASE:
            fail(f"segment at {vaddr:#x} has no flash load address")
        if len(image) < paddr + filesz:
            image.extend(b"\0" * (paddr + filesz - len(image)))
        image[paddr:paddr + filesz] = elf.data[offset:offset + filesz]

    if len(image) < HEADER_SIZE or struct.unpack_from(">I", image, 0)[0] != SIGNATURE:
        fail("no applet header (NEO_APPLET) at the start of the image")
    if len(image) != symbols["_neo_fixups_offset"]:
        fail(f"image ends at {len(image):#x}, expected the fixup table at {symbols['_neo_fixups_offset']:#x}")

    # Absolute relocations ld --emit-relocs kept. A 32-bit pointer in RAM data
    # becomes a fixup (crt0 rebases it at MSG_INIT). Anything else absolute
    # that is not an absolute symbol (a linker-script constant) or a header
    # field cannot be right at run time: flash code and read-only data are
    # never patched, and 8/16-bit values cannot hold a rebased address.
    # crt0's entry code computes the flash base from link-time offsets on purpose.
    crt0 = range(symbols["_neo_entry"], symbols["_neo_entry"] + symbols.get("_neo_entry@size", 0))
    fixups = []
    for section in elf.sections:
        if section["type"] not in (SHT_RELA, SHT_REL):
            continue
        target = elf.sections[section["info"]]
        if not target["flags"] & 2:  # not SHF_ALLOC (debug information)
            continue
        entry = 12 if section["type"] == SHT_RELA else 8
        for i in range(section["size"] // entry):
            offset, info = struct.unpack_from(">II", elf.data, section["offset"] + i * entry)
            kind = info & 0xff
            if kind not in (R_68K_32, R_68K_16, R_68K_8):
                continue  # PC-relative and GOT relocations need no fixing
            if elf.symbol_section(section["link"], info >> 8) == SHN_ABS:
                continue  # a constant (e.g. _neo_image_offset), not an address
            if target["addr"] >= RAM_BASE:
                if kind != R_68K_32:
                    fail(f"{8 if kind == R_68K_8 else 16}-bit absolute address in {target['name']} at "
                         f"{offset:#x}; only 32-bit pointers can be fixed up")
                if target["name"] != ".got":
                    fixups.append(offset - RAM_BASE)
            elif not target["name"].startswith(ROM_OFFSETS_OK) and offset not in crt0:
                fail(f"absolute address in read-only {target['name']} at {offset:#x} (code or const data "
                     "is not fixed up in flash); make the object writable so it lives in RAM, "
                     "or use a PC-relative reference")
    fixups = sorted(set(fixups))

    ram_end = max((s["addr"] + s["size"] for s in elf.sections
                   if s["flags"] & 2 and s["addr"] >= RAM_BASE), default=RAM_BASE)
    image += struct.pack(">I", len(fixups))
    for offset in fixups:
        image += struct.pack(">I", offset)
    image += struct.pack(">I", FOOTER)
    struct.pack_into(">II", image, 4, len(image), ram_end - RAM_BASE)
    open(sys.argv[2], "wb").write(image)
    print(f"{sys.argv[2]}: {len(image)} bytes flash, {ram_end - RAM_BASE} bytes RAM, {len(fixups)} fixups")


if __name__ == "__main__":
    main()
