#!/usr/bin/env python3
"""Print the NEO keyboard matrix tables found in a firmware image.

Usage: neo_keymap.py IMAGE

Works on os3kneorom.os3kos (System 3 Neo updater image, 2012) and on
romdump.os3kos (System applet read back from the user's device).
The firmware keeps two tables next to each other:
  logical -> USB HID usage, 0x50 bytes (logical key codes 0x00..0x4f)
  matrix, stored column-major: 8 columns x 16 rows -> logical key code (0xff = empty)
The matrix is located by searching for column 0, which is
00 ff 01 02 ff ff ff ff ff 03 04 05 06 07 08 09; the HID table is the 0x50
bytes just before it. In os3kneorom.os3kos (mapped at 0x410000) this gives
matrix 0x0044c2b4 and HID table 0x0044c264.
Table contents agree with ioma8/neo-re docs/2026-04-21-keyboard-matrix-map.md.
"""
import sys

COL0 = bytes([0x00, 0xff, 0x01, 0x02, 0xff, 0xff, 0xff, 0xff,
              0xff, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09])
HID = {0x04 + i: chr(ord('A') + i) for i in range(26)}
HID.update({0x1e + i: str((i + 1) % 10) for i in range(10)})
HID.update({0x28: 'Enter', 0x29: 'Esc', 0x2a: 'Backspace', 0x2b: 'Tab', 0x2c: 'Space',
            0x2d: '-', 0x2e: '=', 0x2f: '[', 0x30: ']', 0x31: '\\', 0x32: 'NonUS#',
            0x33: ';', 0x34: "'", 0x35: '`', 0x36: ',', 0x37: '.', 0x38: '/',
            0x39: 'CapsLock', 0x3a: 'F1', 0x3b: 'F2', 0x3c: 'F3', 0x3d: 'F4', 0x3e: 'F5',
            0x3f: 'F6', 0x40: 'F7', 0x41: 'F8', 0x42: 'F9', 0x43: 'F10', 0x44: 'F11',
            0x45: 'F12', 0x4a: 'Home', 0x4c: 'Delete', 0x4d: 'End', 0x4f: 'Right',
            0x50: 'Left', 0x51: 'Down', 0x52: 'Up', 0x58: 'KP Enter', 0x64: 'NonUS\\',
            0xe0: 'LCtrl', 0xe1: 'LShift', 0xe2: 'LAlt', 0xe3: 'LGUI', 0xe4: 'RCtrl',
            0xe5: 'RShift', 0xe6: 'RAlt', 0xe7: 'RGUI', 0xff: '(none)'})

def main():
    img = open(sys.argv[1], 'rb').read()
    at = img.find(COL0)
    if at < 0x50:
        sys.exit('matrix table not found')
    mat = img[at:at + 128]
    hid = img[at - 0x50:at]
    print(f'matrix at file offset 0x{at:x}, HID table at 0x{at - 0x50:x}\n')
    print('| row | col | scan byte | logical | HID usage | key |')
    print('|---|---|---|---|---|---|')
    for row in range(16):
        for col in range(8):
            lg = mat[col * 16 + row]
            if lg == 0xff:
                continue
            u = hid[lg] if lg < len(hid) else 0xff
            print(f'| {row} | {col} | 0x{(col << 4) | row:02x} | 0x{lg:02x} | 0x{u:02x} | {HID.get(u, "?")} |')

if __name__ == '__main__':
    main()
