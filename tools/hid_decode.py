#!/usr/bin/env python3
"""Decodes the Neo's USB keyboard reports as a computer with a given layout
would (docs/editor.md, Send). Reads `matneo-check --usb-verbose` output
("usb host: IN  ep2 [8] mm 00 k1 .. k6") or runs matneo-check itself:

  hid_decode.py --layout swedish [--expect TEXT] [-- matneo-check ARGS...]
  (layouts: us, swedish, swedish-dvorak, svorak)

A key counts when it appears in a report and was not in the previous one.
Swedish is the Windows layout: AltGr is Right Alt or Ctrl+Left Alt; ´ ` ¨ ^ ~
are dead keys (with Space they type themselves, with a vowel they compose).
Exit code 0 when the text equals --expect, 1 otherwise, 77 when matneo-check
skips (no firmware), matneo-check's own code when it fails (--expect-screen). Python standard library only.
"""

import argparse
import re
import subprocess
import sys

LETTERS = {0x04 + i: chr(ord("a") + i) for i in range(26)}

# usage: (normal, shift, altgr)
US = {**{u: (c, c.upper(), None) for u, c in LETTERS.items()},
      0x1E: ("1", "!", None), 0x1F: ("2", "@", None), 0x20: ("3", "#", None), 0x21: ("4", "$", None),
      0x22: ("5", "%", None), 0x23: ("6", "^", None), 0x24: ("7", "&", None), 0x25: ("8", "*", None),
      0x26: ("9", "(", None), 0x27: ("0", ")", None), 0x2D: ("-", "_", None), 0x2E: ("=", "+", None),
      0x2F: ("[", "{", None), 0x30: ("]", "}", None), 0x31: ("\\", "|", None), 0x32: ("\\", "|", None),
      0x33: (";", ":", None), 0x34: ("'", '"', None), 0x35: ("`", "~", None), 0x36: (",", "<", None),
      0x37: (".", ">", None), 0x38: ("/", "?", None), 0x64: ("\\", "|", None)}

SWEDISH = {**{u: (c, c.upper(), None) for u, c in LETTERS.items()},
           0x08: ("e", "E", "€"), 0x10: ("m", "M", "µ"),
           0x1E: ("1", "!", None), 0x1F: ("2", '"', "@"), 0x20: ("3", "#", "£"), 0x21: ("4", "¤", "$"),
           0x22: ("5", "%", "€"), 0x23: ("6", "&", None), 0x24: ("7", "/", "{"), 0x25: ("8", "(", "["),
           0x26: ("9", ")", "]"), 0x27: ("0", "=", "}"), 0x2D: ("+", "?", "\\"), 0x2E: ("´", "`", None),
           0x2F: ("å", "Å", None), 0x30: ("¨", "^", "~"), 0x31: ("'", "*", None), 0x32: ("'", "*", None),
           0x33: ("ö", "Ö", None), 0x34: ("ä", "Ä", None), 0x35: ("§", "½", None), 0x36: (",", ";", None),
           0x37: (".", ":", None), 0x38: ("-", "_", None), 0x64: ("<", ">", "|")}
# Swedish Dvorak layouts from /usr/share/X11/xkb/symbols/se: the keys they
# change in Swedish, by HID usage (xkb AD01..AD12 = Q..], AC01..AC11 = A..',
# AB01..AB10 = Z../, BKSL = 0x31/0x32, LSGT = 0x64). AltGr only where Latin-1.
POSITIONS = {"AD": [0x14, 0x1A, 0x08, 0x15, 0x17, 0x1C, 0x18, 0x0C, 0x12, 0x13, 0x2F],
             "AC": [0x04, 0x16, 0x07, 0x09, 0x0A, 0x0B, 0x0D, 0x0E, 0x0F, 0x33, 0x34],
             "AB": [0x1D, 0x1B, 0x06, 0x19, 0x05, 0x11, 0x10, 0x36, 0x37, 0x38]}


def rows(base, **row_keys):
    table = dict(base)
    for row, keys in row_keys.items():
        for usage, entry in zip(POSITIONS[row], keys):
            table[usage] = entry
    return table


# se(dvorak): å ä ö on Q W E.
SWEDISH_DVORAK = rows(
    SWEDISH,
    AD=[("å", "Å", "\\"), ("ä", "Ä", "{"), ("ö", "Ö", "}"), ("p", "P", "þ"), ("y", "Y", None), ("f", "F", None),
        ("g", "G", None), ("c", "C", "©"), ("r", "R", "®"), ("l", "L", None), (",", ";", None)],
    AC=[("a", "A", "æ"), ("o", "O", None), ("e", "E", "€"), ("u", "U", None), ("i", "I", None), ("d", "D", "ð"),
        ("h", "H", None), ("t", "T", None), ("n", "N", None), ("s", "S", "ß"), ("-", "_", None)],
    AB=[(".", ":", "·"), ("q", "Q", "@"), ("j", "J", None), ("k", "K", None), ("x", "X", "»"), ("b", "B", None),
        ("m", "M", "µ"), ("w", "W", None), ("v", "V", None), ("z", "Z", "«")])
