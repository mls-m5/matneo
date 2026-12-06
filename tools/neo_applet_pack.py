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
SHT_RELA = 4
SHT_REL = 9
HEADER_SIZE = 0x94
SIGNATURE = 0xC0FFEEAD
FOOTER = 0xCAFEFEED
# ROM sections where absolute values are link-time offsets by design.
ROM_ABSOLUTE_OK = (".neo.header", ".text")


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

    def symbols(self):
        out = {}
        for section in self.sections:
            if section["type"] != 2:  # SHT_SYMTAB
                continue
            strings = self.sections[section["link"]]
            for i in range(section["size"] // 16):
                name, value, _, _, _, _ = struct.unpack_from(">IIIBBH", self.data, section["offset"] + i * 16)
                if name:
                    out[self.string(strings, name)] = value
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

    # Pointers in RAM data: the R_68K_32 relocations ld --emit-relocs kept.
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
            if info & 0xff != R_68K_32:
                continue
            if target["addr"] >= RAM_BASE:
                if target["name"] != ".got":
                    fixups.append(offset - RAM_BASE)
            elif not target["name"].startswith(ROM_ABSOLUTE_OK):
                fail(f"absolute pointer in read-only section {target['name']} at {offset:#x}; "
                     "make the object writable (it then lives in RAM)")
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
