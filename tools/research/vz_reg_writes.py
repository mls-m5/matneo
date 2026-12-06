#!/usr/bin/env python3
"""List immediate writes to DragonBall VZ registers (0xFFFFFxxx, abs.w) in a 68k image.

Usage: vz_reg_writes.py IMAGE BASE_HEX [LIMIT]

Matches the common forms emitted by the firmware compiler:
  move.b #imm,(xxx).w  11FC 00ii xxxx
  move.w #imm,(xxx).w  31FC iiii xxxx
  move.l #imm,(xxx).w  21FC iiiiiiii xxxx
  move.b #imm,(xxx).l  13FC 00ii FFFF xxxx
  move.w #imm,(xxx).l  33FC iiii FFFF xxxx
Only addresses in 0xF000..0xFFFF (sign-extended to 0xFFFFFxxx) are reported.
The scan is pattern based, not a disassembly, so data can produce false hits.
"""
import struct, sys

NAMES = {
    0xF000: 'SCR', 0xF100: 'CSGBA', 0xF102: 'CSGBB', 0xF104: 'CSGBC', 0xF106: 'CSGBD',
    0xF10A: 'CSCTRL1', 0xF10C: 'CSCTRL2', 0xF110: 'CSA', 0xF112: 'CSB', 0xF114: 'CSC',
    0xF116: 'CSD', 0xF118: 'EMUCS', 0xF150: 'CSCTRL3', 0xF200: 'PLLCR', 0xF202: 'PLLFSR',
    0xF207: 'PCTLR', 0xF300: 'IVR', 0xF302: 'ICR', 0xF304: 'IMR', 0xF30C: 'ISR', 0xF310: 'IPR',
    0xF400: 'PADIR', 0xF401: 'PADATA', 0xF402: 'PAPUEN', 0xF408: 'PBDIR', 0xF409: 'PBDATA',
    0xF40A: 'PBPUEN', 0xF40B: 'PBSEL', 0xF410: 'PCDIR', 0xF411: 'PCDATA', 0xF412: 'PCPDEN',
    0xF413: 'PCSEL', 0xF418: 'PDDIR', 0xF419: 'PDDATA', 0xF41A: 'PDPUEN', 0xF41B: 'PDSEL',
    0xF41C: 'PDPOL', 0xF41D: 'PDIRQEN', 0xF41E: 'PDKBEN', 0xF41F: 'PDIRQEG', 0xF420: 'PEDIR',
    0xF421: 'PEDATA', 0xF422: 'PEPUEN', 0xF423: 'PESEL', 0xF428: 'PFDIR', 0xF429: 'PFDATA',
    0xF42A: 'PFPUEN', 0xF42B: 'PFSEL', 0xF430: 'PGDIR', 0xF431: 'PGDATA', 0xF432: 'PGPUEN',
    0xF433: 'PGSEL', 0xF438: 'PJDIR', 0xF439: 'PJDATA', 0xF43A: 'PJPUEN', 0xF43B: 'PJSEL',
    0xF440: 'PKDIR', 0xF441: 'PKDATA', 0xF442: 'PKPUEN', 0xF443: 'PKSEL', 0xF448: 'PMDIR',
    0xF449: 'PMDATA', 0xF44A: 'PMPUEN', 0xF44B: 'PMSEL', 0xF500: 'PWMC1', 0xF600: 'TCTL1',
    0xF602: 'TPRER1', 0xF604: 'TCMP1', 0xF608: 'TCN1', 0xF60A: 'TSTAT1', 0xF610: 'TCTL2',
    0xF612: 'TPRER2', 0xF614: 'TCMP2', 0xF618: 'TCN2', 0xF61A: 'TSTAT2', 0xF700: 'SPIRXD',
    0xF800: 'SPIDATA2', 0xF802: 'SPICONT2', 0xF900: 'USTCNT1', 0xF902: 'UBAUD1', 0xF904: 'URX1',
    0xF906: 'UTX1', 0xF908: 'UMISC1', 0xF90A: 'NIPR1', 0xF910: 'USTCNT2', 0xF912: 'UBAUD2',
    0xFA00: 'LSSA', 0xFA05: 'LVPW', 0xFA08: 'LXMAX', 0xFA0A: 'LYMAX', 0xFA20: 'LPICF',
    0xFA27: 'LCKCON', 0xFB00: 'RTCTIME', 0xFB0C: 'RTCCTL', 0xFB0E: 'RTCISR', 0xFB10: 'RTCIENR',
    0xFC00: 'DRAMMC', 0xFC02: 'DRAMC', 0xFC04: 'SDCTRL', 0xFD00: 'ICEMACR',
}

def main():
    data = open(sys.argv[1], 'rb').read()
    base = int(sys.argv[2], 16)
    limit = int(sys.argv[3], 16) if len(sys.argv) > 3 else len(data)
    w = lambda o: struct.unpack('>H', data[o:o + 2])[0]
    for o in range(0, min(limit, len(data) - 8), 2):
        op = w(o)
        hit = None
        if op == 0x11FC and data[o + 2] == 0:
            hit = ('b', data[o + 3], w(o + 4))
        elif op == 0x31FC:
            hit = ('w', w(o + 2), w(o + 4))
        elif op == 0x21FC:
            hit = ('l', struct.unpack('>I', data[o + 2:o + 6])[0], w(o + 6))
        elif op == 0x13FC and data[o + 2] == 0 and w(o + 4) == 0xFFFF:
            hit = ('b', data[o + 3], w(o + 6))
        elif op == 0x33FC and w(o + 4) == 0xFFFF:
            hit = ('w', w(o + 2), w(o + 6))
        if hit and hit[2] >= 0xF000:
            size, val, reg = hit
            print(f'{base + o:08x}  move.{size} #${val:x},$FFFF{reg:04x}  {NAMES.get(reg, "")}')

if __name__ == '__main__':
    main()