# se(svdvorak), Svorak: å , . on Q W E, < > on the key left of Enter, ö on the ISO key.
SVORAK = rows(
    SWEDISH,
    AD=[("å", "Å", "{"), (",", ";", "["), (".", ":", "]"), ("p", "P", "}"), ("y", "Y", None), ("f", "F", None),
        ("g", "G", None), ("c", "C", None), ("r", "R", None), ("l", "L", None), ("'", "*", None)],
    AC=[("a", "A", None), ("o", "O", "("), ("e", "E", ")"), ("u", "U", None), ("i", "I", None), ("d", "D", None),
        ("h", "H", None), ("t", "T", None), ("n", "N", None), ("s", "S", "ß"), ("-", "_", None)],
    AB=[("ä", "Ä", None), ("q", "Q", None), ("j", "J", None), ("k", "K", None), ("x", "X", None), ("b", "B", None),
        ("m", "M", None), ("w", "W", None), ("v", "V", None), ("z", "Z", None)])
SVORAK[0x31] = SVORAK[0x32] = ("<", ">", "|")
SVORAK[0x64] = ("ö", "Ö", None)
LAYOUTS = {"us": US, "swedish": SWEDISH, "swedish-dvorak": SWEDISH_DVORAK, "svorak": SVORAK}

SWEDISH_DEAD = {"´", "`", "¨", "^", "~"}
COMPOSE = {("´", c): r for c, r in zip("aeiouyAEIOUY", "áéíóúýÁÉÍÓÚÝ")}
COMPOSE.update({("`", c): r for c, r in zip("aeiouAEIOU", "àèìòùÀÈÌÒÙ")})
COMPOSE.update({("^", c): r for c, r in zip("aeiouAEIOU", "âêîôûÂÊÎÔÛ")})
COMPOSE.update({("¨", c): r for c, r in zip("aeiouyAEIOU", "äëïöüÿÄËÏÖÜ")})
COMPOSE.update({("~", c): r for c, r in zip("anoANO", "ãñõÃÑÕ")})

REPORT = re.compile(r"usb host(?: [0-9.]+)?: IN\s+ep2 \[8\]((?: [0-9A-Fa-f]{2}){8})")


def decode(lines, layout):
    table = LAYOUTS[layout]
    swedish = layout != "us"
    text = []
    held = set()
    dead = None
    for line in lines:
        match = REPORT.search(line)
        if not match:
            continue
        data = [int(x, 16) for x in match.group(1).split()]
        modifiers, keys = data[0], [k for k in data[2:] if k > 1]
        shift = bool(modifiers & 0x22)
        altgr = bool(modifiers & 0x40) or (modifiers & 0x11 and modifiers & 0x04)
        for key in keys:
            if key in held:
                continue
            if key == 0x2C:
                char = " "
            elif key == 0x28:
                char = "\n"
            elif key == 0x2B:
                char = "\t"
            elif key in table:
                normal, shifted, alt = table[key]
                char = alt if altgr else shifted if shift else normal
                if char is None:
                    continue
            else:
                continue
            if swedish and dead is not None:
                text.append(dead if char == " " else COMPOSE.get((dead, char), dead + char))
                dead = None
                continue
            if swedish and char in SWEDISH_DEAD:
                dead = char
                continue
            text.append(char)
        held = set(keys)
    return "".join(text)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--layout", choices=tuple(LAYOUTS), default="swedish")
    parser.add_argument("--expect")
    parser.add_argument("command", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    command = args.command[1:] if args.command[:1] == ["--"] else args.command
    if command:
        result = subprocess.run(command, capture_output=True, text=True, errors="replace")
        if result.returncode == 77:
            print(result.stdout, end="")
            return 77
        lines = result.stdout.splitlines()
        if result.returncode != 0:  # e.g. --expect-screen failed
            print(result.stdout, end="")
            print(f"matneo-check exit code {result.returncode}")
            return result.returncode
    else:
        lines = sys.stdin.read().splitlines()
    text = decode(lines, args.layout)
    print(f"decoded ({args.layout}): {text!r}")
    if args.expect is not None:
        if text != args.expect:
            print(f"expected: {args.expect!r}")
            return 1
        print("matches")
    return 0


if __name__ == "__main__":
    sys.exit(main())
