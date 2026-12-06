#!/usr/bin/env python3
"""Disassemble part of a 68000 image with capstone.

Usage: PYTHONPATH=/pis/tools/pylib dis68k.py IMAGE BASE_HEX START_HEX [COUNT]
BASE is the address of file offset 0; START is a runtime address.
"""
import sys
from capstone import Cs, CS_ARCH_M68K, CS_MODE_M68K_000

data = open(sys.argv[1], 'rb').read()
base, start = int(sys.argv[2], 16), int(sys.argv[3], 16)
count = int(sys.argv[4]) if len(sys.argv) > 4 else 40
md = Cs(CS_ARCH_M68K, CS_MODE_M68K_000)
off = start - base
n = 0
while n < count and off < len(data):
    got = False
    for ins in md.disasm(data[off:off + 64], base + off):
        print(f'{ins.address:08x}  {ins.bytes.hex():<20} {ins.mnemonic} {ins.op_str}')
        off += ins.size
        n += 1
        got = True
        break
    if not got:
        print(f'{base + off:08x}  {data[off:off + 2].hex():<20} dc.w')
        off += 2
        n += 1
